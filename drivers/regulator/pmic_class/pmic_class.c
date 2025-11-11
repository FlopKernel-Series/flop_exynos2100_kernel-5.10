/* pmic_class.c
 *
 * Copyright (C) 2014 Samsung Electronics
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include <linux/device.h>
#include <linux/err.h>
#include <linux/regulator/pmic_class.h>
#include <linux/module.h>

/* CAUTION : Do not be declared as external pmic_class  */
static struct class *pmic_class;
static atomic_t pmic_dev;

struct device *pmic_device_create(void *drvdata, const char *fmt)
{
	struct device *dev;

	if (!pmic_class) {
		pr_err("Not yet created class(pmic)!\n");
		BUG();
	}

	if (IS_ERR(pmic_class)) {
		pr_err("Failed to create class(pmic) %ld\n", PTR_ERR(pmic_class));
		BUG();
	}

	dev = device_create(pmic_class, NULL, atomic_inc_return(&pmic_dev),
			drvdata, "%s", fmt);
	if (IS_ERR(dev))
		pr_err("Failed to create device %s %ld\n", fmt, PTR_ERR(dev));
	else
		pr_debug("%s : %s : %d\n", __func__, fmt, dev->devt);

	return dev;
}
EXPORT_SYMBOL(pmic_device_create);

void pmic_device_destroy(dev_t devt)
{
	pr_info("%s : %d\n", __func__, devt);
	device_destroy(pmic_class, devt);
}
EXPORT_SYMBOL(pmic_device_destroy);

static int __init pmic_class_create(void)
{
	pmic_class = class_create(THIS_MODULE, "pmic");

	if (IS_ERR(pmic_class)) {
		pr_err("Failed to create class(pmic) %ld\n", PTR_ERR(pmic_class));
		return PTR_ERR(pmic_class);
	}

	return 0;
}
arch_initcall(pmic_class_create);

MODULE_DESCRIPTION("pmic sysfs");
MODULE_AUTHOR("Samsung Electronics");
MODULE_LICENSE("GPL");
