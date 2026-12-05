/*
 *  sb_mfc.c
 *  Samsung Mobile SEC Battery MFC Driver
 *
 *  Copyright (C) 2021 Samsung Electronics
 *
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */

#include <linux/delay.h>
#include <linux/module.h>
#include <linux/of_gpio.h>
#include <linux/power_supply.h>

#include <linux/battery/sb_mfc.h>
#include <linux/battery/sec_battery_common.h>

#if IS_ENABLED(CONFIG_SEC_MPARAM) || (IS_MODULE(CONFIG_SEC_PARAM) && defined(CONFIG_ARCH_EXYNOS))
extern unsigned int wireless_ic;
#else
static unsigned int __read_mostly wireless_ic;
module_param(wireless_ic, uint, 0444);
#endif

static int sb_mfc_read_chip_id(struct i2c_client *client)
{
	u8 reg[2] = { 0, 0 };
	u8 id;
	struct i2c_msg msg[] = {
		{ .addr = client->addr, .len = sizeof(reg), .buf = reg },
		{ .addr = client->addr, .flags = I2C_M_RD, .len = 1, .buf = &id },
	};
	int ret, i;

	for (i = 0; i < 3; i++) {
		ret = i2c_transfer(client->adapter, msg, ARRAY_SIZE(msg));
		if (ret == ARRAY_SIZE(msg))
			return id;
	}

	return ret < 0 ? ret : -EIO;
}

int sb_mfc_detect_chip(struct i2c_client *client)
{
	struct device_node *np = client->dev.of_node;
	const enum power_supply_property uno_prop =
		(enum power_supply_property)POWER_SUPPLY_EXT_PROP_CHARGE_UNO_CONTROL;
	union power_supply_propval uno;
	struct power_supply *charger;
	const char *name;
	int id, gpio, ret;

	id = WRL_PARAM_GET_CHIP_ID(wireless_ic);
	if (id == MFC_CHIP_ID_P9320 || id == MFC_CHIP_ID_S2MIW04)
		return id;

	id = sb_mfc_read_chip_id(client);
	if (id >= 0)
		return id;

	gpio = of_get_named_gpio(np, "battery,wpc_det", 0);
	if (gpio < 0)
		return gpio;
	if (gpio_get_value(gpio))
		return id;

	ret = of_property_read_string(np, "battery,charger_name", &name);
	if (ret)
		return ret;

	charger = power_supply_get_by_name(name);
	if (!charger)
		return -EPROBE_DEFER;

	ret = power_supply_get_property(charger, uno_prop, &uno);
	if (ret)
		goto put_charger;
	if (uno.intval) {
		ret = id;
		goto put_charger;
	}

	uno.intval = 1;
	ret = power_supply_set_property(charger, uno_prop, &uno);
	if (!ret) {
		msleep(200);
		ret = sb_mfc_read_chip_id(client);
		uno.intval = 0;
		power_supply_set_property(charger, uno_prop, &uno);
	}

put_charger:
	power_supply_put(charger);

	return ret;
}
EXPORT_SYMBOL_GPL(sb_mfc_detect_chip);

MODULE_DESCRIPTION("Samsung Battery MFC");
MODULE_AUTHOR("Samsung Electronics");
MODULE_LICENSE("GPL");
