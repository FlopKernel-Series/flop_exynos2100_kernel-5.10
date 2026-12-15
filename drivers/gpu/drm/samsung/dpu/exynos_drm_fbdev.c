// SPDX-License-Identifier: GPL-2.0-only
/* exynos_drm_fbdev.c
 *
 * Copyright (c) 2011 Samsung Electronics Co., Ltd.
 * Authors:
 *	Inki Dae <inki.dae@samsung.com>
 *	Joonyoung Shim <jy0922.shim@samsung.com>
 *	Seung-Woo Kim <sw0312.kim@samsung.com>
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 */

#include <drm/drm_crtc.h>
#include <drm/drm_fb_helper.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_file.h>
#include <drm/drm_fourcc.h>

#include <linux/console.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/floppykernel.h>

#include <exynos_drm_drv.h>
#include <exynos_drm_fb.h>
#include <exynos_drm_fbdev.h>
#include <exynos_drm_fb_hwc.h>
#include <exynos_drm_gem.h>

#define PREFERRED_BPP		32

#define to_exynos_fbdev(x)	container_of(x, struct exynos_drm_fbdev,\
				drm_fb_helper)

struct exynos_drm_fbdev {
	struct drm_fb_helper	drm_fb_helper;
	struct exynos_drm_gem	*exynos_gem;
	void			*kvaddr;
};

static int exynos_drm_fb_mmap(struct fb_info *info,
			struct vm_area_struct *vma)
{
	struct drm_fb_helper *helper = info->par;
	struct exynos_drm_fbdev *exynos_fbd = to_exynos_fbdev(helper);
	struct exynos_drm_gem *exynos_gem = exynos_fbd->exynos_gem;
	unsigned long vm_size = vma->vm_end - vma->vm_start;

	if (!exynos_gem || vm_size > exynos_gem->base.size)
		return -EINVAL;

	return exynos_drm_gem_mmap_object(exynos_gem, vma);
}

static int exynos_drm_fb_blank(int blank, struct fb_info *info)
{
	if (IS_ENABLED(CONFIG_DRM_SAMSUNG_DPU30_FBDEV))
		return exynos_drm_fb_hwc_blank(blank, info);
	return drm_fb_helper_blank(blank, info);
}

static int exynos_drm_fb_set_par(struct fb_info *info)
{
	if (IS_ENABLED(CONFIG_DRM_SAMSUNG_DPU30_FBDEV))
		return 0;
	return drm_fb_helper_set_par(info);
}

static struct fb_ops exynos_drm_fb_ops = {
	.owner		= THIS_MODULE,
	DRM_FB_HELPER_DEFAULT_OPS,
	.fb_set_par	= exynos_drm_fb_set_par,
	.fb_blank	= exynos_drm_fb_blank,
	.fb_mmap        = exynos_drm_fb_mmap,
	.fb_ioctl	= exynos_drm_fb_hwc_ioctl,
	.fb_compat_ioctl = exynos_drm_fb_hwc_compat_ioctl,
	.fb_release	= exynos_drm_fb_hwc_release,
	.fb_fillrect	= drm_fb_helper_cfb_fillrect,
	.fb_copyarea	= drm_fb_helper_cfb_copyarea,
	.fb_imageblit	= drm_fb_helper_cfb_imageblit,
};

static int exynos_drm_fbdev_update(struct drm_fb_helper *helper,
				   struct drm_fb_helper_surface_size *sizes,
				   struct exynos_drm_gem *exynos_gem)
{
	struct exynos_drm_fbdev *exynos_fbd = to_exynos_fbdev(helper);
	struct dma_buf *dmabuf;
	struct fb_info *fbi;
	struct drm_framebuffer *fb = helper->fb;
	unsigned int size = exynos_gem->base.size;
	unsigned long offset;

	fbi = drm_fb_helper_alloc_fbi(helper);
	if (IS_ERR(fbi)) {
		DRM_ERROR("failed to allocate fb info.\n");
		return PTR_ERR(fbi);
	}

	fbi->par = helper;
	fbi->flags = FBINFO_FLAG_DEFAULT;
	fbi->fbops = &exynos_drm_fb_ops;

	drm_fb_helper_fill_info(fbi, helper, sizes);
	strscpy(fbi->fix.id, "s3cfb", sizeof(fbi->fix.id));
	if (IS_ENABLED(CONFIG_DRM_SAMSUNG_DPU30_FBDEV)) {
		fbi->var.reserved[0] = fbi->var.xres;
		fbi->var.reserved[1] = fbi->var.yres;
	}

	if (!exynos_gem->base.import_attach) {
		DRM_ERROR("missing import attach on fbdev gem.\n");
		return -EINVAL;
	}
	dmabuf = exynos_gem->base.import_attach->dmabuf;
	exynos_fbd->kvaddr = dma_buf_vmap(dmabuf);
	if (!exynos_fbd->kvaddr) {
		DRM_ERROR("failed to map pages to kernel space.\n");
		return -EIO;
	}

	offset = fbi->var.xoffset * fb->format->cpp[0];
	offset += fbi->var.yoffset * fb->pitches[0];

	fbi->screen_base = exynos_fbd->kvaddr + offset;
	fbi->screen_size = size;
	fbi->fix.smem_len = size;

	return 0;
}

static struct exynos_drm_gem *exynos_drm_fbdev_alloc_gem(struct drm_device *dev,
							 size_t size)
{
	struct dma_heap *heap;
	struct dma_buf *dmabuf;
	struct drm_gem_object *obj;

	heap = dma_heap_find("system-uncached");
	if (!heap)
		heap = dma_heap_find("system");
	if (!heap)
		return ERR_PTR(-ENODEV);

	dmabuf = dma_heap_buffer_alloc(heap, PAGE_ALIGN(size), 0, 0);
	dma_heap_put(heap);
	if (IS_ERR(dmabuf))
		return ERR_CAST(dmabuf);

	obj = exynos_drm_gem_prime_import(dev, dmabuf);
	dma_buf_put(dmabuf);
	if (IS_ERR(obj))
		return ERR_CAST(obj);

	return to_exynos_gem(obj);
}

static int exynos_drm_fbdev_create(struct drm_fb_helper *helper,
				    struct drm_fb_helper_surface_size *sizes)
{
	struct exynos_drm_fbdev *exynos_fbdev = to_exynos_fbdev(helper);
	struct exynos_drm_gem *exynos_gem;
	struct drm_device *dev = helper->dev;
	struct drm_mode_fb_cmd2 mode_cmd = { 0 };
	struct drm_gem_object *obj;
	unsigned long size;
	int ret;

	DRM_DEBUG_KMS("surface width(%d), height(%d) and bpp(%d)\n",
			sizes->surface_width, sizes->surface_height,
			sizes->surface_bpp);

	mode_cmd.width = sizes->surface_width;
	mode_cmd.height = sizes->surface_height * 2;
	mode_cmd.pitches[0] = sizes->surface_width * (sizes->surface_bpp >> 3);
	if (IS_ENABLED(CONFIG_DRM_SAMSUNG_DPU30_FBDEV) &&
	    sizes->surface_bpp == 32)
		mode_cmd.pixel_format = DRM_FORMAT_XBGR8888;
	else
		mode_cmd.pixel_format = drm_mode_legacy_fb_format(sizes->surface_bpp,
								  sizes->surface_depth);

	size = mode_cmd.pitches[0] * mode_cmd.height;

	exynos_gem = exynos_drm_fbdev_alloc_gem(dev, size);
	if (IS_ERR(exynos_gem))
		return PTR_ERR(exynos_gem);

	obj = &exynos_gem->base;
	drm_gem_object_get(obj);
	exynos_fbdev->exynos_gem = exynos_gem;

	helper->fb = exynos_drm_framebuffer_init(dev, &mode_cmd, &obj, 1);
	if (IS_ERR(helper->fb)) {
		DRM_ERROR("failed to create drm framebuffer.\n");
		ret = PTR_ERR(helper->fb);
		helper->fb = NULL;
		goto err_put_gems;
	}

	ret = exynos_drm_fbdev_update(helper, sizes, exynos_gem);
	if (ret < 0)
		goto err_destroy_framebuffer;

	return ret;

err_destroy_framebuffer:
	drm_framebuffer_remove(helper->fb);
	helper->fb = NULL;
	drm_gem_object_put(&exynos_gem->base);
	return ret;

err_put_gems:
	drm_gem_object_put(&exynos_gem->base);
	drm_gem_object_put(&exynos_gem->base);
	return ret;
}

static const struct drm_fb_helper_funcs exynos_drm_fb_helper_funcs = {
	.fb_probe =	exynos_drm_fbdev_create,
};

int exynos_drm_fbdev_init(struct drm_device *dev)
{
	struct exynos_drm_fbdev *fbdev;
	struct exynos_drm_private *private = dev->dev_private;
	struct drm_fb_helper *helper;
	int ret;

	if (!dev->mode_config.num_crtc || !dev->mode_config.num_connector)
		return 0;

	fbdev = kzalloc(sizeof(*fbdev), GFP_KERNEL);
	if (!fbdev)
		return -ENOMEM;

	private->fb_helper = helper = &fbdev->drm_fb_helper;

	drm_fb_helper_prepare(dev, helper, &exynos_drm_fb_helper_funcs);

	ret = drm_fb_helper_init(dev, helper);
	if (ret < 0) {
		DRM_ERROR("failed to initialize drm fb helper.\n");
		goto err_init;
	}

	ret = drm_fb_helper_initial_config(helper, PREFERRED_BPP);
	if (ret < 0) {
		DRM_ERROR("failed to set up hw configuration.\n");
		goto err_setup;
	}

	ret = exynos_drm_fb_hwc_init(dev, helper->fbdev);
	if (is_aosp_nodrm_enabled()) {
		if (helper->deferred_setup ||
		    (!ret && helper->fbdev && helper->fbdev->node == 0)) {
			/* Hotplug uevents require the DRM device to stay registered. */
			dev->primary->kdev->devt = 0;
		} else {
			drm_warn(dev, "aosp_nodrm: primary fbdev HWC unavailable\n");
		}
	}

	return 0;

err_setup:
	drm_fb_helper_fini(helper);

err_init:
	private->fb_helper = NULL;
	kfree(fbdev);

	return ret;
}

static void exynos_drm_fbdev_destroy(struct drm_device *dev,
				      struct drm_fb_helper *fb_helper)
{
	struct exynos_drm_fbdev *exynos_fbd = to_exynos_fbdev(fb_helper);
	struct exynos_drm_gem *exynos_gem = exynos_fbd->exynos_gem;
	struct drm_framebuffer *fb;

	exynos_drm_fb_hwc_fini(dev);

	if (exynos_fbd->kvaddr && exynos_gem && exynos_gem->base.import_attach)
		dma_buf_vunmap(exynos_gem->base.import_attach->dmabuf,
			       exynos_fbd->kvaddr);

	if (fb_helper->fb && fb_helper->fb->funcs) {
		fb = fb_helper->fb;
		if (fb)
			drm_framebuffer_remove(fb);
	}

	if (exynos_gem)
		drm_gem_object_put(&exynos_gem->base);

	drm_fb_helper_unregister_fbi(fb_helper);

	drm_fb_helper_fini(fb_helper);
}

void exynos_drm_fbdev_fini(struct drm_device *dev)
{
	struct exynos_drm_private *private = dev->dev_private;
	struct exynos_drm_fbdev *fbdev;

	if (!private || !private->fb_helper)
		return;

	fbdev = to_exynos_fbdev(private->fb_helper);

	exynos_drm_fbdev_destroy(dev, private->fb_helper);
	kfree(fbdev);
	private->fb_helper = NULL;
}

void exynos_drm_fbdev_restore_mode(struct drm_device *dev)
{
	struct exynos_drm_private *private = dev->dev_private;

	if (IS_ENABLED(CONFIG_DRM_SAMSUNG_DPU30_FBDEV))
		return;

	if (!private || !private->fb_helper)
		return;

	drm_fb_helper_restore_fbdev_mode_unlocked(private->fb_helper);
}

void exynos_drm_output_poll_changed(struct drm_device *dev)
{
	struct exynos_drm_private *private = dev->dev_private;
	struct drm_fb_helper *fb_helper = private->fb_helper;

	if (IS_ENABLED(CONFIG_DRM_SAMSUNG_DPU30_FBDEV) &&
	    fb_helper && fb_helper->fbdev)
		return;

	drm_fb_helper_hotplug_event(fb_helper);
	if (fb_helper && fb_helper->fbdev)
		exynos_drm_fb_hwc_init(dev, fb_helper->fbdev);
}

void exynos_drm_fbdev_suspend(struct drm_device *dev)
{
	struct exynos_drm_private *private = dev->dev_private;

	console_lock();
	drm_fb_helper_set_suspend(private->fb_helper, 1);
	console_unlock();
}

void exynos_drm_fbdev_resume(struct drm_device *dev)
{
	struct exynos_drm_private *private = dev->dev_private;

	console_lock();
	drm_fb_helper_set_suspend(private->fb_helper, 0);
	console_unlock();
}
