// SPDX-License-Identifier: GPL-2.0
/*
 * linux/mm/kzerod.c
 *
 * Copyright (C) 2019 Samsung Electronics
 */

#include <linux/freezer.h>
#include <linux/highmem.h>
#include <linux/kthread.h>
#include <linux/magic.h>
#include <linux/migrate.h>
#include <linux/module.h>
#include <linux/mount.h>
#include <linux/pseudo_fs.h>
#include <linux/sizes.h>
#include <uapi/linux/sched/types.h>

#define KZEROD_WMARK_HIGH	((50 * SZ_1M) >> PAGE_SHIFT)
#define KZEROD_WMARK_LOW		(KZEROD_WMARK_HIGH / 2)

static bool kzerod_enabled = true;
static bool kzerod_ready;
static bool kzerod_wakeup;
static bool am_app_launch;

static DECLARE_WAIT_QUEUE_HEAD(kzerod_wait);
static LIST_HEAD(prezeroed_list);
static DEFINE_SPINLOCK(prezeroed_lock);
static unsigned long nr_prezeroed;
static struct inode *kzerod_inode;

unsigned long kzerod_get_zeroed_size(void)
{
	return READ_ONCE(nr_prezeroed);
}

static void try_wake_up_kzerod(void)
{
	lockdep_assert_held(&prezeroed_lock);

	if (kzerod_ready && kzerod_enabled && !am_app_launch &&
	    nr_prezeroed < KZEROD_WMARK_LOW && !kzerod_wakeup) {
		WRITE_ONCE(kzerod_wakeup, true);
		wake_up(&kzerod_wait);
	}
}

struct page *alloc_zeroed_page(void)
{
	struct page *page = NULL;

	if (!READ_ONCE(kzerod_enabled) || !spin_trylock(&prezeroed_lock))
		return NULL;

	if (kzerod_enabled && !list_empty(&prezeroed_list)) {
		struct page *head;

		head = list_first_entry(&prezeroed_list, struct page, lru);
		if (trylock_page(head)) {
			if (page_ref_freeze(head, 1)) {
				list_del(&head->lru);
				head->mapping = NULL;
				nr_prezeroed--;
				page_ref_unfreeze(head, 1);
				page = head;
			}
			unlock_page(head);
		}
	}
	try_wake_up_kzerod();
	spin_unlock(&prezeroed_lock);

	return page;
}

static bool kzerod_add_page(struct page *page)
{
	bool added = false;

	spin_lock(&prezeroed_lock);
	if (kzerod_enabled && nr_prezeroed < KZEROD_WMARK_HIGH) {
		__SetPageMovable(page, kzerod_inode->i_mapping);
		list_add(&page->lru, &prezeroed_list);
		nr_prezeroed++;
		added = true;
	}
	spin_unlock(&prezeroed_lock);

	return added;
}

static void drain_zeroed_pages(void)
{
	struct page *page;

	for (;;) {
		spin_lock(&prezeroed_lock);
		page = list_first_entry_or_null(&prezeroed_list, struct page, lru);
		if (page)
			get_page(page);
		spin_unlock(&prezeroed_lock);
		if (!page)
			break;

		lock_page(page);
		if (PageMovable(page) && !PageIsolated(page) &&
		    page_mapping(page) == kzerod_inode->i_mapping) {
			spin_lock(&prezeroed_lock);
			list_del(&page->lru);
			page->mapping = NULL;
			nr_prezeroed--;
			spin_unlock(&prezeroed_lock);
			put_page(page);
		}
		unlock_page(page);
		put_page(page);
		cond_resched();
	}
}

static bool kzerod_page_isolate(struct page *page, isolate_mode_t mode)
{
	spin_lock(&prezeroed_lock);
	list_del(&page->lru);
	nr_prezeroed--;
	spin_unlock(&prezeroed_lock);

	return true;
}

static int kzerod_page_migrate(struct address_space *mapping, struct page *newpage,
			       struct page *page, enum migrate_mode mode)
{
	copy_highpage(newpage, page);
	get_page(newpage);
	if (!kzerod_add_page(newpage))
		put_page(newpage);

	__ClearPageMovable(page);
	put_page(page);

	return MIGRATEPAGE_SUCCESS;
}

static void kzerod_page_putback(struct page *page)
{
	if (!kzerod_add_page(page)) {
		__ClearPageMovable(page);
		put_page(page);
	}
}

static const struct address_space_operations kzerod_aops = {
	.isolate_page = kzerod_page_isolate,
	.migratepage = kzerod_page_migrate,
	.putback_page = kzerod_page_putback,
};

static int kzerod_init_fs_context(struct fs_context *fc)
{
	return init_pseudo(fc, KZEROD_MAGIC) ? 0 : -ENOMEM;
}

static struct file_system_type kzerod_fs = {
	.name		 = "kzerod",
	.init_fs_context = kzerod_init_fs_context,
	.kill_sb	 = kill_anon_super,
};

static int kzerod(void *unused)
{
	gfp_t gfp_mask = (GFP_HIGHUSER_MOVABLE & ~__GFP_DIRECT_RECLAIM) |
			 __GFP_ZERO | __GFP_NOWARN | __GFP_CMA;

	set_freezable();

	for (;;) {
		wait_event_freezable(kzerod_wait, READ_ONCE(kzerod_wakeup));

		spin_lock(&prezeroed_lock);
		WRITE_ONCE(kzerod_wakeup, false);
		spin_unlock(&prezeroed_lock);

		while (READ_ONCE(kzerod_enabled) && !READ_ONCE(am_app_launch) &&
		       kzerod_get_zeroed_size() < KZEROD_WMARK_HIGH) {
			struct page *page;
			bool added;

			page = alloc_pages(gfp_mask, 0);
			if (!page)
				break;

			lock_page(page);
			added = kzerod_add_page(page);
			unlock_page(page);
			if (!added) {
				__free_page(page);
				break;
			}

			try_to_freeze();
			cond_resched();
		}
	}

	return 0;
}

static int __init kzerod_init(void)
{
	struct sched_param param = { .sched_priority = 0 };
	struct task_struct *task;
	struct vfsmount *mnt;
	int ret;

	mnt = kern_mount(&kzerod_fs);
	if (IS_ERR(mnt))
		return PTR_ERR(mnt);

	kzerod_inode = alloc_anon_inode(mnt->mnt_sb);
	if (IS_ERR(kzerod_inode)) {
		ret = PTR_ERR(kzerod_inode);
		goto unmount;
	}
	kzerod_inode->i_mapping->a_ops = &kzerod_aops;

	task = kthread_run(kzerod, NULL, "kzerod");
	if (IS_ERR(task)) {
		ret = PTR_ERR(task);
		iput(kzerod_inode);
		goto unmount;
	}
	sched_setscheduler(task, SCHED_IDLE, &param);

	spin_lock(&prezeroed_lock);
	kzerod_ready = true;
	try_wake_up_kzerod();
	spin_unlock(&prezeroed_lock);

	return 0;

unmount:
	kzerod_inode = NULL;
	kern_unmount(mnt);
	return ret;
}
module_init(kzerod_init);

static int kzerod_enabled_param_set(const char *val, const struct kernel_param *kp)
{
	bool enabled, drain;
	int ret;

	ret = kstrtobool(val, &enabled);
	if (ret)
		return ret;

	spin_lock(&prezeroed_lock);
	drain = kzerod_ready && kzerod_enabled && !enabled;
	WRITE_ONCE(kzerod_enabled, enabled);
	try_wake_up_kzerod();
	spin_unlock(&prezeroed_lock);

	if (drain)
		drain_zeroed_pages();

	return 0;
}

static const struct kernel_param_ops kzerod_enabled_param_ops = {
	.set = kzerod_enabled_param_set,
	.get = param_get_bool,
};
module_param_cb(enabled, &kzerod_enabled_param_ops, &kzerod_enabled, 0644);

static ssize_t am_app_launch_show(struct kobject *kobj, struct kobj_attribute *attr,
				  char *buf)
{
	return sysfs_emit(buf, "%d\n", READ_ONCE(am_app_launch));
}

static ssize_t am_app_launch_store(struct kobject *kobj, struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	int mode;

	if (kstrtoint(buf, 10, &mode) || (mode != 0 && mode != 1))
		return -EINVAL;

	spin_lock(&prezeroed_lock);
	WRITE_ONCE(am_app_launch, mode);
	try_wake_up_kzerod();
	spin_unlock(&prezeroed_lock);

	return count;
}

struct kobj_attribute am_app_launch_attr = __ATTR_RW(am_app_launch);
