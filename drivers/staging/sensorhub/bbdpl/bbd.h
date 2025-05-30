/* SPDX-License-Identifier: GPL-2.0
 * Copyright 2014 Broadcom Corporation
 *
 * The BBD (Broadcom Bridge Driver)
 *
 */

#ifndef __BBD_H__
#define __BBD_H__

#include <linux/device.h>
#include <linux/cdev.h>
#include <linux/circ_buf.h>
#include <linux/firmware.h>
#include <linux/sec_detect.h>

#pragma pack(4)
//typedef unsigned char   uint8_t;
//typedef unsigned short  uint16_t;
//typedef unsigned        uint32_t;

union long_union_t
{
	unsigned char uc[sizeof(unsigned long)];
	unsigned long ul;
};

union short_union_t
{
	unsigned char  uc[sizeof(unsigned short)];
	unsigned short us;
};
#pragma pack()


#define BBD_DEVICE_MAJOR	239
enum {
	BBD_MINOR_SHMD	    	= 0,
	BBD_MINOR_SENSOR    	= 1,
	BBD_MINOR_CONTROL   	= 2,
	BBD_MINOR_PATCH     	= 3,
	BBD_MINOR_URGENT_PATCH 	= 4,
	//BBD_MINOR_SSI_SPI_DEBUG = 5,	//NOT supported yet
	BBD_DEVICE_INDEX
};

#define BBD_MAX_DATA_SIZE	 4096  /* max data size for transition  */

#define BBD_CTRL_RESET_REQ	"BBD:RESET_REQ"
#define ESW_CTRL_READY		"ESW:READY"
#define ESW_CTRL_NOTREADY	"ESW:NOTREADY"
#define ESW_CTRL_CRASHED	"ESW:CRASHED"
#define BBD_CTRL_DEBUG_ON       "BBD:DEBUG=1"
#define BBD_CTRL_DEBUG_OFF      "BBD:DEBUG=0"
#define BBD_CTRL_PASSTHRU_ON    "BBD:PassThru=1"
#define BBD_CTRL_PASSTHRU_OFF   "BBD:PassThru=0"
#define SSP_DEBUG_ON		"SSP:DEBUG=1"
#define SSP_DEBUG_OFF		"SSP:DEBUG=0"
#define SSP_GET_HW_REV		"SSP:GET_HW_REV"
#define SSP_GET_AP_REV		"SSP:GET_AP_REV"
#define SSP_OIS_NOTIFY_RESET	"SSP:OIS_NOTIFY_RESET"
#define SSI_DEBUG_ON		"SSI:DEBUG=1"
#define SSI_DEBUG_OFF		"SSI:DEBUG=0"
#define PZC_DEBUG_ON		"PZC:DEBUG=1"
#define PZC_DEBUG_OFF		"PZC:DEBUG=0"
#define RNG_DEBUG_ON		"RNG:DEBUG=1"
#define RNG_DEBUG_OFF		"RNG:DEBUG=0"
#define BBD_CTRL_SSI_PATCH_BEGIN	"SSI:PassThru=1"
#define BBD_CTRL_SSI_PATCH_END		"SSI:PassThru=0"
#define GPSD_SENSOR_ON		"GPSD:SENSOR_ON"
#define GPSD_SENSOR_OFF		"GPSD:SENSOR_OFF"
#define BBD_CTRL_GPS_ON		"GPSD:CORE_ON"
#define BBD_CTRL_GPS_OFF		"GPSD:CORE_OFF"
#define BBD_CTRL_LHD_STOP		"LHD:STOP"
#define BBD_CTRL_ANDROID_VERSION "SSP:ANDROID_VERSION:"

#define DEBUG_1HZ_STAT

#define HSI_ERROR_STATUS              0x2C
#define HSI_ERROR_STATUS_LPBK_ERROR       0x01
#define HSI_ERROR_STATUS_STRM_FIFO_OVFL   0x02
#define HSI_ERROR_STATUS_AHB_BUS_ERROR    0x04
#define HSI_ERROR_STATUS_PATCH_ERROR      0x10
#define HSI_ERROR_STATUS_ALL_ERRORS       (HSI_ERROR_STATUS_LPBK_ERROR|\
		HSI_ERROR_STATUS_STRM_FIFO_OVFL|HSI_ERROR_STATUS_AHB_BUS_ERROR|HSI_ERROR_STATUS_PATCH_ERROR)

#define HSI_STATUS                          0x30
#define HSI_INTR_MASK                 0x40104034
#define HSI_RNGDMA_RX_BASE_ADDR       0x40104040
#define HSI_RNGDMA_RX_SW_ADDR_OFFSET  0x40104050
#define HSI_RNGDMA_TX_BASE_ADDR       0x40104060
#define HSI_RNGDMA_TX_SW_ADDR_OFFSET  0x40104070
#define HSI_CTRL                      0x40104090
#define HSI_RESETN                    0x40104090
#define HSI_ADL_ABR_CONTROL           0x401040a0
#define HSI_STRM_FIFO_STATUS          0x40104100
#define HSI_CMND_FIFO_STATUS          0x40104104

#define URGENT_FIRMWARE_PATH "sensorhub/urgent.patch"
#define URGENT_FIRMWARE_TEST_PATH "test/sensorhub/urgent.patch"

#define BBD_BUFF_SIZE (PAGE_SIZE * 2)

struct bbd_device;

#ifdef DEBUG_1HZ_STAT
enum {
	STAT_TX_LHD = 0,
	STAT_TX_SSP,
	STAT_TX_RPC,
	STAT_TX_TL,
	STAT_TX_SSI,

	STAT_RX_SSI,
	STAT_RX_TL,
	STAT_RX_RPC,
	STAT_RX_SSP,
	STAT_RX_LHD,

	STAT_MAX
};

struct bbd_stat {
	struct bbd_device *bbd;
	bool enabled;

	u64 ts_irq;

	u64 min_rx_lat; // = (u64)-1
	u64 min_rx_dur; // = (u64)-1

	u64 max_rx_lat; // = 0
	u64 max_rx_dur; // = 0

	volatile u64 stat[STAT_MAX];

	struct timer_list timer;
	struct work_struct work;
	struct workqueue_struct *workq;
};

void bbd_update_stat(struct bbd_device *bbd, int index, unsigned int count);
void bbd_enable_stat(struct bbd_device *bbd);
void bbd_disable_stat(struct bbd_device *bbd);
#endif

struct bbd_cdev_priv {
	struct bbd_device *bbd;
	const char *name;
	struct cdev cdev;			/* char device */
	dev_t devno;
	bool busy;
	struct circ_buf read_buf;		/* LHD reads from BBD */
	struct mutex lock;			/* Lock for read_buf */
	char _read_buf[BBD_BUFF_SIZE];		/* LHD reads from BBD */
	char write_buf[BBD_BUFF_SIZE];		/* LHD writes into BBD */
	wait_queue_head_t poll_wait;		/* for poll */
};

struct lhd_killer {
	struct bbd_device *bbd;

	bool enabled;
	long timeout_sec;

	struct task_struct *lhd;
	bool resetting;

	bool timer_enabled;
	struct timer_list timer;
	struct work_struct work;
	struct workqueue_struct *workq;
	spinlock_t lock;

};

struct bbd_device {
	struct kobject *kobj;			/* for sysfs register */
	struct class *class;			/* for device_create */
	dev_t dev_num;
#ifdef DEBUG_1HZ_STAT
	struct bbd_stat stat1hz;
#endif
	struct notifier_block notifier;
	struct bbd_cdev_priv priv[BBD_DEVICE_INDEX];/* individual structures */
	struct wakeup_source *patch_wake_lock;
	bool db;	/* debug flag */
	bool ssi_dbg;
	bool ssi_dbg_pzc;
	bool ssi_dbg_rng;
#ifdef CONFIG_SENSORS_SSP
	bool ssp_dbg;
	bool ssp_pkt_dbg;
#endif
	void *ssp_priv;	/* private data pointer */
	struct bbd_callbacks *ssp_cb;	/* callbacks for SSP */
	struct lhd_killer lk;
};

extern int android_version;

/** callback for incoming data from 477x to senser hub driver **/
struct bbd_callbacks {
	int (*on_packet)(void *ssh_data, const char *buf, size_t size);
	int (*on_packet_alarm)(void *ssh_data);
	int (*on_control)(void *ssh_data, const char *str_ctrl);
	int (*on_mcu_ready)(void *ssh_data, bool ready);
	int (*on_mcu_reset)(void *ssh_data, bool IsNoResp);
};

extern void	bbd_register(void *ext_data, struct bbd_callbacks *pcallbacks);
extern ssize_t	bbd_send_packet(unsigned char *buf, size_t size);
extern ssize_t	bbd_pull_packet(unsigned char *buf, size_t size, unsigned int timeout_ms);
extern int	bbd_mcu_reset(bool IsNoResp);
extern struct bbd_device *bbd_init(struct device *dev);
extern void bbd_exit(struct device *dev);
extern void bcm_ssi_debug(struct device *dev, int type, bool value);
extern int	request_firmware_update(const char *path, const struct firmware **fw_entry);
#endif /* __BBD_H__ */
