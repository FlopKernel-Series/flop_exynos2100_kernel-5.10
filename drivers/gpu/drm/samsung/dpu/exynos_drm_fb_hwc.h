/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _EXYNOS_DRM_FB_HWC_H_
#define _EXYNOS_DRM_FB_HWC_H_

struct drm_crtc;
struct drm_device;
struct fb_info;
struct file;

#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DPU30_FBDEV)
int exynos_drm_fb_hwc_init(struct drm_device *drm_dev, struct fb_info *fb0);
void exynos_drm_fb_hwc_fini(struct drm_device *drm_dev);
int exynos_drm_fb_hwc_ioctl(struct fb_info *info, unsigned int cmd,
			    unsigned long arg);
int exynos_drm_fb_hwc_compat_ioctl(struct fb_info *info, unsigned int cmd,
				   unsigned long arg);
int exynos_drm_fb_hwc_release(struct fb_info *info, int user);
int exynos_drm_fb_hwc_blank(int blank, struct fb_info *info);
void exynos_drm_fb_hwc_vsync_notify(struct drm_device *drm_dev,
				    struct drm_crtc *crtc);
#else
static inline int exynos_drm_fb_hwc_init(struct drm_device *drm_dev,
					 struct fb_info *fb0)
{
	return 0;
}

static inline void exynos_drm_fb_hwc_fini(struct drm_device *drm_dev)
{
}

static inline int exynos_drm_fb_hwc_ioctl(struct fb_info *info,
					  unsigned int cmd, unsigned long arg)
{
	return -ENOTTY;
}

static inline int exynos_drm_fb_hwc_compat_ioctl(struct fb_info *info,
						 unsigned int cmd,
						 unsigned long arg)
{
	return -ENOTTY;
}

static inline int exynos_drm_fb_hwc_release(struct fb_info *info, int user)
{
	return 0;
}

static inline int exynos_drm_fb_hwc_blank(int blank, struct fb_info *info)
{
	return -ENOTTY;
}

static inline void exynos_drm_fb_hwc_vsync_notify(struct drm_device *drm_dev,
						  struct drm_crtc *crtc)
{
}
#endif

#endif /* _EXYNOS_DRM_FB_HWC_H_ */
