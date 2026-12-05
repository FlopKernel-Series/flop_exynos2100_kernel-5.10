/*
 *  sec_charging_modprobe.c
 *  Samsung Mobile Battery Driver
 *
 *  Copyright (C) 2021 Samsung Electronics
 *
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */

#include <linux/atomic.h>

#include "sec_charging_modprobe.h"

#define MODPROB_TIMEOUT 20000

#if IS_MODULE(CONFIG_BATTERY_SAMSUNG)
static DECLARE_WAIT_QUEUE_HEAD(dev_wait);
static atomic_t dev_init = ATOMIC_INIT(0);

void sec_chg_init_gdev(void)
{
	atomic_set(&dev_init, 0);
}

int sec_chg_set_dev_init(unsigned int dev)
{
	atomic_or(dev, &dev_init);
	wake_up(&dev_wait);

	return 0;
}
EXPORT_SYMBOL(sec_chg_set_dev_init);

void sec_chg_check_modprobe(void)
{
	unsigned int check_dev = 0;

	check_dev |= SC_DEV_FG | SC_DEV_MAIN_CHG;
#if IS_ENABLED(CONFIG_DIRECT_CHARGING)
	check_dev |= SC_DEV_DIR_CHG | SC_DEV_SEC_DIR_CHG;
#endif
#if IS_ENABLED(CONFIG_WIRELESS_CHARGING)
	check_dev |= SC_DEV_WRL_CHG;
#endif

	if (!wait_event_timeout(dev_wait,
		(atomic_read(&dev_init) & check_dev) == check_dev, msecs_to_jiffies(MODPROB_TIMEOUT)))
		pr_info("%s: dev_init timeout(0x%x)\n", __func__, atomic_read(&dev_init));
	else
		pr_info("%s: takes time to wait(0x%x)\n", __func__, atomic_read(&dev_init));
}
EXPORT_SYMBOL(sec_chg_check_modprobe);
#endif
