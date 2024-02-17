/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (C) 2023 Google LLC.
 */

#ifndef __EXYNOS_PD_HSI0_H
#define __EXYNOS_PD_HSI0_H

#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>

struct exynos_pd_hsi0_data {
	struct device	*dev;
	struct regulator *vdd33_usb;
	struct regulator *vdd18_usb;
	struct regulator *vdd085_usb;
	int is_ldo_on;
};

extern int exynos_pd_hsi0_set_voltage(int voltage);
extern bool exynos_pd_hsi0_get_ldo_status(void);

#endif  /* __EXYNOS_PD_HSI0_H */
