// SPDX-License-Identifier: GPL-2.0-only
/*
 * 5.4 EMS sysfs compatibility shims for legacy userspace
 */

#include <linux/device.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>

#include "../sched.h"
#include "ems.h"

#define MAX_SUB_MODE_COUNT	5

static int cam_sub_mode;
static int gsdk_sub_mode;

static ssize_t show_sub_mode(char *buf, int val)
{
	return scnprintf(buf, PAGE_SIZE, "%d\n", val);
}

static ssize_t store_sub_mode(const char *buf, size_t count, int *dst)
{
	int sub_mode;

	if (sscanf(buf, "%d", &sub_mode) != 1)
		return -EINVAL;

	if (sub_mode < 0 || sub_mode >= MAX_SUB_MODE_COUNT)
		return -EINVAL;

	*dst = sub_mode;
	return count;
}

static ssize_t req_cam_sub_mode_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	return show_sub_mode(buf, cam_sub_mode);
}

static ssize_t req_cam_sub_mode_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	return store_sub_mode(buf, count, &cam_sub_mode);
}

static ssize_t req_gsdk_sub_mode_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	return show_sub_mode(buf, gsdk_sub_mode);
}

static ssize_t req_gsdk_sub_mode_store(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	return store_sub_mode(buf, count, &gsdk_sub_mode);
}

static DEVICE_ATTR(req_mode_level, 0644, req_level_show, req_level_store);
static DEVICE_ATTR_RW(req_cam_sub_mode);
static DEVICE_ATTR_RW(req_gsdk_sub_mode);

static struct attribute *compat_emstune_attrs[] = {
	&dev_attr_req_mode_level.attr,
	&dev_attr_req_cam_sub_mode.attr,
	&dev_attr_req_gsdk_sub_mode.attr,
	NULL,
};

static struct attribute_group compat_emstune_attr_group = {
	.name	= "emstune",
	.attrs	= compat_emstune_attrs,
};

static struct kobj_attribute ecs_req_cpus_attr =
	__ATTR(req_cpus, 0644, show_ecs_cpus, store_ecs_cpus);

void ems_compat_init(struct kobject *ems_kobj)
{
	if (sysfs_merge_group(ems_kobj, &compat_emstune_attr_group))
		pr_warn("%s: failed to register emstune compat attrs\n", __func__);

	if (ecs_kobj && sysfs_create_file(ecs_kobj, &ecs_req_cpus_attr.attr))
		pr_warn("%s: failed to register ecs req_cpus compat attr\n", __func__);
}
