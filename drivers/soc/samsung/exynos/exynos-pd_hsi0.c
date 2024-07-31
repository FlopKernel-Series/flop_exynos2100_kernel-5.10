// SPDX-License-Identifier: GPL-2.0-only
/*
 * Regulator control for Exynos PM HSI0 domain
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of_platform.h>
#include <linux/pm_runtime.h>
#include <soc/samsung/exynos-pd_hsi0.h>

static struct exynos_pd_hsi0_data *exynos_pd_hsi0_get_struct(void)
{
	struct device_node *np;
	struct platform_device *pdev;

	np = of_find_compatible_node(NULL, NULL, "exynos-pd-hsi0");
	if (np) {
		pdev = of_find_device_by_node(np);
		of_node_put(np);
		if (pdev)
			return platform_get_drvdata(pdev);
	}

	pr_err("%s: fail to get exynos_pd_hsi0_data\n", __func__);
	return NULL;
}

int exynos_pd_hsi0_set_voltage(int voltage)
{
	struct exynos_pd_hsi0_data *hsi0_data;
	int ret;

	hsi0_data = exynos_pd_hsi0_get_struct();
	if (!hsi0_data)
		return -ENODEV;

	if (hsi0_data->vdd085_usb == NULL) {
		dev_err(hsi0_data->dev, "not defined vdd085_usb regulator\n");
		return -ENODEV;
	}

	ret = regulator_set_voltage(hsi0_data->vdd085_usb, voltage, voltage);
	if (ret)
		dev_err(hsi0_data->dev, "failed to set vdd085_usb voltage: %dmV\n", voltage);
	else
		dev_info(hsi0_data->dev, "USB 0.85 PHY: %dmV\n", voltage);

	return ret;
}
EXPORT_SYMBOL_GPL(exynos_pd_hsi0_set_voltage);

static void exynos_pd_hsi0_ldo_control(struct exynos_pd_hsi0_data *hsi0_data, bool on)
{
	int ret1, ret2, ret3;

	if (hsi0_data->vdd085_usb == NULL ||
			hsi0_data->vdd18_usb == NULL ||
			hsi0_data->vdd33_usb == NULL) {
		dev_err(hsi0_data->dev, "not defined regulators\n");
		return;
	}

	if (on) {
		if (hsi0_data->is_ldo_on)
			return;

		ret1 = regulator_enable(hsi0_data->vdd085_usb);
		if (ret1) {
			dev_err(hsi0_data->dev, "failed to enable vdd085_usb\n");
			return;
		}

		ret1 = regulator_enable(hsi0_data->vdd18_usb);
		if (ret1) {
			dev_err(hsi0_data->dev, "failed to enable vdd18_usb\n");
			regulator_disable(hsi0_data->vdd085_usb);
			return;
		}

		ret1 = regulator_enable(hsi0_data->vdd33_usb);
		if (ret1) {
			dev_err(hsi0_data->dev, "failed to enable vdd33_usb\n");
			regulator_disable(hsi0_data->vdd085_usb);
			regulator_disable(hsi0_data->vdd18_usb);
			return;
		}

		hsi0_data->is_ldo_on = 1;
	} else {
		if (!hsi0_data->is_ldo_on)
			return;

		ret1 = regulator_disable(hsi0_data->vdd085_usb);
		ret2 = regulator_disable(hsi0_data->vdd18_usb);
		ret3 = regulator_disable(hsi0_data->vdd33_usb);
		if (ret1 || ret2 || ret3)
			dev_err(hsi0_data->dev, "failed to disable LDOs: %d %d %d\n",
				ret1, ret2, ret3);

		hsi0_data->is_ldo_on = 0;
	}

	return;
}

int exynos_pd_hsi0_ldo_manual_control(bool on)
{
	struct exynos_pd_hsi0_data *hsi0_data;

	hsi0_data = exynos_pd_hsi0_get_struct();
	if (!hsi0_data)
		return -ENODEV;

	mutex_lock(&hsi0_data->power_lock);
	exynos_pd_hsi0_ldo_control(hsi0_data, on);
	mutex_unlock(&hsi0_data->power_lock);

	return 0;

}
EXPORT_SYMBOL_GPL(exynos_pd_hsi0_ldo_manual_control);

bool exynos_pd_hsi0_get_ldo_status(void)
{
	struct exynos_pd_hsi0_data *hsi0_data;

	hsi0_data = exynos_pd_hsi0_get_struct();
	if (!hsi0_data)
		return false;

	if (regulator_is_enabled(hsi0_data->vdd085_usb) &&
			regulator_is_enabled(hsi0_data->vdd18_usb) &&
	    regulator_is_enabled(hsi0_data->vdd33_usb))
		return true;

	return false;
}
EXPORT_SYMBOL_GPL(exynos_pd_hsi0_get_ldo_status);

void exynos_pd_hsi0_write_lock(void)
{
	struct exynos_pd_hsi0_data *hsi0_data;

	hsi0_data = exynos_pd_hsi0_get_struct();
	if (!hsi0_data)
		return;

	mutex_lock(&hsi0_data->power_lock);

	return;
}
EXPORT_SYMBOL_GPL(exynos_pd_hsi0_write_lock);

void exynos_pd_hsi0_write_unlock(void)
{
	struct exynos_pd_hsi0_data *hsi0_data;

	hsi0_data = exynos_pd_hsi0_get_struct();
	if (!hsi0_data)
		return;

	mutex_unlock(&hsi0_data->power_lock);

	return;
}
EXPORT_SYMBOL_GPL(exynos_pd_hsi0_write_unlock);

static int exynos_pd_hsi0_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct exynos_pd_hsi0_data *hsi0_data;

	hsi0_data = devm_kzalloc(dev, sizeof(*hsi0_data), GFP_KERNEL);
	if (!hsi0_data)
		return -ENOMEM;

	platform_set_drvdata(pdev, hsi0_data);
	hsi0_data->dev = dev;

	hsi0_data->vdd33_usb = devm_regulator_get(dev, "vdd33_usb");
	if (IS_ERR(hsi0_data->vdd33_usb)) {
		dev_err(dev, "get vdd33_usb regulator failed: %ld\n",
				PTR_ERR(hsi0_data->vdd33_usb));
		return PTR_ERR(hsi0_data->vdd33_usb);
	}

	hsi0_data->vdd18_usb = devm_regulator_get(dev, "vdd18_usb");
	if (IS_ERR(hsi0_data->vdd18_usb)) {
		dev_err(dev, "get vdd18_usb regulator failed: %ld\n",
				PTR_ERR(hsi0_data->vdd18_usb));
		return PTR_ERR(hsi0_data->vdd18_usb);
	}

	hsi0_data->vdd085_usb = devm_regulator_get(dev, "vdd085_usb");
	if (IS_ERR(hsi0_data->vdd085_usb)) {
		dev_err(dev, "get vdd085_usb regulator failed: %ld\n",
				PTR_ERR(hsi0_data->vdd085_usb));
		return PTR_ERR(hsi0_data->vdd085_usb);
	}
	mutex_init(&hsi0_data->power_lock);

	/* vote on due to the regulators already turned on */
	exynos_pd_hsi0_ldo_manual_control(true);

	pm_runtime_enable(dev);
	return 0;
}

static int exynos_pd_hsi0_remove(struct platform_device *pdev)
{
	struct exynos_pd_hsi0_data *hsi0_data = platform_get_drvdata(pdev);

	kfree(hsi0_data);

	return 0;
}

static const struct of_device_id hsi0_of_match[] = {
	{ .compatible = "exynos-pd-hsi0", },
	{},
};

static struct platform_driver exynos_pd_hsi0 = {
	.probe = exynos_pd_hsi0_probe,
	.remove = exynos_pd_hsi0_remove,
	.driver = {
		.name = "exynos_pd_hsi0",
		.of_match_table = hsi0_of_match,
		.owner = THIS_MODULE,
	},
};

static int exynos_pd_hsi0_init(void)
{
	return platform_driver_register(&exynos_pd_hsi0);
}
fs_initcall(exynos_pd_hsi0_init);

static void exynos_pd_hsi0_exit(void)
{
	platform_driver_unregister(&exynos_pd_hsi0);
}
module_exit(exynos_pd_hsi0_exit);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("control regulators for exynos pd_hsi0 domain");
