// SPDX-License-Identifier: GPL-2.0-only
/*
 * kernel/ksysfs.c - sysfs attributes in /sys/kernel, which
 * 		     are not related to any other subsystem
 *
 * Copyright (C) 2004 Kay Sievers <kay.sievers@vrfy.org>
 */

#include <linux/kobject.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/export.h>
#include <linux/init.h>
#include <linux/kexec.h>
#include <linux/profile.h>
#include <linux/stat.h>
#include <linux/sched.h>
#include <linux/capability.h>
#include <linux/throttlers_protection.h>
#include <linux/dcache.h>
#include <linux/file.h>
#include <linux/mm.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/sched/task.h>
#include <linux/compiler.h>
#include <linux/binfmts.h>
#include <linux/floppykernel.h>
#include <linux/sched/mm.h>

#include <linux/rcupdate.h>	/* rcu_expedited and rcu_normal */

#define KERNEL_ATTR_RO(_name) \
static struct kobj_attribute _name##_attr = __ATTR_RO(_name)

#define KERNEL_ATTR_RW(_name) \
static struct kobj_attribute _name##_attr = \
	__ATTR(_name, 0644, _name##_show, _name##_store)

/* current uevent sequence number */
static ssize_t uevent_seqnum_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%llu\n", (unsigned long long)uevent_seqnum);
}
KERNEL_ATTR_RO(uevent_seqnum);

#ifdef CONFIG_UEVENT_HELPER
/* uevent helper program, used during early boot */
static ssize_t uevent_helper_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%s\n", uevent_helper);
}
static ssize_t uevent_helper_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	if (count+1 > UEVENT_HELPER_PATH_LEN)
		return -ENOENT;
	memcpy(uevent_helper, buf, count);
	uevent_helper[count] = '\0';
	if (count && uevent_helper[count-1] == '\n')
		uevent_helper[count-1] = '\0';
	return count;
}
KERNEL_ATTR_RW(uevent_helper);
#endif

#ifdef CONFIG_PROFILING
static ssize_t profiling_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", prof_on);
}
static ssize_t profiling_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	int ret;

	if (prof_on)
		return -EEXIST;
	/*
	 * This eventually calls into get_option() which
	 * has a ton of callers and is not const.  It is
	 * easiest to cast it away here.
	 */
	profile_setup((char *)buf);
	ret = profile_init();
	if (ret)
		return ret;
	ret = create_proc_profile();
	if (ret)
		return ret;
	return count;
}
KERNEL_ATTR_RW(profiling);
#endif

#ifdef CONFIG_KEXEC_CORE
static ssize_t kexec_loaded_show(struct kobject *kobj,
				 struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", !!kexec_image);
}
KERNEL_ATTR_RO(kexec_loaded);

static ssize_t kexec_crash_loaded_show(struct kobject *kobj,
				       struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", kexec_crash_loaded());
}
KERNEL_ATTR_RO(kexec_crash_loaded);

static ssize_t kexec_crash_size_show(struct kobject *kobj,
				       struct kobj_attribute *attr, char *buf)
{
	ssize_t size = crash_get_memory_size();

	if (size < 0)
		return size;

	return sprintf(buf, "%zd\n", size);
}
static ssize_t kexec_crash_size_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	unsigned long cnt;
	int ret;

	if (kstrtoul(buf, 0, &cnt))
		return -EINVAL;

	ret = crash_shrink_memory(cnt);
	return ret < 0 ? ret : count;
}
KERNEL_ATTR_RW(kexec_crash_size);

#endif /* CONFIG_KEXEC_CORE */

#ifdef CONFIG_CRASH_CORE

static ssize_t vmcoreinfo_show(struct kobject *kobj,
			       struct kobj_attribute *attr, char *buf)
{
	phys_addr_t vmcore_base = paddr_vmcoreinfo_note();
	return sprintf(buf, "%pa %x\n", &vmcore_base,
			(unsigned int)VMCOREINFO_NOTE_SIZE);
}
KERNEL_ATTR_RO(vmcoreinfo);

#endif /* CONFIG_CRASH_CORE */

/* whether file capabilities are enabled */
static ssize_t fscaps_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", file_caps_enabled);
}
KERNEL_ATTR_RO(fscaps);

#ifndef CONFIG_TINY_RCU
int rcu_expedited;
static ssize_t rcu_expedited_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", READ_ONCE(rcu_expedited));
}
static ssize_t rcu_expedited_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	if (kstrtoint(buf, 0, &rcu_expedited))
		return -EINVAL;

	return count;
}
KERNEL_ATTR_RW(rcu_expedited);

int rcu_normal;
static ssize_t rcu_normal_show(struct kobject *kobj,
			       struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", READ_ONCE(rcu_normal));
}
static ssize_t rcu_normal_store(struct kobject *kobj,
				struct kobj_attribute *attr,
				const char *buf, size_t count)
{
	if (kstrtoint(buf, 0, &rcu_normal))
		return -EINVAL;

	return count;
}
KERNEL_ATTR_RW(rcu_normal);
#endif /* #ifndef CONFIG_TINY_RCU */

static DEFINE_MUTEX(throttlers_mode_lock);
static BLOCKING_NOTIFIER_HEAD(throttlers_chain);
static enum throttlers_mode protection_mode;

enum throttlers_mode throttlers_protection_mode(void)
{
	return init_protection_enabled() ? READ_ONCE(protection_mode) : THROTTLERS_OFF;
}
EXPORT_SYMBOL_GPL(throttlers_protection_mode);

static bool is_init_booster_str(const char *str, size_t perf_prefix_len)
{
	return init_protection_enabled() &&
	       (!strcmp(str, "init") || !strcmp(str, "NodeLooperThrea") ||
		!strcmp(str, "iod") || !strcmp(str, "iop@") ||
		!strcmp(str, "PERFD-SERVER") ||
		!strncmp(str, "system_perf_ini", perf_prefix_len));
}

static bool throttlers_comm(const char *comm)
{
	return !strcmp(comm, "HyPerThread") || !strcmp(comm, "argosd") ||
	       is_init_booster_str(comm, 9);
}

bool throttlers_current(void)
{
	struct name_snapshot name;
	const char *name_str;
	struct file *exe;
	char comm[TASK_COMM_LEN];
	bool matched;

	if (!current->mm)
		return false;

	get_task_comm(comm, current);
	if (throttlers_comm(comm))
		return true;

	if (!thread_group_leader(current)) {
		get_task_comm(comm, current->group_leader);
		if (throttlers_comm(comm))
			return true;
	}

	exe = get_mm_exe_file(current->mm);
	if (!exe)
		return false;

	take_dentry_name_snapshot(&name, exe->f_path.dentry);
	name_str = name.name.name;
	matched = !strcmp(name_str, "argosd") ||
		  !strncmp(name_str, "vendor.samsung.hardware.hyper-service",
			   sizeof("vendor.samsung.hardware.hyper-service") - 1) ||
		  is_init_booster_str(name_str, sizeof("system_perf_ini") - 1);
	release_dentry_name_snapshot(&name);
	fput(exe);

	return matched;
}
EXPORT_SYMBOL_GPL(throttlers_current);

bool task_is_booster(struct task_struct *tsk)
{
	struct name_snapshot name;
	struct file *exe;
	char comm[TASK_COMM_LEN];
	bool matched;

	if (!init_protection_enabled())
		return false;

	/*
	 * PID 1 is Android init itself: its comm and exe are both
	 * "init", and init.rc performs legitimate sysctl/scheduler
	 * writes from PID 1. Only unrelated processes that merely
	 * carry an init-like name count as boosters here.
	 */
	if (tsk->pid == 1)
		return false;

	get_task_comm(comm, tsk);
	if (is_init_booster_str(comm, 9))
		return true;

	if (!thread_group_leader(tsk)) {
		get_task_comm(comm, tsk->group_leader);
		if (is_init_booster_str(comm, 9))
			return true;
	}

	exe = get_task_exe_file(tsk);
	if (!exe)
		return false;

	take_dentry_name_snapshot(&name, exe->f_path.dentry);
	matched = is_init_booster_str(name.name.name,
				      sizeof("system_perf_ini") - 1);
	release_dentry_name_snapshot(&name);
	fput(exe);

	return matched;
}
EXPORT_SYMBOL_GPL(task_is_booster);

int throttlers_register_notifier(struct notifier_block *nb)
{
	return blocking_notifier_chain_register(&throttlers_chain, nb);
}
EXPORT_SYMBOL_GPL(throttlers_register_notifier);

int throttlers_unregister_notifier(struct notifier_block *nb)
{
	return blocking_notifier_chain_unregister(&throttlers_chain, nb);
}
EXPORT_SYMBOL_GPL(throttlers_unregister_notifier);

static ssize_t throttlers_protection_show(struct kobject *kobj,
					  struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", throttlers_protection_mode());
}

static ssize_t throttlers_protection_store(struct kobject *kobj,
					   struct kobj_attribute *attr,
					   const char *buf, size_t count)
{
	int mode, ret;

	if (!init_protection_enabled())
		return count;

	ret = kstrtoint(buf, 10, &mode);
	if (ret)
		return ret;

	if (mode < THROTTLERS_OFF || mode > THROTTLERS_MIN_MAX)
		return -EINVAL;

	mutex_lock(&throttlers_mode_lock);
	if (mode != protection_mode) {
		WRITE_ONCE(protection_mode, mode);
		blocking_notifier_call_chain(&throttlers_chain, mode, NULL);
	}
	mutex_unlock(&throttlers_mode_lock);
	return count;
}
KERNEL_ATTR_RW(throttlers_protection);

/*
 * Make /sys/kernel/notes give the raw contents of our kernel .notes section.
 */
extern const void __start_notes __weak;
extern const void __stop_notes __weak;
#define	notes_size (&__stop_notes - &__start_notes)

static ssize_t notes_read(struct file *filp, struct kobject *kobj,
			  struct bin_attribute *bin_attr,
			  char *buf, loff_t off, size_t count)
{
	memcpy(buf, &__start_notes + off, count);
	return count;
}

static struct bin_attribute notes_attr __ro_after_init  = {
	.attr = {
		.name = "notes",
		.mode = S_IRUGO,
	},
	.read = &notes_read,
};

struct kobject *kernel_kobj;
EXPORT_SYMBOL_GPL(kernel_kobj);

static struct attribute * kernel_attrs[] = {
	&fscaps_attr.attr,
	&uevent_seqnum_attr.attr,
#ifdef CONFIG_UEVENT_HELPER
	&uevent_helper_attr.attr,
#endif
#ifdef CONFIG_PROFILING
	&profiling_attr.attr,
#endif
#ifdef CONFIG_KEXEC_CORE
	&kexec_loaded_attr.attr,
	&kexec_crash_loaded_attr.attr,
	&kexec_crash_size_attr.attr,
#endif
#ifdef CONFIG_CRASH_CORE
	&vmcoreinfo_attr.attr,
#endif
#ifndef CONFIG_TINY_RCU
	&rcu_expedited_attr.attr,
	&rcu_normal_attr.attr,
#endif
	&throttlers_protection_attr.attr,
	NULL
};

static const struct attribute_group kernel_attr_group = {
	.attrs = kernel_attrs,
};

static int __init ksysfs_init(void)
{
	int error;

	kernel_kobj = kobject_create_and_add("kernel", NULL);
	if (!kernel_kobj) {
		error = -ENOMEM;
		goto exit;
	}
	error = sysfs_create_group(kernel_kobj, &kernel_attr_group);
	if (error)
		goto kset_exit;

	if (notes_size > 0) {
		notes_attr.size = notes_size;
		error = sysfs_create_bin_file(kernel_kobj, &notes_attr);
		if (error)
			goto group_exit;
	}

	return 0;

group_exit:
	sysfs_remove_group(kernel_kobj, &kernel_attr_group);
kset_exit:
	kobject_put(kernel_kobj);
exit:
	return error;
}

core_initcall(ksysfs_init);
