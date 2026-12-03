// SPDX-License-Identifier: GPL-2.0
/*
 * /dev/ion compatibility shim backed by Samsung DMA-BUF heaps.
 */

#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/err.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/ion_exynos.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <uapi/linux/ion.h>

#define ION_COMPAT_ABI_VERSION	2
#define ION_HEAP_TYPE_RBIN	(ION_HEAP_TYPE_MAX - 1)

struct ion_handle_data {
	int handle;
};

#define ION_IOC_FREE		_IOWR(ION_IOC_MAGIC, 1, struct ion_handle_data)

struct ion_compat_heap_desc {
	u32 heap_id;
	u32 type;
	const char *ion_name;
	const char *dma_heap_cached;
	const char *dma_heap_uncached;
	const char *dma_heap_fallback;
};

static const struct ion_compat_heap_desc ion_compat_heaps[] = {
	{
		.heap_id = 0,
		.type = ION_HEAP_TYPE_SYSTEM,
		.ion_name = "ion_system_heap",
		.dma_heap_cached = "system",
		.dma_heap_uncached = "system-uncached",
	},
	{
		.heap_id = 1,
		.type = ION_HEAP_TYPE_DMA,
		.ion_name = "crypto_heap",
		.dma_heap_cached = "crypto",
		.dma_heap_uncached = "crypto-uncached",
	},
	{
		.heap_id = 2,
		.type = ION_HEAP_TYPE_DMA,
		.ion_name = "vstream_heap",
		.dma_heap_cached = "system-secure-vstream-secure",
	},
	{
		.heap_id = 3,
		.type = ION_EXYNOS_HEAP_TYPE_CARVEOUT,
		.ion_name = "vframe_heap",
		.dma_heap_cached = "vframe-secure",
		.dma_heap_fallback = "system-secure-vframe-secure",
	},
	{
		.heap_id = 4,
		.type = ION_EXYNOS_HEAP_TYPE_CARVEOUT,
		.ion_name = "vscaler_heap",
		.dma_heap_cached = "vscaler-secure",
	},
	{
		.heap_id = 5,
		.type = ION_EXYNOS_HEAP_TYPE_CARVEOUT,
		.ion_name = "gpu_buffer",
		.dma_heap_cached = "system-secure-gpu_buffer-secure",
	},
	{
		.heap_id = 6,
		.type = ION_HEAP_TYPE_DMA,
		.ion_name = "tui_heap",
		.dma_heap_cached = "tui-secure",
	},
	{
		.heap_id = 7,
		.type = ION_EXYNOS_HEAP_TYPE_CARVEOUT,
		.ion_name = "secure_camera_heap",
		.dma_heap_cached = "secure_camera-secure",
	},
	{
		.heap_id = 8,
		.type = ION_HEAP_TYPE_RBIN,
		.ion_name = "camera_heap",
		.dma_heap_cached = "camera",
		.dma_heap_uncached = "camera-uncached",
	},
};

static struct dma_heap *ion_compat_find_heap(const struct ion_compat_heap_desc *desc,
					     u32 flags)
{
	struct dma_heap *heap;

	if (!(flags & ION_FLAG_CACHED) && desc->dma_heap_uncached) {
		heap = dma_heap_find(desc->dma_heap_uncached);
		if (heap)
			return heap;
	}

	if (desc->dma_heap_cached) {
		heap = dma_heap_find(desc->dma_heap_cached);
		if (heap)
			return heap;
	}

	if (desc->dma_heap_fallback)
		return dma_heap_find(desc->dma_heap_fallback);

	return NULL;
}

static int ion_compat_alloc(struct ion_allocation_data __user *arg)
{
	struct ion_allocation_data data;
	struct dma_buf *dmabuf = ERR_PTR(-ENODEV);
	size_t len;
	int fd, i;

	if (copy_from_user(&data, arg, sizeof(data)))
		return -EFAULT;

	if (!data.len || !data.heap_id_mask)
		return -EINVAL;

	len = PAGE_ALIGN(data.len);
	if (!len)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(ion_compat_heaps); i++) {
		const struct ion_compat_heap_desc *desc = &ion_compat_heaps[i];
		struct dma_heap *heap;

		if (!(data.heap_id_mask & BIT(desc->heap_id)))
			continue;

		heap = ion_compat_find_heap(desc, data.flags);
		if (!heap)
			continue;

		dmabuf = dma_heap_buffer_alloc(heap, len, O_RDWR | O_CLOEXEC, 0);
		dma_heap_put(heap);
		if (!IS_ERR(dmabuf))
			break;
	}

	if (IS_ERR(dmabuf))
		return PTR_ERR(dmabuf);

	fd = get_unused_fd_flags(O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		dma_buf_put(dmabuf);
		return fd;
	}

	data.fd = fd;
	if (copy_to_user(arg, &data, sizeof(data))) {
		put_unused_fd(fd);
		dma_buf_put(dmabuf);
		return -EFAULT;
	}

	fd_install(fd, dmabuf->file);
	return 0;
}

static int ion_compat_heap_query(struct ion_heap_query __user *arg)
{
	struct ion_heap_query query;
	struct ion_heap_data __user *user_heaps;
	struct ion_heap_data *kheaps = NULL;
	u32 avail = 0, copy_cnt = 0;
	int i, ret = 0;

	if (copy_from_user(&query, arg, sizeof(query)))
		return -EFAULT;

	if (query.reserved0 || query.reserved1 || query.reserved2)
		return -EINVAL;

	user_heaps = u64_to_user_ptr(query.heaps);
	if (user_heaps) {
		if (!query.cnt)
			return -EINVAL;
		copy_cnt = min_t(u32, query.cnt, ARRAY_SIZE(ion_compat_heaps));
		kheaps = kcalloc(copy_cnt, sizeof(*kheaps), GFP_KERNEL);
		if (!kheaps)
			return -ENOMEM;
	}

	for (i = 0; i < ARRAY_SIZE(ion_compat_heaps); i++) {
		const struct ion_compat_heap_desc *desc = &ion_compat_heaps[i];
		struct dma_heap *heap = ion_compat_find_heap(desc, ION_FLAG_CACHED);

		if (!heap)
			continue;
		dma_heap_put(heap);

		if (kheaps && avail < copy_cnt) {
			strscpy(kheaps[avail].name, desc->ion_name,
				sizeof(kheaps[avail].name));
			kheaps[avail].type = desc->type;
			kheaps[avail].heap_id = desc->heap_id;
		}
		avail++;
	}

	if (kheaps) {
		u32 to_copy = min(avail, copy_cnt);

		if (to_copy && copy_to_user(user_heaps, kheaps,
					    to_copy * sizeof(*kheaps))) {
			ret = -EFAULT;
			goto out;
		}
		query.cnt = to_copy;
	} else {
		query.cnt = avail;
	}

	if (copy_to_user(arg, &query, sizeof(query)))
		ret = -EFAULT;

out:
	kfree(kheaps);
	return ret;
}

static long ion_compat_ioctl(struct file *filp, unsigned int cmd,
			     unsigned long arg)
{
	switch (cmd) {
	case ION_IOC_ALLOC:
		return ion_compat_alloc((struct ion_allocation_data __user *)arg);
	case ION_IOC_HEAP_QUERY:
		return ion_compat_heap_query((struct ion_heap_query __user *)arg);
	case ION_IOC_ABI_VERSION:
		return put_user(ION_COMPAT_ABI_VERSION, (u32 __user *)arg);
	case ION_IOC_FREE:
		return -ENOTTY;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations ion_compat_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = ion_compat_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = compat_ptr_ioctl,
#endif
};

static struct miscdevice ion_compat_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ion",
	.fops = &ion_compat_fops,
	.mode = 0666,
};

static int __init ion_compat_init(void)
{
	int ret = misc_register(&ion_compat_dev);

	if (ret)
		pr_err("ion_compat: failed to register /dev/ion: %d\n", ret);
	else
		pr_info("ion_compat: registered /dev/ion over DMA-BUF heaps\n");
	return ret;
}
late_initcall(ion_compat_init);

static void __exit ion_compat_exit(void)
{
	misc_deregister(&ion_compat_dev);
}
module_exit(ion_compat_exit);

MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Android /dev/ion compatibility layer over Samsung DMA-BUF heaps");
