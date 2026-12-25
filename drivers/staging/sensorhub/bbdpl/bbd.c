/* SPDX-License-Identifier: GPL-2.0
 * Copyright 2014 Broadcom Corporation
 *
 * The BBD (Broadcom Bridge Driver)
 *
 */

#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/sched.h>
#include <linux/poll.h>
#include <linux/wait.h>
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/suspend.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/timekeeping.h>
#include <linux/string.h>
#include <linux/sched/signal.h>
#include "bbd.h"

#if IS_ENABLED(CONFIG_SENSORS_SSP)
#include <linux/spi/spi.h>	//Needs because SSP is tightly coupled with SPI
#include <linux/spu-verify.h>

#define CONFIG_LHD_KILLER

extern struct spi_driver *pssp_driver;

struct spi_device dummy_spi = {
	.dev = {
		.init_name = "dummy",
	},
};
#endif

/*
 * Character device names of BBD
 */
static const char *bbd_dev_name[BBD_DEVICE_INDEX] = {
	"bbd_shmd",
	"bbd_sensor",
	"bbd_control",
	"bbd_patch",
	"bbd_urgent_patch",
	//"bbd_ssi_spi_debug"
};

/* Global pointer, set once in bbd_init() */
static struct bbd_device *bbd_ptr;

/* Android version */
int android_version = 11;

/* Embedded patch file provided as /dev/bbd_patch */
#if defined(CONFIG_SENSORS_SSP_UNBOUND)
static unsigned char bbd_patch_R_unbound[] = {
#include "firmware/bbd_patch_file_unbound_r.h"
};
#endif

#if defined(CONFIG_SENSORS_SSP_R9S)
static unsigned char bbd_patch_R_r9s[] = {
#include "firmware/bbd_patch_file_r9s_r.h"
};
#endif

/* Function to push read data into any bbd device's read buf */
ssize_t bbd_on_read(struct bbd_device *bbd, unsigned int minor,
		const unsigned char *buf, size_t size);

#ifdef DEBUG_1HZ_STAT

static const char *bbd_stat_name[STAT_MAX] = {
	"tx@lhd",
	"tx@ssp",
	"tx@rpc",
	"tx@tl",
	"tx@ssi",
	"rx@ssi",
	"rx@tl",
	"rx@rpc",
	"rx@ssp",
	"rx@lhd"
};

/*
 * BBD 1hz Statistics Functions
 */
static void bbd_init_stat(struct bbd_device *bbd)
{
	struct bbd_stat *stat1hz = &bbd->stat1hz;

	memset(stat1hz, 0, sizeof(*stat1hz));

	stat1hz->bbd = bbd;
	stat1hz->min_rx_lat = (u64)-1;
	stat1hz->min_rx_dur = (u64)-1;
	stat1hz->workq = create_singlethread_workqueue("BBD_1HZ_TICK");
}

static void bbd_exit_stat(struct bbd_device *bbd)
{
	struct bbd_stat *stat1hz = &bbd->stat1hz;

	bbd_disable_stat(bbd);
	if (stat1hz->workq) {
		flush_workqueue(stat1hz->workq);
		destroy_workqueue(stat1hz->workq);
		stat1hz->workq = 0;
	}
}

static void bbd_report_stat(struct work_struct *work)
{
	const int MAX_SIZE = 512;
	char *buf;
	int i;
	int count = 0;
	struct bbd_stat *stat1hz = container_of(work, struct bbd_stat, work);

	buf = kvmalloc_array(MAX_SIZE, sizeof(char), GFP_KERNEL);
	if (!buf)
		return;

	count += scnprintf(buf + count, MAX_SIZE - count, "BBD:");
	for (i = 0; i < STAT_MAX; i++) {
		count += scnprintf(buf + count, MAX_SIZE - count, " %s=%llu",
				bbd_stat_name[i], stat1hz->stat[i]);
	}
	count += scnprintf(buf + count, MAX_SIZE - count,
			" rxlat_min=%llu rxlat_max=%llu",
			stat1hz->min_rx_lat, stat1hz->max_rx_lat);
	count += scnprintf(buf + count, MAX_SIZE - count,
			" rxdur_min=%llu rxdur_max=%llu",
			stat1hz->min_rx_dur, stat1hz->max_rx_dur);

	/* report only in case we had SSI traffic */
	if (stat1hz->stat[STAT_TX_SSI] || stat1hz->stat[STAT_RX_SSI])
		bbd_on_read(stat1hz->bbd, BBD_MINOR_CONTROL, buf, count);

	for (i = 0; i < STAT_MAX; i++)
		stat1hz->stat[i] = 0;

	stat1hz->min_rx_lat = (u64)-1;
	stat1hz->min_rx_dur = (u64)-1;
	stat1hz->max_rx_lat = 0;
	stat1hz->max_rx_dur = 0;

	kvfree(buf);
}

static void bbd_stat_timer_func(struct timer_list *t)
{
	struct bbd_stat *stat1hz = container_of(t, struct bbd_stat, timer);
	if (stat1hz->workq)
		queue_work(stat1hz->workq, &stat1hz->work);
	mod_timer(&stat1hz->timer, jiffies + HZ);
}

void bbd_update_stat(struct bbd_device *bbd,
		int idx, unsigned int count)
{
	struct bbd_stat *stat1hz = &bbd->stat1hz;
	stat1hz->stat[idx] += count;
}
EXPORT_SYMBOL_GPL(bbd_update_stat);

void bbd_enable_stat(struct bbd_device *bbd)
{
	struct bbd_stat *stat1hz = &bbd->stat1hz;
	if (stat1hz->enabled) {
		pr_debug("1HZ stat already enable. skipping.\n");
		return;
	}

	INIT_WORK(&stat1hz->work, bbd_report_stat);
	timer_setup(&stat1hz->timer, bbd_stat_timer_func, 0);
	mod_timer(&stat1hz->timer, jiffies + HZ);
	stat1hz->enabled = true;
}
EXPORT_SYMBOL_GPL(bbd_enable_stat);

void bbd_disable_stat(struct bbd_device *bbd)
{
	struct bbd_stat *stat1hz = &bbd->stat1hz;
	if (!stat1hz->enabled) {
		pr_debug("1HZ stat already disabled. skipping.\n");
		return;
	}
	del_timer_sync(&stat1hz->timer);
	cancel_work_sync(&stat1hz->work);
	stat1hz->enabled = false;
}
EXPORT_SYMBOL_GPL(bbd_disable_stat);
#endif /* DEBUG_1HZ_STAT */

#ifdef CONFIG_LHD_KILLER
static void bbd_lk_work(struct work_struct *work)
{
	struct lhd_killer *lk = container_of(work, struct lhd_killer, work);
	struct bbd_device *bbd = lk->bbd;
	if (bbd->lk.timer_enabled)
		bbd_mcu_reset(false);
}

static void bbd_lk_timer_func(struct timer_list *p)
{
	struct lhd_killer *lk = container_of(p, struct lhd_killer, timer);
	struct bbd_device *bbd = lk->bbd;
	if (bbd->lk.workq)
		queue_work(bbd->lk.workq, &bbd->lk.work);
}

static void bbd_enable_lk(struct bbd_device *bbd)
{
	pr_info("%s timeout:%ld sec\n", __func__, bbd->lk.timeout_sec);
	if (bbd->lk.timer_enabled) {
		pr_info("%s() lhd kill timer aready enabled. reset timer\n", __func__);
		del_timer_sync(&bbd->lk.timer);
	}

	INIT_WORK(&bbd->lk.work, bbd_lk_work);
	timer_setup(&bbd->lk.timer, bbd_lk_timer_func, 0);
	mod_timer(&bbd->lk.timer, jiffies + HZ*bbd->lk.timeout_sec);
	bbd->lk.timer_enabled = true;
}

static void bbd_disable_lk(struct bbd_device *bbd)
{
	pr_info("%s\n", __func__);
	if (!bbd->lk.timer_enabled) {
		pr_info("%s() lhd killer already disabled. skipping.\n", __func__);
		return;
	}
	del_timer_sync(&bbd->lk.timer);
	bbd->lk.timer_enabled = false;
}

static void bbd_init_lk(struct bbd_device *bbd)
{
	memset(&bbd->lk, 0, sizeof(bbd->lk));
	bbd->lk.bbd = bbd;
	bbd->lk.enabled = true;
	bbd->lk.timeout_sec = 10;
	bbd->lk.workq = create_singlethread_workqueue("BBD_LHD_KILLER");
	spin_lock_init(&bbd->lk.lock);
}

static void bbd_exit_lk(struct bbd_device *bbd)
{
	bbd_disable_lk(bbd);

	if (bbd->lk.workq) {
		flush_workqueue(bbd->lk.workq);
		destroy_workqueue(bbd->lk.workq);
		bbd->lk.workq = 0;
	}
}
#endif

/**
 * bbd_register - Interface function called from SHMD to register itself to BBD
 *
 * @priv: SHMD's private data provided back to SHMD as callback argument
 * @cb: SHMD's functions to be called
 */
void bbd_register(void *priv, struct bbd_callbacks *cb)
{
	bbd_ptr->ssp_priv = priv;
	bbd_ptr->ssp_cb = cb;
}
EXPORT_SYMBOL(bbd_register);

/**
 * bbd_send_packet - Interface function called from SHMD to send sensor packet.
 *
 *	 The sensor packet is pushed into /dev/bbd_sensor to be read by gpsd/lhd.
 *	 gpsd/lhd wrap the packet into RPC and sends to chip directly.
 *
 * @buf: buffer containing sensor packet
 * @size: size of sensor packet
 * @return: pushed data length = success
 */
ssize_t bbd_send_packet(unsigned char *buf, size_t size)
{
	struct sensor_pkt {
		unsigned short size;
		unsigned char buf[1022];
	} __attribute__((__packed__)) pkt;

	pkt.size = (unsigned short)size;
	memcpy(pkt.buf, buf, size);

#ifdef DEBUG_1HZ_STAT
	bbd_update_stat(bbd_ptr, STAT_TX_SSP, size);
#endif
	return bbd_on_read(bbd_ptr, BBD_MINOR_SENSOR,
			(unsigned char *)&pkt, size + 2);
}
EXPORT_SYMBOL(bbd_send_packet);

/**
 * bbd_pull_packet - Interface function called from SHMD to read sensor packet.
 *
 *	 Read packet consists of sensor packet from gpsd/lhd and from BBD.
 *
 * @buf: buffer to receive packet
 * @size:
 * @timeout_ms: if specified, this function waits for sensor packet during given time
 *
 * @return: popped data length = success
 */
ssize_t bbd_pull_packet(unsigned char *buf, size_t size, unsigned int timeout_ms)
{
	struct circ_buf *circ = &bbd_ptr->priv[BBD_MINOR_SHMD].read_buf;
	size_t rd_size = 0;

	if (timeout_ms) {
		int ret = wait_event_interruptible_timeout(
					bbd_ptr->priv[BBD_MINOR_SHMD].poll_wait,
					circ->head != circ->tail,
					msecs_to_jiffies(timeout_ms));
		if (!ret)
			return -ETIMEDOUT;
	}

	mutex_lock(&bbd_ptr->priv[BBD_MINOR_SHMD].lock);
	/* Copy from circ buffer to linear buffer
	 * Because SHMD's buffer is linear, we may require
	 * 2 copies from [tail..end] and [start..head]
	 */
	do {
		size_t cnt_to_end = CIRC_CNT_TO_END(circ->head, circ->tail, BBD_BUFF_SIZE);
		size_t copied = min(cnt_to_end, size);

		memcpy(buf + rd_size, (void *) circ->buf + circ->tail, copied);
		size -= copied;
		rd_size += copied;
		circ->tail = (circ->tail + copied) & (BBD_BUFF_SIZE - 1);
	} while (size > 0 && CIRC_CNT(circ->head, circ->tail, BBD_BUFF_SIZE));
	mutex_unlock(&bbd_ptr->priv[BBD_MINOR_SHMD].lock);

	return rd_size;
}
EXPORT_SYMBOL(bbd_pull_packet);

/**
 * bbd_mcu_reset - Interface function called from SHMD to reset chip
 *
 * BBD pushes reset request into /dev/bbd_control and
 * actual reset is done by gpsd/lhd when it reads the request
 *
 * @return: 0 = success, -1 = failure
 */
int bbd_mcu_reset(bool IsNoResp)
{
	pr_info("reset request from sensor hub\n");
	if (bbd_ptr->ssp_cb && bbd_ptr->ssp_cb->on_mcu_reset)
		bbd_ptr->ssp_cb->on_mcu_reset(bbd_ptr->ssp_priv, IsNoResp);

	if (bbd_ptr->lk.enabled) {
		int ret;
		/* to fix lhd hang issue
		 * we don't use lhd's control interface to reset mcu.
		 *
		 */
		spin_lock(&bbd_ptr->lk.lock);
		if (bbd_ptr->lk.lhd == NULL || bbd_ptr->lk.resetting) {
			pr_err("lhd is NULL or resetting");
			ret = -1;
		} else {
			bbd_ptr->lk.resetting = true;
			ret = send_sig(SIGKILL, bbd_ptr->lk.lhd, 0);
		}
		spin_unlock(&bbd_ptr->lk.lock);
		return ret;
	} else {
		return bbd_on_read(bbd_ptr, BBD_MINOR_CONTROL,
			BBD_CTRL_RESET_REQ, strlen(BBD_CTRL_RESET_REQ)+1);
	}
}
EXPORT_SYMBOL(bbd_mcu_reset);

/*
 * bbd_control - Handles command string from lhd
 */
static ssize_t bbd_control(
		struct bbd_device *bbd, const char *buf, ssize_t len)
{
#ifdef DEBUG_1HZ_STAT
	pr_info("%s\n", buf);
#endif

	if (strstr(buf, ESW_CTRL_READY)) {
		if (bbd->ssp_cb && bbd->ssp_cb->on_mcu_ready)
			bbd->ssp_cb->on_mcu_ready(bbd->ssp_priv, true);
		if (bbd->patch_wake_lock)
			__pm_relax(bbd->patch_wake_lock);
	} else if (strstr(buf, ESW_CTRL_NOTREADY)) {
		struct circ_buf *circ = &bbd->priv[BBD_MINOR_SENSOR].read_buf;

		if (bbd->patch_wake_lock)
			__pm_relax(bbd->patch_wake_lock);

		circ->head = circ->tail = 0;
		if (bbd->ssp_cb && bbd->ssp_cb->on_mcu_ready)
			bbd->ssp_cb->on_mcu_ready(bbd->ssp_priv, false);
	} else if (strstr(buf, ESW_CTRL_CRASHED)) {
		struct circ_buf *circ = &bbd->priv[BBD_MINOR_SENSOR].read_buf;

		if (bbd->patch_wake_lock)
			__pm_relax(bbd->patch_wake_lock);

		circ->head = circ->tail = 0;

		if (bbd->ssp_cb && bbd->ssp_cb->on_mcu_ready)
			bbd->ssp_cb->on_mcu_ready(bbd->ssp_priv, false);

		if (bbd->ssp_cb && bbd->ssp_cb->on_control)
			bbd->ssp_cb->on_control(bbd->ssp_priv, buf);
#if 0
	} else if (strstr(buf, BBD_CTRL_DEBUG_ON)) {
		bbd->db = true;
#endif
	} else if (strstr(buf, BBD_CTRL_SSI_PATCH_BEGIN)) {
		if (bbd->patch_wake_lock)
			__pm_wakeup_event(bbd->patch_wake_lock, 30000);
	} else if (strstr(buf, BBD_CTRL_SSI_PATCH_END)) {
		if (bbd->patch_wake_lock)
			__pm_relax(bbd->patch_wake_lock);
	} else if (strstr(buf, BBD_CTRL_DEBUG_OFF)) {
		bbd->db = false;
#if IS_ENABLED(CONFIG_SENSORS_SSP)
	} else if (strstr(buf, SSP_DEBUG_ON)) {
		bbd->ssp_dbg = true;
		bbd->ssp_pkt_dbg = true;
	} else if (strstr(buf, SSP_DEBUG_OFF)) {
		bbd->ssp_dbg = false;
		bbd->ssp_pkt_dbg = false;
#endif
	} else if (strstr(buf, SSI_DEBUG_ON)) {
		bbd->ssi_dbg = true;
	} else if (strstr(buf, SSI_DEBUG_OFF)) {
		bbd->ssi_dbg = false;
	} else if (strstr(buf, PZC_DEBUG_ON)) {
		bbd->ssi_dbg_pzc = true;
	} else if (strstr(buf, PZC_DEBUG_OFF)) {
		bbd->ssi_dbg_pzc = false;
	} else if (strstr(buf, RNG_DEBUG_ON)) {
		bbd->ssi_dbg_rng = true;
	} else if (strstr(buf, RNG_DEBUG_OFF)) {
		bbd->ssi_dbg_rng = false;
#ifdef CONFIG_LHD_KILLER
	} else if (strstr(buf, BBD_CTRL_PASSTHRU_ON)) {
		if (bbd->patch_wake_lock)
			__pm_wakeup_event(bbd->patch_wake_lock, 30000);
		if (current == bbd->lk.lhd) {
			pr_info("PatchTimer Start\n");
			bbd_enable_lk(bbd);
		}
		if (bbd->ssp_cb && bbd->ssp_cb->on_control)
			bbd->ssp_cb->on_control(bbd->ssp_priv, SSP_OIS_NOTIFY_RESET);
	} else if (strstr(buf, BBD_CTRL_PASSTHRU_OFF)) {
		if (bbd->patch_wake_lock)
			__pm_relax(bbd->patch_wake_lock);
		if (current == bbd->lk.lhd) {
			pr_info("Patch Done Timer Off\n");
			bbd_disable_lk(bbd);
	}
#endif /* CONFIG_LHD_KILLER */
	} else if (strstr(buf, BBD_CTRL_ANDROID_VERSION)) {
		int ret = kstrtoint(buf + strlen(BBD_CTRL_ANDROID_VERSION),
				10, &android_version);
		pr_info("android version = %d(%d)", android_version, ret);
	} else if (bbd->ssp_cb && bbd->ssp_cb->on_control) {
		/* Tell SHMD about the unknown control string */
		bbd->ssp_cb->on_control(bbd->ssp_priv, buf);
	}

	return len;
}

static void bbd_log_hex(bool log_enabled, const char *prefix_str,
		const unsigned char *buf, size_t len)
{
	if (likely(!log_enabled))
		return;

	if (!prefix_str)
		prefix_str = "...unknown...";

	print_hex_dump(KERN_INFO, prefix_str, DUMP_PREFIX_NONE, 32, 1,
			buf, len, false);
}

/*
 * bbd_common_open - Common open function for BBD devices
 *
 */
static int bbd_common_open(struct inode *inode, struct file *filp)
{
	struct cdev *cdev = inode->i_cdev;
	struct bbd_cdev_priv *bbd_cdev =
		container_of(cdev, struct bbd_cdev_priv, cdev);
	struct bbd_device *bbd = bbd_cdev->bbd;

	unsigned int minor = iminor(inode);
	struct circ_buf *circ = &bbd_cdev->read_buf;

	pr_info("%s++\n", __func__);

	if (minor >= BBD_DEVICE_INDEX)
		return -ENODEV;

	pr_info("%s", bbd_cdev->name);

	if (bbd_cdev->busy && minor != BBD_MINOR_CONTROL)
		return -EBUSY;

	bbd_cdev->busy = true;

	/* Reset circ buffer */
	circ->head = circ->tail = 0;

	filp->private_data = bbd;

	pr_info("%s--\n", __func__);

	if (minor == BBD_MINOR_SENSOR) {
		spin_lock(&bbd->lk.lock);
		bbd->lk.lhd = current;
		bbd->lk.resetting = false;
		spin_unlock(&bbd->lk.lock);
	}
	return 0;
}

/*
 * bbd_common_release - Common release function for BBD devices
 */
static int bbd_common_release(struct inode *inode, struct file *filp)
{
	unsigned int minor = iminor(inode);

	bbd_ptr->priv[minor].busy = false;
	if (minor == BBD_MINOR_SENSOR) {
		spin_lock(&bbd_ptr->lk.lock);
		bbd_ptr->lk.lhd = NULL;
		spin_unlock(&bbd_ptr->lk.lock);
	}
	pr_info("%s[%s]--\n", __func__, bbd_ptr->priv[minor].name);
	return 0;
}

/*
 * bbd_common_read - Common read function for BBD devices
 *
 * lhd reads from BBD devices via this function
 *
 */
static ssize_t bbd_common_read(struct file *filp,
	char __user *buf, size_t size, loff_t *ppos)
{
	struct bbd_device *bbd = filp->private_data;
	unsigned int minor = iminor(filp->f_path.dentry->d_inode);
	struct circ_buf *circ = &bbd->priv[minor].read_buf;
	size_t rd_size = 0;

	mutex_lock(&bbd->priv[minor].lock);

	/*
	 * Copy from circ buffer to lhd
	 * Because lhd's buffer is linear,
	 * we may require 2 copies from [tail..end] and [end..head]
	 */
	do {
		size_t cnt_to_end = CIRC_CNT_TO_END(circ->head,
			circ->tail, BBD_BUFF_SIZE);
		size_t copied = min(cnt_to_end, size);

		if (copy_to_user(buf + rd_size,
				(void *) circ->buf + circ->tail, copied)) {
			mutex_unlock(&bbd->priv[minor].lock);
			rd_size = -EFAULT;
			goto out;
		}

		size -= copied;
		rd_size += copied;
		circ->tail = (circ->tail + copied) & (BBD_BUFF_SIZE - 1);
	} while (size > 0 && CIRC_CNT(circ->head, circ->tail, BBD_BUFF_SIZE));

	mutex_unlock(&bbd->priv[minor].lock);

	bbd_log_hex(bbd->db, bbd_dev_name[minor], buf, rd_size);
#ifdef DEBUG_1HZ_STAT
	bbd_update_stat(bbd, STAT_RX_LHD, rd_size);
#endif
out:
	return rd_size;
}

/*
 * bbd_common_write - Common write function for BBD devices *
 * lhd writes to BBD devices via this function
 *
 */
static ssize_t bbd_common_write(struct file *filp,
		const char __user *buf, size_t size, loff_t *ppos)
{
	struct bbd_device *bbd = filp->private_data;
	unsigned int minor = iminor(filp->f_path.dentry->d_inode);

	if (size >= BBD_BUFF_SIZE)
		return -EFAULT;

	if (copy_from_user(bbd->priv[minor].write_buf, buf, size)) {
		pr_err("failed to copy from user.\n");
		return -EFAULT;
	}
	bbd->priv[minor].write_buf[size] = '\0';

#ifdef DEBUG_1HZ_STAT
	bbd_update_stat(bbd, STAT_TX_LHD, size);
#endif
	return size;
}

/*
 * bbd_common_poll - Common poll function for BBD devices
 *
 */
static unsigned int bbd_common_poll(struct file *filp, poll_table *wait)
{
	struct bbd_device *bbd = filp->private_data;
	unsigned int minor = iminor(filp->f_path.dentry->d_inode);
	struct circ_buf *circ = &bbd->priv[minor].read_buf;
	unsigned int mask = 0;

	if (minor >= BBD_DEVICE_INDEX)
		return POLLNVAL;

	poll_wait(filp, &bbd->priv[minor].poll_wait, wait);

	if (CIRC_CNT(circ->head, circ->tail, BBD_BUFF_SIZE))
		mask |= POLLIN;

	return mask;
}

/**
 * bbd_sensor_write - BBD's RPC calls this function to send sensor packet
 *
 * @buf: contains sensor packet coming from gpsd/lhd
 *
 */
static unsigned long clock_get_ms(void)
{
	struct timespec64 t;
	unsigned long now;
	static unsigned long init_time;

	ktime_get_real_ts64(&t);
	now = t.tv_nsec / 1000000 + t.tv_sec * 1000;
	if (init_time == 0)
		init_time = now;

	return now - init_time;
}

static struct timespec64 bbd_sensor_time;
ssize_t bbd_sensor_write(struct bbd_device *bbd,
		const char *buf, size_t size)
{
	unsigned long start_time = 0, end_time = 0, delta = 0;

	start_time = clock_get_ms();
	bbd_sensor_time = ktime_to_timespec64(ktime_get_boottime());

#ifdef DEBUG_1HZ_STAT
	bbd_update_stat(bbd, STAT_RX_SSP, size);
#endif
	if (bbd->ssp_cb->on_packet)
		bbd->ssp_cb->on_packet(bbd->ssp_priv, buf, size);
	else if (bbd->ssp_cb->on_packet_alarm) {
		bbd_on_read(bbd, BBD_MINOR_SHMD, buf, size);
		bbd->ssp_cb->on_packet_alarm(bbd->ssp_priv);
	} else
		pr_err("%s no SSP on_packet callback registered. Dropped %zu bytes\n",
				__func__, size);

	end_time = clock_get_ms();
	delta = end_time - start_time;

	if (delta > 100)
		pr_err("consumed %lu msec in handling %zu bytes sensor data\n",
				delta, size);
	return size;
}

s64 get_sensor_time_delta_us(void)
{
	struct timespec64 curr_ts = ktime_to_timespec64(ktime_get_boottime());
	struct timespec64 delta = timespec64_sub(curr_ts, bbd_sensor_time);

	return timespec64_to_ns(&delta) / NSEC_PER_USEC;
}

/*
 * bbd_control_write - Write function for BBD control (/dev/bbd_control)
 *
 *  Receives control string from lhd and handles it
 *
 */
ssize_t bbd_control_write(struct file *filp,
	const char __user *buf, size_t size, loff_t *ppos)
{
	struct bbd_device *bbd = filp->private_data;
	unsigned int minor = iminor(filp->f_path.dentry->d_inode);

	/* get command string first */
	ssize_t len = bbd_common_write(filp, buf, size, ppos);

	if (len <= 0)
		return len;

	/* Process received command string */
	return bbd_control(bbd, bbd->priv[minor].write_buf, len);
}

#define bbd_old     0
#define bbd_new_old     1
#define bbd_current     2

extern int get_patch_version(int ap_type, int hw_rev);

int get_patch(unsigned char **patch) {
	if (sec_get_feat(SEC_FEAT_USES_SSP_R9S)) {
		*patch = bbd_patch_R_r9s;
		return sizeof(bbd_patch_R_r9s);
	}
	*patch = bbd_patch_R_unbound;
	return sizeof(bbd_patch_R_unbound);
}

ssize_t bbd_patch_read(struct file *filp,
	char __user *buf, size_t size, loff_t *ppos)
{
	size_t  offset = filp->f_pos;
	ssize_t rd_size = 0;

	if (bbd_ptr->ssp_cb) {
		unsigned char *bbd_patch = NULL;
		int patch_size = get_patch(&bbd_patch);

		rd_size = patch_size < size ? patch_size : size;

		if (offset >= patch_size) {	   /* signal EOF */
			*ppos = 0;
			return 0;
		}
		if (offset + rd_size > patch_size)
			rd_size = patch_size - offset;
		if (copy_to_user(buf, bbd_patch + offset, rd_size))
			rd_size = -EFAULT;
		else
			*ppos = filp->f_pos + rd_size;
	} else {
		return -EFAULT;
	}
	return rd_size;
}

ssize_t bbd_urgent_patch_read(struct file *user_filp,
	char __user *buf, size_t size, loff_t *ppos)
{
	ssize_t rd_size = 0;
	size_t offset = user_filp->f_pos;
	unsigned char *bbd_patch = NULL;
	int patch_size = get_patch(&bbd_patch);

	pr_info("[SSPBBD] %s : using embedded patch, size=%d, offset=%zu, req_size=%zu",
		__func__, patch_size, offset, size);

	if (offset >= patch_size) {
		*ppos = 0;
		return 0;
	}

	rd_size = patch_size < size ? patch_size : size;
	if (offset + rd_size > patch_size)
		rd_size = patch_size - offset;

	if (copy_to_user(buf, bbd_patch + offset, rd_size))
		rd_size = -EFAULT;
	else
		*ppos = user_filp->f_pos + rd_size;

	return rd_size;
}

/* Sysfs */
static ssize_t store_sysfs_bbd_control(struct kobject *kobj,
	struct kobj_attribute *attr, const char *buf, size_t len)
{
	bbd_control(bbd_ptr, buf, strlen(buf)+1);
	return len;
}

static ssize_t store_sysfs_lk_timeout(struct kobject *kobj,
	struct kobj_attribute *attr, const char *buf, size_t len)
{
	int status = kstrtol(buf, 0, &bbd_ptr->lk.timeout_sec);

	if (bbd_ptr->lk.timeout_sec < 10)
		/* base timeout 10sec */
		bbd_ptr->lk.timeout_sec = 10;

	return status ? : len;
}

static ssize_t show_sysfs_lk_timeout(struct kobject *kobj,
	struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "timeout for lhd killer : %ld sec\n",
			bbd_ptr->lk.timeout_sec);
}

static ssize_t store_sysfs_lk_enable(struct kobject *kobj,
	struct kobj_attribute *attr, const char *buf, size_t len)
{
	if (len)
		bbd_ptr->lk.enabled = buf[0] == '0' ? false : true;

	return len;
}

static ssize_t show_sysfs_lk_enable(struct kobject *kobj,
	struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "lhd killer %s\n",
			bbd_ptr->lk.enabled ? "enabled" : "disabled");
}

static struct kobj_attribute kobj_attr_bbd =
	__ATTR(bbd, 0220, NULL, store_sysfs_bbd_control);
static struct kobj_attribute kobj_attr_lk_timeout =
	__ATTR(lk_timeout, 0660, show_sysfs_lk_timeout, store_sysfs_lk_timeout);
static struct kobj_attribute kobj_attr_lk_enable =
	__ATTR(lk_enable, 0660, show_sysfs_lk_enable, store_sysfs_lk_enable);

static struct attribute *bbd_attributes[] = {
	&kobj_attr_bbd.attr,
	&kobj_attr_lk_timeout.attr,
	&kobj_attr_lk_enable.attr,
	NULL
};

static const struct attribute_group bbd_group = {
	.attrs = bbd_attributes,
};

/**
 *
 * bbd_on_read - Push data into read buffer of specified char device.
 *   if minor is bbd_sensor
 *
 * @buf: linear buffer
 */
ssize_t bbd_on_read(struct bbd_device *bbd, unsigned int minor,
		const unsigned char *buf, size_t size)
{
	struct circ_buf *circ = &bbd->priv[minor].read_buf;
	size_t wr_size = 0;

	bbd_log_hex(bbd->db, bbd_dev_name[minor], buf, size);

	mutex_lock(&bbd->priv[minor].lock);

	/* If there's not enough speace, drop it but try waking up reader */
	if (CIRC_SPACE(circ->head, circ->tail, BBD_BUFF_SIZE) < size) {
		pr_err("%s read buffer full. Dropping %zd bytes\n",
				bbd_dev_name[minor], size);
		goto skip;
	}

	/*
	 * Copy into circ buffer from linear buffer
	 * We may require 2 copies from [head..end] and [start..head]
	 */
	do {
		size_t space_to_end = CIRC_SPACE_TO_END(
				circ->head, circ->tail, BBD_BUFF_SIZE);
		size_t copied = min(space_to_end, size);

		memcpy(circ->buf + circ->head, buf + wr_size, copied);
		size -= copied;
		wr_size += copied;
		circ->head = (circ->head + copied) & (BBD_BUFF_SIZE - 1);

	} while (size > 0 && CIRC_SPACE(circ->head, circ->tail, BBD_BUFF_SIZE));
skip:
	mutex_unlock(&bbd->priv[minor].lock);

	/* Wake up reader */
	wake_up(&bbd->priv[minor].poll_wait);

	return wr_size;
}

ssize_t bbd_request_mcu(bool on)
{
	pr_info("%s(%s) called", __func__, (on) ? "On" : "Off");
	if (on)
		return bbd_on_read(bbd_ptr, BBD_MINOR_CONTROL,
			GPSD_SENSOR_ON, strlen(GPSD_SENSOR_ON) + 1);

	bbd_ptr->ssp_cb->on_mcu_ready(bbd_ptr->ssp_priv, false);
	return bbd_on_read(bbd_ptr, BBD_MINOR_CONTROL,
		GPSD_SENSOR_OFF, strlen(GPSD_SENSOR_OFF) + 1);
}
EXPORT_SYMBOL(bbd_request_mcu);

/*
 * PM Operation Functions
 */
static int bbd_suspend(struct bbd_device *bbd, pm_message_t state)
{
#ifdef DEBUG_1HZ_STAT
	bbd_disable_stat(bbd);
#endif
#if IS_ENABLED(CONFIG_SENSORS_SSP)
	/* Call SSP suspend */
	if (pssp_driver->driver.pm && pssp_driver->driver.pm->suspend)
		pssp_driver->driver.pm->suspend(&dummy_spi.dev);
	/* Per (b/203008378#comment3), the following delay is specified to the
	* chips sensor hub system. Moving the delay to within the define removes
	* it when the features is not used. Updating to a non-blocking sleep
	* instead of a busy wait.
	*/
	msleep(20);
#endif

	pr_info("%s --\n", __func__);
	return 0;
}

static int bbd_resume(struct bbd_device *bbd)
{
#if IS_ENABLED(CONFIG_SENSORS_SSP)
	/* Call SSP resume */
	if (pssp_driver->driver.pm && pssp_driver->driver.pm->suspend)
		pssp_driver->driver.pm->resume(&dummy_spi.dev);
#endif
#ifdef DEBUG_1HZ_STAT
	bbd_enable_stat(bbd);
#endif
	return 0;
}

static int bbd_notifier(struct notifier_block *nb,
	unsigned long event, void *data)
{
	struct bbd_device *bbd = container_of(nb,
		struct bbd_device, notifier);
	pm_message_t state = {0};

	switch (event) {
	case PM_SUSPEND_PREPARE:
		state.event = event;
		bbd_suspend(bbd, state);
		break;
	case PM_POST_SUSPEND:
		bbd_resume(bbd);
		break;
	}
	return NOTIFY_OK;
}

/*
 * BBD Device Init and Exit Functions
 */
static const struct file_operations bbd_fops[BBD_DEVICE_INDEX] = {
	/* bbd shmd file operations */
	{
		.owner		  =  THIS_MODULE,
	},
	/* bbd sensor file operations */
	{
		.owner		=  THIS_MODULE,
		.open		=  bbd_common_open,
		.release	=  bbd_common_release,
		.read		=  bbd_common_read,
		.write		=  NULL,
		.poll		=  bbd_common_poll,
	},
	/* bbd control file operations */
	{
		.owner		=  THIS_MODULE,
		.open		=  bbd_common_open,
		.release	=  bbd_common_release,
		.read		=  bbd_common_read,
		.write		=  bbd_control_write,
		.poll		=  bbd_common_poll,
	},
	/* bbd patch file operations */
	{
		.owner		=  THIS_MODULE,
		.open		=  bbd_common_open,
		.release	=  bbd_common_release,
		.read		=  bbd_patch_read,
		.write		=  NULL, /* /dev/bbd_patch is read-only */
		.poll		=  NULL,
	},
	{
		.owner		=  THIS_MODULE,
		.open		=  bbd_common_open,
		.release	=  bbd_common_release,
		.read		=  bbd_urgent_patch_read,
		.write		=  NULL, /* /dev/bbd_patch is read-only */
		.poll		=  NULL,
	},
};

struct bbd_device *bbd_init(struct device *dev)
{
	int minor, ret = -ENOMEM;
	struct timespec64 ts1;
	unsigned long start, elapsed;
	struct bbd_device *bbd;

	ts1 = ktime_to_timespec64(ktime_get_boottime());
	start = ts1.tv_sec * 1000000000ULL + ts1.tv_nsec;

	/* Initialize BBD device */
	bbd = kvzalloc(sizeof(struct bbd_device), GFP_KERNEL);
	if (!bbd) {
		ret = -ENOMEM;
		goto exit;
	}
	bbd_ptr = bbd;

	bbd->patch_wake_lock = wakeup_source_register(NULL, "patch_wake_lock");

	/* Create class which is required for device_create() */
	bbd->class = class_create(THIS_MODULE, "bbd");
	if (IS_ERR(bbd->class)) {
		pr_err("%s() failed to create class \"bbd\"", __func__);
		goto exit;
	}

	ret = alloc_chrdev_region(&bbd->dev_num, 0, BBD_DEVICE_INDEX, "BBD");
	if (ret < 0) {
		pr_err("%s() alloc_chrdev_region failed, ret=%d", __func__, ret);
		goto exit;
	}

	/* Create BBD char devices */
	for (minor = 0; minor < BBD_DEVICE_INDEX; minor++) {
		struct bbd_cdev_priv *bbd_cdev = &bbd->priv[minor];
		struct device *cdev_dev;

		/* Init buf, waitqueue, mutex, etc. */
		bbd_cdev->bbd = bbd;
		bbd_cdev->devno = MKDEV(MAJOR(bbd->dev_num), minor);
		bbd_cdev->name = bbd_dev_name[minor];
		bbd_cdev->read_buf.buf = bbd_cdev->_read_buf;

		init_waitqueue_head(&bbd_cdev->poll_wait);
		mutex_init(&bbd_cdev->lock);

		/* Don't register /dev/bbd_shmd */
		if (minor == BBD_MINOR_SHMD)
			continue;

		/* Register cdev which relates above device number with this BBD device */
		cdev_init(&bbd_cdev->cdev, &bbd_fops[minor]);
		bbd_cdev->cdev.owner = THIS_MODULE;
		bbd_cdev->cdev.ops = &bbd_fops[minor];
		ret = cdev_add(&bbd_cdev->cdev, bbd_cdev->devno, 1);
		if (ret) {
			pr_err("%s() failed to cdev_add() \"%s\", ret=%d",
					__func__, bbd_dev_name[minor], ret);
			unregister_chrdev_region(bbd_cdev->devno, 1);
			goto free_class;
		}

		/* Let it show in FS */
		cdev_dev = device_create(bbd->class, NULL,
				bbd_cdev->devno, bbd, "%s", bbd_dev_name[minor]);
		if (IS_ERR_OR_NULL(cdev_dev)) {
			pr_err("%s() failed to device_create() \"%s\", ret=%d",
					__func__, bbd_dev_name[minor], ret);
			unregister_chrdev_region(bbd_cdev->devno, 1);
			cdev_del(&bbd_cdev->cdev);
			goto free_class;
		}

		pr_info("%s(%d,%d) registered /dev/%s\n",
				__func__, MAJOR(bbd->dev_num), minor, bbd_dev_name[minor]);
	}

	/* Register sysfs entry */
	bbd->kobj = kobject_create_and_add("bbd", NULL);
	if (!bbd->kobj) {
		pr_err("%s() failed", __func__);
		goto free_class;
	}

	ret = sysfs_create_group(bbd->kobj, &bbd_group);
	if (ret) {
		pr_err("%s() failed. ret = %d", __func__, ret);
		goto free_kobj;
	}

	/* Register PM */
	bbd->notifier.notifier_call = bbd_notifier;
	ret = register_pm_notifier(&bbd->notifier);
	if (ret) {
		pr_err("%s() failed. ret = %d", __func__, ret);
		goto remove_group;
	}

#if IS_ENABLED(CONFIG_SENSORS_SSP)
	/* Now, we can initialize SSP */
	ret = device_register(&dummy_spi.dev);
	if (ret == 0) {
		struct spi_device *spi = to_spi_device(dev);
		void *org_priv, *new_priv;

		org_priv = spi_get_drvdata(spi);
		pssp_driver->probe(spi);
		new_priv = spi_get_drvdata(spi);
		spi_set_drvdata(spi, org_priv);
		spi_set_drvdata(&dummy_spi, new_priv);
	} else {
		pr_err("BBD:%s() failed, ret = %d", __func__, ret);
		goto unregister_pm;
	}
#endif

	ts1 = ktime_to_timespec64(ktime_get_boottime());
	elapsed = (ts1.tv_sec * 1000000000ULL + ts1.tv_nsec) - start;
	pr_info("%s %lu nsec elapsed\n", __func__, elapsed);

#ifdef DEBUG_1HZ_STAT
	bbd_init_stat(bbd);
#endif

#ifdef CONFIG_LHD_KILLER
	bbd_init_lk(bbd);
#endif

	return bbd;

unregister_pm:
	unregister_pm_notifier(&bbd->notifier);
remove_group:
	sysfs_remove_group(bbd->kobj, &bbd_group);
free_kobj:
	kobject_put(bbd->kobj);
free_class:
	while (--minor > BBD_MINOR_SHMD) {
		dev_t devno = MKDEV(MAJOR(bbd->dev_num), minor);
		struct cdev *cdev = &bbd->priv[minor].cdev;

		device_destroy(bbd->class, devno);
		cdev_del(cdev);
		unregister_chrdev_region(devno, 1);
	}
	class_destroy(bbd->class);
exit:
	kvfree(bbd);
	bbd_ptr = NULL;
	return NULL;
}
EXPORT_SYMBOL_GPL(bbd_init);

void bbd_exit(struct device *dev)
{
	int minor;

#if IS_ENABLED(CONFIG_SENSORS_SSP)
	/* Shutdown SSP first */
	pssp_driver->shutdown(&dummy_spi);
#endif

	unregister_pm_notifier(&bbd_ptr->notifier);

	/* Remove sysfs entry */
	sysfs_remove_group(bbd_ptr->kobj, &bbd_group);
	kobject_put(bbd_ptr->kobj);

	/* Remove BBD char devices */
	for (minor = BBD_MINOR_SENSOR; minor < BBD_DEVICE_INDEX; minor++) {
		struct bbd_cdev_priv *bbd_cdev = &bbd_ptr->priv[minor];

		device_destroy(bbd_ptr->class, bbd_cdev->devno);
		cdev_del(&bbd_cdev->cdev);
		unregister_chrdev_region(bbd_cdev->devno, 1);

		pr_info("(%d,%d) registered /dev/%s\n",
			MAJOR(bbd_ptr->dev_num), minor, bbd_dev_name[minor]);
	}

#ifdef DEBUG_1HZ_STAT
	bbd_exit_stat(bbd_ptr);
#endif

#ifdef CONFIG_LHD_KILLER
	bbd_exit_lk(bbd_ptr);
#endif

	/* Remove class */
	class_destroy(bbd_ptr->class);
	kvfree(bbd_ptr);
	bbd_ptr = NULL;
}
EXPORT_SYMBOL(bbd_exit);

MODULE_AUTHOR("Broadcom");
MODULE_LICENSE("Dual BSD/GPL");
