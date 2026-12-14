// SPDX-License-Identifier: GPL-2.0-only
#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/dma-buf.h>
#include <linux/dma-fence.h>
#include <linux/fb.h>
#include <linux/file.h>
#include <linux/kernel.h>
#include <linux/kthread.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/sec_detect.h>
#include <linux/slab.h>
#include <linux/sync_file.h>
#include <linux/uaccess.h>
#include <linux/videodev2_exynos_media.h>
#include <uapi/linux/sched/types.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_atomic_uapi.h>
#include <drm/drm_blend.h>
#include <drm/drm_crtc.h>
#include <drm/drm_edid.h>
#include <drm/drm_fb_helper.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_modes.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_plane.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_vblank.h>
#include <drm/drm_writeback.h>

#include <exynos_drm_connector.h>
#include <exynos_drm_crtc.h>
#include <exynos_drm_decon.h>
#include <exynos_drm_dpp.h>
#include <exynos_drm_dqe.h>
#include <exynos_drm_drv.h>
#include <exynos_drm_dsim.h>
#include <exynos_drm_fb.h>
#include <exynos_drm_format.h>
#include <exynos_drm_gem.h>
#include <exynos_drm_modifier.h>
#include <exynos_drm_partial.h>
#include <exynos_drm_plane.h>
#include <exynos_drm_writeback.h>
#include "panel/panel-samsung-drv.h"

#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DP)
#include <exynos_drm_dp.h>
#endif

#include "exynos_drm_dpu30_uapi.h"
#include "exynos_drm_fb_hwc.h"

#define HWC_FENCE_WAIT_TIMEOUT_MS	3000
#define HWC_MAX_PENDING_COMMITS		4
#define HWC_MASK_WAIT_TIMEOUT_MS		100

struct exynos_fb_hwc_dev;

struct exynos_fb_hwc_ctx {
	struct drm_device *drm_dev;
	struct exynos_fb_hwc_dev *devs[MAX_DECON_CNT];
};

struct exynos_fb_hwc_dev {
	struct exynos_fb_hwc_ctx *ctx;
	struct decon_device *decon;
	struct fb_info *fbi;
	bool own_fbi;
	struct mutex lock;
	struct mutex submit_lock;

	wait_queue_head_t vsync_wait;
	struct task_struct *vsync_thread;
	ktime_t vsync_timestamp;
	u64 vsync_frame_interval_ns;
	bool vsync_requested;
	bool vsync_vblank_held;
	bool sysfs_on_decon;
	bool sysfs_on_drm;

	u32 pwr_mode;
	u32 color_mode;
	u32 render_intent;
	u32 cursor_x;
	u32 cursor_y;
	bool cursor_pos_set;
	bool presented_once;
	bool fp_mask;
	bool has_pending_mode;
	bool pending_prefer_phs;
	u32 pending_req_w;
	u32 pending_req_h;
	u32 pending_req_fps;
	u32 vsync_config_id;
	ktime_t vsync_applied_time;
	struct drm_display_mode saved_normal_mode;
	bool has_saved_normal_mode;

	struct kthread_worker *commit_worker;
	atomic_t pending_commits;
};

struct dpu30_fmt_desc {
	u32 drm_fmt;
	u8 num_planes;
	u8 num_buffers;
	u8 bpp;
	u8 is_10bpc;
	u8 sbwc_blk;
	u8 sbwc_lossy;
	u8 sbwc_ratio;
	bool is_nv12n;
	bool is_p010_packed;
};

static const u32 dpu30_default_fmts[DPU30_DEFAULT_FMT_CNT] = {
	DPU30_FMT_ARGB_8888,
	DPU30_FMT_ABGR_8888,
	DPU30_FMT_RGBA_8888,
	DPU30_FMT_BGRA_8888,
	DPU30_FMT_XRGB_8888,
	DPU30_FMT_XBGR_8888,
	DPU30_FMT_RGBX_8888,
	DPU30_FMT_BGRX_8888,
};

/*
 * dpu30 format names follow Android byte order (opposite to DRM 32-bit
 * word-order), matching the shared CAL IDMA_IMG_FORMAT_* register values.
 */
static const struct dpu30_fmt_desc dpu30_fmt_map[DPU30_FMT_MAX] = {
	[DPU30_FMT_ARGB_8888] = { DRM_FORMAT_BGRA8888, 1, 1, 32 },
	[DPU30_FMT_ABGR_8888] = { DRM_FORMAT_RGBA8888, 1, 1, 32 },
	[DPU30_FMT_RGBA_8888] = { DRM_FORMAT_ABGR8888, 1, 1, 32 },
	[DPU30_FMT_BGRA_8888] = { DRM_FORMAT_ARGB8888, 1, 1, 32 },
	[DPU30_FMT_XRGB_8888] = { DRM_FORMAT_BGRX8888, 1, 1, 32 },
	[DPU30_FMT_XBGR_8888] = { DRM_FORMAT_RGBX8888, 1, 1, 32 },
	[DPU30_FMT_RGBX_8888] = { DRM_FORMAT_XBGR8888, 1, 1, 32 },
	[DPU30_FMT_BGRX_8888] = { DRM_FORMAT_XRGB8888, 1, 1, 32 },
	[DPU30_FMT_RGB_565] = { DRM_FORMAT_RGB565, 1, 1, 16 },
	[DPU30_FMT_BGR_565] = { DRM_FORMAT_BGR565, 1, 1, 16 },
	[DPU30_FMT_ARGB_2101010] = { DRM_FORMAT_ARGB2101010, 1, 1, 32, 1 },
	[DPU30_FMT_ABGR_2101010] = { DRM_FORMAT_ABGR2101010, 1, 1, 32, 1 },
	[DPU30_FMT_RGBA_1010102] = { DRM_FORMAT_RGBA1010102, 1, 1, 32, 1 },
	[DPU30_FMT_BGRA_1010102] = { DRM_FORMAT_BGRA1010102, 1, 1, 32, 1 },
	[DPU30_FMT_NV12] = { DRM_FORMAT_NV12, 2, 1, 8 },
	[DPU30_FMT_NV21] = { DRM_FORMAT_NV21, 2, 1, 8 },
	[DPU30_FMT_NV12M] = { DRM_FORMAT_NV12, 2, 2, 8 },
	[DPU30_FMT_NV21M] = { DRM_FORMAT_NV21, 2, 2, 8 },
	[DPU30_FMT_NV12N] = { DRM_FORMAT_NV12, 2, 1, 8, 0, 0, 0, 0, true },
	[DPU30_FMT_NV12M_P010] = { DRM_FORMAT_P010, 2, 2, 16, 1 },
	[DPU30_FMT_NV21M_P010] = { DRM_FORMAT_P010, 2, 2, 16, 1 },
	[DPU30_FMT_NV12_P010] = { DRM_FORMAT_P010, 2, 1, 16, 1, 0, 0, 0, false, true },
	[DPU30_FMT_NV12M_SBWC_8B] = {
		DRM_FORMAT_NV12, 2, 2, 8, 0,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x4, SBWC_FORMAT_MOD_LOSSLESS
	},
	[DPU30_FMT_NV12M_SBWC_10B] = {
		DRM_FORMAT_P010, 2, 2, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x5, SBWC_FORMAT_MOD_LOSSLESS
	},
	[DPU30_FMT_NV21M_SBWC_8B] = {
		DRM_FORMAT_NV21, 2, 2, 8, 0,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x4, SBWC_FORMAT_MOD_LOSSLESS
	},
	[DPU30_FMT_NV21M_SBWC_10B] = {
		DRM_FORMAT_P010, 2, 2, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x5, SBWC_FORMAT_MOD_LOSSLESS
	},
	[DPU30_FMT_NV12N_SBWC_8B] = {
		DRM_FORMAT_NV12, 2, 1, 8, 0,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x4, SBWC_FORMAT_MOD_LOSSLESS
	},
	[DPU30_FMT_NV12N_SBWC_10B] = {
		DRM_FORMAT_P010, 2, 1, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x5, SBWC_FORMAT_MOD_LOSSLESS
	},
	[DPU30_FMT_NV12M_SBWC_8B_L50] = {
		DRM_FORMAT_NV12, 2, 2, 8, 0,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x2, SBWC_FORMAT_MOD_LOSSY, 50
	},
	[DPU30_FMT_NV12M_SBWC_8B_L75] = {
		DRM_FORMAT_NV12, 2, 2, 8, 0,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x3, SBWC_FORMAT_MOD_LOSSY, 75
	},
	[DPU30_FMT_NV12N_SBWC_8B_L50] = {
		DRM_FORMAT_NV12, 2, 1, 8, 0,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x2, SBWC_FORMAT_MOD_LOSSY, 50
	},
	[DPU30_FMT_NV12N_SBWC_8B_L75] = {
		DRM_FORMAT_NV12, 2, 1, 8, 0,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x3, SBWC_FORMAT_MOD_LOSSY, 75
	},
	[DPU30_FMT_NV12M_SBWC_10B_L40] = {
		DRM_FORMAT_P010, 2, 2, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x2, SBWC_FORMAT_MOD_LOSSY, 40
	},
	[DPU30_FMT_NV12M_SBWC_10B_L60] = {
		DRM_FORMAT_P010, 2, 2, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x3, SBWC_FORMAT_MOD_LOSSY, 60
	},
	[DPU30_FMT_NV12M_SBWC_10B_L80] = {
		DRM_FORMAT_P010, 2, 2, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x4, SBWC_FORMAT_MOD_LOSSY, 80
	},
	[DPU30_FMT_NV12N_SBWC_10B_L40] = {
		DRM_FORMAT_P010, 2, 1, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x2, SBWC_FORMAT_MOD_LOSSY, 40
	},
	[DPU30_FMT_NV12N_SBWC_10B_L60] = {
		DRM_FORMAT_P010, 2, 1, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x3, SBWC_FORMAT_MOD_LOSSY, 60
	},
	[DPU30_FMT_NV12N_SBWC_10B_L80] = {
		DRM_FORMAT_P010, 2, 1, 16, 1,
		SBWC_FORMAT_MOD_BLK_BYTENUM_32x4, SBWC_FORMAT_MOD_LOSSY, 80
	},
};

static const u32 dpu30_rot_map[] = {
	[DPU30_ROT_NORMAL] = DRM_MODE_ROTATE_0,
	[DPU30_ROT_XFLIP] = DRM_MODE_ROTATE_0 | DRM_MODE_REFLECT_X,
	[DPU30_ROT_YFLIP] = DRM_MODE_ROTATE_0 | DRM_MODE_REFLECT_Y,
	[DPU30_ROT_180] = DRM_MODE_ROTATE_180,
	[DPU30_ROT_90] = DRM_MODE_ROTATE_90,
	[DPU30_ROT_90_XFLIP] = DRM_MODE_ROTATE_90 | DRM_MODE_REFLECT_X,
	[DPU30_ROT_90_YFLIP] = DRM_MODE_ROTATE_90 | DRM_MODE_REFLECT_Y,
	[DPU30_ROT_270] = DRM_MODE_ROTATE_270,
};

static const u16 dpu30_blend_map[DPU30_BLENDING_MAX] = {
	[DPU30_BLENDING_NONE] = DRM_MODE_BLEND_PIXEL_NONE,
	[DPU30_BLENDING_PREMULT] = DRM_MODE_BLEND_PREMULTI,
	[DPU30_BLENDING_COVERAGE] = DRM_MODE_BLEND_COVERAGE,
};

struct hwc_simple_fence {
	struct dma_fence base;
	spinlock_t lock;
};

static const char *hwc_fence_get_driver_name(struct dma_fence *fence)
{
	return "exynos_dpu30_hwc";
}

static const char *hwc_fence_get_timeline_name(struct dma_fence *fence)
{
	return "decon_retire";
}

static void hwc_fence_release(struct dma_fence *fence)
{
	kfree(container_of(fence, struct hwc_simple_fence, base));
}

static const struct dma_fence_ops hwc_fence_ops = {
	.get_driver_name = hwc_fence_get_driver_name,
	.get_timeline_name = hwc_fence_get_timeline_name,
	.release = hwc_fence_release,
};

static struct dma_fence *hwc_create_fence(u64 context, u64 seqno, bool signaled)
{
	struct hwc_simple_fence *f = kzalloc(sizeof(*f), GFP_KERNEL);

	if (!f)
		return NULL;

	spin_lock_init(&f->lock);
	dma_fence_init(&f->base, &hwc_fence_ops, &f->lock, context, seqno);
	if (signaled)
		dma_fence_signal(&f->base);

	return &f->base;
}

static DEFINE_MUTEX(hwc_global_lock);
static struct exynos_fb_hwc_ctx *hwc_global_ctx;

static struct exynos_fb_hwc_dev *hwc_find_dev(struct fb_info *info)
{
	int i;

	if (!hwc_global_ctx)
		return NULL;

	for (i = 0; i < MAX_DECON_CNT; i++) {
		struct exynos_fb_hwc_dev *hdev = hwc_global_ctx->devs[i];

		if (hdev && hdev->fbi == info)
			return hdev;
	}

	return NULL;
}

static struct exynos_fb_hwc_dev *hwc_find_dev_by_kobj(struct kobject *kobj)
{
	struct device *dev = kobj_to_dev(kobj);
	int i;

	if (!hwc_global_ctx)
		return NULL;

	for (i = 0; i < MAX_DECON_CNT; i++) {
		struct exynos_fb_hwc_dev *hdev = hwc_global_ctx->devs[i];

		if (!hdev || !hdev->decon)
			continue;
		if (hdev->decon->dev == dev ||
		    (hdev->decon->id == 0 && hwc_global_ctx->drm_dev->dev == dev))
			return hdev;
	}

	return NULL;
}

static struct drm_connector *hwc_find_connector(struct decon_device *decon,
						int conn_type_filter)
{
	struct drm_device *drm_dev = decon->drm_dev;
	struct drm_crtc *crtc = &decon->crtc->base;
	struct drm_connector_list_iter iter;
	struct drm_connector *conn, *found = NULL;
	u32 crtc_mask = drm_crtc_mask(crtc);

	drm_connector_list_iter_begin(drm_dev, &iter);
	drm_for_each_connector_iter(conn, &iter) {
		if (conn_type_filter >= 0 &&
		    conn->connector_type != conn_type_filter)
			continue;
		if (conn_type_filter < 0 &&
		    conn->connector_type == DRM_MODE_CONNECTOR_WRITEBACK)
			continue;
		if (conn->state && conn->state->crtc == crtc) {
			found = conn;
			break;
		}
		if (!found && conn->possible_encoders) {
			struct drm_encoder *enc;

			drm_for_each_encoder(enc, drm_dev) {
				if ((conn->possible_encoders & drm_encoder_mask(enc)) &&
				    (enc->possible_crtcs & crtc_mask)) {
					found = conn;
					break;
				}
			}
		}
	}
	drm_connector_list_iter_end(&iter);

	return found;
}

static struct exynos_panel *hwc_find_panel(struct decon_device *decon)
{
	struct drm_connector *conn = hwc_find_connector(decon, DRM_MODE_CONNECTOR_DSI);

	if (!conn)
		return NULL;

	return connector_to_exynos_panel(conn);
}

#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DP)
static struct dp_device *hwc_find_dp(struct decon_device *decon)
{
	struct drm_connector *conn = hwc_find_connector(decon, DRM_MODE_CONNECTOR_DisplayPort);

	if (!conn)
		return NULL;

	return container_of(conn, struct dp_device, connector);
}

static void hwc_drm_mode_to_v4l2_timings(const struct drm_display_mode *mode,
					 struct v4l2_dv_timings *timings)
{
	struct v4l2_bt_timings *bt = &timings->bt;

	memset(timings, 0, sizeof(*timings));
	timings->type = V4L2_DV_BT_656_1120;
	bt->width = mode->hdisplay;
	bt->height = mode->vdisplay;
	bt->interlaced = (mode->flags & DRM_MODE_FLAG_INTERLACE) ?
			 V4L2_DV_INTERLACED : V4L2_DV_PROGRESSIVE;
	bt->polarities =
		((mode->flags & DRM_MODE_FLAG_PVSYNC) ? V4L2_DV_VSYNC_POS_POL : 0) |
		((mode->flags & DRM_MODE_FLAG_PHSYNC) ? V4L2_DV_HSYNC_POS_POL : 0);
	bt->pixelclock = (u64)mode->clock * 1000ULL;
	bt->hfrontporch = mode->hsync_start - mode->hdisplay;
	bt->hsync = mode->hsync_end - mode->hsync_start;
	bt->hbackporch = mode->htotal - mode->hsync_end;
	bt->vfrontporch = mode->vsync_start - mode->vdisplay;
	bt->vsync = mode->vsync_end - mode->vsync_start;
	bt->vbackporch = mode->vtotal - mode->vsync_end;
}

static bool hwc_v4l2_timings_match_mode(const struct v4l2_dv_timings *timings,
					const struct drm_display_mode *mode)
{
	const struct v4l2_bt_timings *bt = &timings->bt;
	u32 clock_khz = (u32)div_u64(bt->pixelclock + 500ULL, 1000ULL);

	if (bt->width != mode->hdisplay || bt->height != mode->vdisplay)
		return false;
	if (abs((int)clock_khz - mode->clock) > 1)
		return false;
	if (bt->hfrontporch != mode->hsync_start - mode->hdisplay ||
	    bt->hsync != mode->hsync_end - mode->hsync_start ||
	    bt->hbackporch != mode->htotal - mode->hsync_end)
		return false;
	if (bt->vfrontporch != mode->vsync_start - mode->vdisplay ||
	    bt->vsync != mode->vsync_end - mode->vsync_start ||
	    bt->vbackporch != mode->vtotal - mode->vsync_end)
		return false;

	return true;
}

static void hwc_ensure_dp_modes(struct dp_device *dp, bool force)
{
	struct drm_device *drm_dev;

	if (!dp || dp->hpd_current_state != EXYNOS_HPD_PLUG)
		return;

	drm_dev = dp->connector.dev;
	mutex_lock(&drm_dev->mode_config.mutex);
	if (force || list_empty(&dp->connector.modes))
		drm_helper_probe_single_connector_modes(&dp->connector, 4096, 2160);
	mutex_unlock(&drm_dev->mode_config.mutex);
}

static int hwc_dp_apply_mode(struct exynos_fb_hwc_dev *hdev, struct dp_device *dp,
			     const struct drm_display_mode *target)
{
	struct drm_device *drm_dev = hdev->ctx->drm_dev;
	struct drm_crtc *crtc = &hdev->decon->crtc->base;
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state;
	struct drm_crtc_state *crtc_state;
	struct drm_connector_state *conn_state;
	int ret;

	drm_mode_copy(&dp->cur_mode, target);

	if (!crtc->state || !crtc->state->active)
		return 0;

	drm_modeset_acquire_init(&ctx, 0);
retry:
	state = drm_atomic_state_alloc(drm_dev);
	if (!state) {
		ret = -ENOMEM;
		goto out_fini;
	}
	state->acquire_ctx = &ctx;

	crtc_state = drm_atomic_get_crtc_state(state, crtc);
	if (IS_ERR(crtc_state)) {
		ret = PTR_ERR(crtc_state);
		goto out_put;
	}

	conn_state = drm_atomic_get_connector_state(state, &dp->connector);
	if (IS_ERR(conn_state)) {
		ret = PTR_ERR(conn_state);
		goto out_put;
	}

	ret = drm_atomic_set_mode_for_crtc(crtc_state, target);
	if (ret)
		goto out_put;

	ret = drm_atomic_set_crtc_for_connector(conn_state, crtc);
	if (ret)
		goto out_put;

	ret = drm_atomic_commit(state);
out_put:
	drm_atomic_state_put(state);
	if (ret == -EDEADLK) {
		drm_modeset_backoff(&ctx);
		goto retry;
	}
out_fini:
	drm_modeset_drop_locks(&ctx);
	drm_modeset_acquire_fini(&ctx);
	return ret;
}

static int hwc_dp_set_preset(struct exynos_fb_hwc_dev *hdev, struct dp_device *dp,
			     const struct v4l2_dv_timings *timings)
{
	struct drm_display_mode *m;
	struct drm_display_mode target;
	bool found = false;

	if (dp->hpd_current_state == EXYNOS_HPD_UNPLUG)
		return 0;

	hwc_ensure_dp_modes(dp, false);

	mutex_lock(&hdev->ctx->drm_dev->mode_config.mutex);
	list_for_each_entry(m, &dp->connector.modes, head) {
		if (hwc_v4l2_timings_match_mode(timings, m)) {
			drm_mode_copy(&target, m);
			found = true;
			break;
		}
	}
	if (!found) {
		list_for_each_entry(m, &dp->connector.modes, head) {
			if (m->hdisplay == timings->bt.width &&
			    m->vdisplay == timings->bt.height) {
				drm_mode_copy(&target, m);
				found = true;
				break;
			}
		}
	}
	mutex_unlock(&hdev->ctx->drm_dev->mode_config.mutex);

	if (!found)
		return -EINVAL;

	return hwc_dp_apply_mode(hdev, dp, &target);
}

#define HWC_DP_MAX_ENUM_MODES	64

static int hwc_dp_enum_preset(struct exynos_fb_hwc_dev *hdev,
			      struct dp_device *dp,
			      struct v4l2_enum_dv_timings *etimings)
{
	const struct drm_display_mode *modes[HWC_DP_MAX_ENUM_MODES];
	struct drm_display_mode *m;
	u32 i, j, cnt = 0;

	if (dp->hpd_current_state != EXYNOS_HPD_PLUG) {
		if (etimings->index == 0) {
			etimings->timings = supported_videos[V640X480P60].dv_timings;
			return 0;
		}
		return -E2BIG;
	}

	hwc_ensure_dp_modes(dp, etimings->index == 0);

	mutex_lock(&hdev->ctx->drm_dev->mode_config.mutex);
	list_for_each_entry(m, &dp->connector.modes, head) {
		bool is_vga = (m->hdisplay == 640 && m->vdisplay == 480);
		int vref = drm_mode_vrefresh(m);
		bool dup = false;

		if (m->flags & DRM_MODE_FLAG_INTERLACE)
			continue;
		if (!is_vga && dp->cur_pix_clk && m->clock > (int)dp->cur_pix_clk)
			continue;

		for (i = 0; i < cnt; i++) {
			if (modes[i]->hdisplay == m->hdisplay &&
			    modes[i]->vdisplay == m->vdisplay &&
			    drm_mode_vrefresh(modes[i]) == vref) {
				dup = true;
				break;
			}
		}
		if (dup)
			continue;

		if (cnt < HWC_DP_MAX_ENUM_MODES)
			modes[cnt++] = m;
	}

	/* Sort ascending by pixel clock (then area) to match dpu30 preset order */
	for (i = 1; i < cnt; i++) {
		const struct drm_display_mode *key = modes[i];
		u64 key_area = (u64)key->hdisplay * key->vdisplay;

		j = i;
		while (j > 0) {
			u64 prev_area = (u64)modes[j - 1]->hdisplay *
					modes[j - 1]->vdisplay;

			if (modes[j - 1]->clock < key->clock ||
			    (modes[j - 1]->clock == key->clock &&
			     prev_area <= key_area))
				break;
			modes[j] = modes[j - 1];
			j--;
		}
		modes[j] = key;
	}

	if (etimings->index < cnt) {
		hwc_drm_mode_to_v4l2_timings(modes[etimings->index],
					     &etimings->timings);
		mutex_unlock(&hdev->ctx->drm_dev->mode_config.mutex);
		return 0;
	}

	mutex_unlock(&hdev->ctx->drm_dev->mode_config.mutex);
	return -E2BIG;
}

static int hwc_get_dp_config(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dp_device *dp = hwc_find_dp(hdev->decon);
	struct dpu30_displayport_data data;
	int ret = 0;

	if (!dp)
		return -ENODEV;

	if (copy_from_user(&data, (void __user *)arg, sizeof(data)))
		return -EFAULT;

	switch (data.state) {
	case DPU30_DP_STATE_PRESET:
		if (dp->cur_mode.hdisplay && dp->cur_mode.vdisplay)
			hwc_drm_mode_to_v4l2_timings(&dp->cur_mode, &data.timings);
		else
			data.timings = supported_videos[V640X480P60].dv_timings;
		break;
	case DPU30_DP_STATE_ENUM_PRESET:
		ret = hwc_dp_enum_preset(hdev, dp, &data.etimings);
		break;
	case DPU30_DP_STATE_HDR_INFO:
		data.hdr_support = (int)dp->rx_edid_data.hdr_support;
		break;
	case DPU30_DP_STATE_AUDIO:
		data.audio_info = edid_audio_informs(dp);
		break;
	default:
		ret = -EINVAL;
		break;
	}

	if (!ret && copy_to_user((void __user *)arg, &data, sizeof(data)))
		return -EFAULT;

	return ret;
}

static int hwc_set_dp_config(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dp_device *dp = hwc_find_dp(hdev->decon);
	struct dpu30_displayport_data data;
	int ret = 0;

	if (!dp)
		return -ENODEV;

	if (copy_from_user(&data, (void __user *)arg, sizeof(data)))
		return -EFAULT;

	switch (data.state) {
	case DPU30_DP_STATE_PRESET:
		ret = hwc_dp_set_preset(hdev, dp, &data.timings);
		break;
	case DPU30_DP_STATE_RECONNECTION:
		dp_set_reconnection(dp);
		break;
	default:
		ret = -EINVAL;
		break;
	}

	return ret;
}
#endif

static ssize_t hwc_vsync_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct exynos_fb_hwc_dev *hdev = hwc_find_dev_by_kobj(&dev->kobj);
	struct drm_crtc *crtc;
	u64 ts_ns;
	int fps = 60;

	if (!hdev || !hdev->decon || !hdev->decon->crtc)
		return -ENODEV;

	crtc = &hdev->decon->crtc->base;
	if (crtc->state) {
		int cur_fps = drm_mode_vrefresh(&crtc->state->mode);

		if (cur_fps > 0)
			fps = cur_fps;
	}

	mutex_lock(&hdev->lock);
	ts_ns = ktime_to_ns(hdev->vsync_timestamp);
	mutex_unlock(&hdev->lock);

	return scnprintf(buf, PAGE_SIZE, "%llu %d\n", ts_ns, fps);
}
static DEVICE_ATTR(vsync, 0444, hwc_vsync_show, NULL);

static ssize_t hwc_psr_info_show(struct device *dev, struct device_attribute *attr,
				 char *buf)
{
	struct exynos_fb_hwc_dev *hdev = hwc_find_dev_by_kobj(&dev->kobj);
	struct decon_device *decon;
	struct exynos_panel *panel;
	struct {
		u32 w;
		u32 h;
		u32 slice_w;
		u32 slice_h;
		u32 dsc_en;
	} res[16];
	u32 cnt = 0;
	u32 psr_mode = DPU30_VIDEO_MODE;
	int len, i, j;

	if (!hdev || !hdev->decon)
		return -ENODEV;

	decon = hdev->decon;
	if (decon->config.mode.op_mode == DECON_COMMAND_MODE)
		psr_mode = DPU30_MIPI_COMMAND_MODE;

	panel = hwc_find_panel(decon);
	if (panel && panel->desc && panel->desc->modes && panel->desc->num_modes > 0) {
		for (i = 0; i < panel->desc->num_modes && cnt < ARRAY_SIZE(res); i++) {
			const struct exynos_panel_mode *pm = &panel->desc->modes[i];
			u32 w = pm->mode.hdisplay;
			u32 h = pm->mode.vdisplay;
			bool exists = false;

			for (j = 0; j < cnt; j++) {
				if (res[j].w == w && res[j].h == h) {
					exists = true;
					break;
				}
			}
			if (exists)
				continue;

			res[cnt].w = w;
			res[cnt].h = h;
			if (pm->exynos_mode.dsc.enabled) {
				res[cnt].slice_w = pm->exynos_mode.dsc.slice_count ?
					(w / pm->exynos_mode.dsc.slice_count) : w;
				res[cnt].slice_h = pm->exynos_mode.dsc.slice_height ?
					pm->exynos_mode.dsc.slice_height : h;
				res[cnt].dsc_en = 1;
			} else {
				res[cnt].slice_w = 1;
				res[cnt].slice_h = 1;
				res[cnt].dsc_en = 0;
			}
			cnt++;
		}
	} else {
		const struct decon_config *cfg = &decon->config;

		res[0].w = cfg->image_width ? cfg->image_width :
			(hdev->fbi ? hdev->fbi->var.xres : 0);
		res[0].h = cfg->image_height ? cfg->image_height :
			(hdev->fbi ? hdev->fbi->var.yres : 0);
		if (cfg->dsc.enabled) {
			res[0].slice_w = cfg->dsc.slice_width ?
				cfg->dsc.slice_width : res[0].w;
			res[0].slice_h = cfg->dsc.slice_height ?
				cfg->dsc.slice_height : res[0].h;
			res[0].dsc_en = 1;
		} else {
			res[0].slice_w = 1;
			res[0].slice_h = 1;
			res[0].dsc_en = 0;
		}
		cnt = (res[0].w && res[0].h) ? 1 : 0;
	}

	len = scnprintf(buf, PAGE_SIZE, "%u\n%u\n", psr_mode, cnt);
	for (i = 0; i < cnt; i++) {
		len += scnprintf(buf + len, PAGE_SIZE - len,
				 "%u\n%u\n%u\n%u\n%u\n",
				 res[i].w, res[i].h,
				 res[i].slice_w, res[i].slice_h,
				 res[i].dsc_en);
	}

	return len;
}
static DEVICE_ATTR(psr_info, 0444, hwc_psr_info_show, NULL);

static int hwc_vsync_thread_fn(void *data)
{
	struct exynos_fb_hwc_dev *hdev = data;
	ktime_t last_ts = 0;

	while (!kthread_should_stop()) {
		wait_event_interruptible(hdev->vsync_wait,
			kthread_should_stop() ||
			(READ_ONCE(hdev->vsync_requested) &&
			 last_ts != READ_ONCE(hdev->vsync_timestamp)));

		if (kthread_should_stop())
			break;

		last_ts = READ_ONCE(hdev->vsync_timestamp);
		if (hdev->decon && hdev->decon->dev)
			sysfs_notify(&hdev->decon->dev->kobj, NULL, "vsync");
		if (hdev->sysfs_on_drm && hdev->ctx->drm_dev->dev)
			sysfs_notify(&hdev->ctx->drm_dev->dev->kobj, NULL, "vsync");
	}

	return 0;
}

void exynos_drm_fb_hwc_vsync_notify(struct drm_device *drm_dev,
				    struct drm_crtc *crtc)
{
	struct exynos_drm_crtc *exynos_crtc;
	struct decon_device *decon;
	struct exynos_fb_hwc_dev *hdev;

	if (!hwc_global_ctx || !crtc)
		return;

	exynos_crtc = to_exynos_crtc(crtc);
	decon = exynos_crtc->ctx;
	if (!decon || decon->id >= MAX_DECON_CNT)
		return;

	hdev = hwc_global_ctx->devs[decon->id];
	if (!hdev)
		return;

	WRITE_ONCE(hdev->vsync_timestamp, ktime_get());
	if (READ_ONCE(hdev->vsync_requested))
		wake_up_interruptible(&hdev->vsync_wait);
}
EXPORT_SYMBOL_GPL(exynos_drm_fb_hwc_vsync_notify);

static void hwc_sync_vblank_ref(struct exynos_fb_hwc_dev *hdev)
{
	struct drm_crtc *crtc = &hdev->decon->crtc->base;
	bool should_hold = hdev->vsync_requested &&
			   hdev->decon->state != DECON_STATE_OFF;

	if (should_hold && !hdev->vsync_vblank_held) {
		if (drm_crtc_vblank_get(crtc) == 0)
			hdev->vsync_vblank_held = true;
	} else if (!should_hold && hdev->vsync_vblank_held) {
		drm_crtc_vblank_put(crtc);
		hdev->vsync_vblank_held = false;
	}
}

static int hwc_set_vsync_int(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	u32 enable = 0;

	if (get_user(enable, (u32 __user *)arg))
		return -EFAULT;

	mutex_lock(&hdev->lock);
	WRITE_ONCE(hdev->vsync_requested, !!enable);
	hwc_sync_vblank_ref(hdev);
	mutex_unlock(&hdev->lock);

	return 0;
}

static int hwc_wait_for_vsync(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct drm_crtc *crtc = &hdev->decon->crtc->base;
	u64 prev_vblank, cur_vblank;
	u64 ts_ns;
	int ret;

	if (hdev->decon->state == DECON_STATE_OFF)
		return -ENODEV;

	ret = drm_crtc_vblank_get(crtc);
	if (ret)
		return ret;

	prev_vblank = drm_crtc_vblank_count(crtc);
	ret = wait_event_interruptible_timeout(crtc->dev->vblank[drm_crtc_index(crtc)].queue,
			(cur_vblank = drm_crtc_vblank_count(crtc)) != prev_vblank,
			msecs_to_jiffies(100));
	drm_crtc_vblank_put(crtc);

	if (ret <= 0)
		return ret ? ret : -ETIMEDOUT;

	if (arg) {
		ts_ns = ktime_to_ns(ktime_get());
		if (copy_to_user((void __user *)arg, &ts_ns, sizeof(ts_ns)))
			return -EFAULT;
	}

	return 0;
}

static u32 hwc_translate_psr_mode(const struct decon_device *decon)
{
	if (decon->config.mode.op_mode == DECON_COMMAND_MODE)
		return DPU30_MIPI_COMMAND_MODE;
	return DPU30_VIDEO_MODE;
}

static int hwc_get_disp_info(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dpu30_disp_info info;
	struct exynos_panel *panel = hwc_find_panel(hdev->decon);
	const struct exynos_panel_desc *desc = panel ? panel->desc : NULL;
	int i, n = 0;

	memset(&info, 0, sizeof(info));
	if (copy_from_user(&info, (void __user *)arg, sizeof(info)))
		return -EFAULT;

	info.psr_mode = hwc_translate_psr_mode(hdev->decon);
	if (hdev->decon->dev && hdev->decon->dev->of_node)
		of_property_read_u32(hdev->decon->dev->of_node, "chip_ver",
				     &info.chip_ver);

	if (desc && desc->modes && desc->num_modes > 0) {
		u32 prev_w = 0, prev_h = 0;

		for (i = 0; i < desc->num_modes && n < DPU30_MAX_RES_NUMBER; i++) {
			const struct exynos_panel_mode *pm = &desc->modes[i];
			bool dup = false;
			int j;

			for (j = 0; j < n; j++) {
				if (info.mres_info.res_info[j].width == pm->mode.hdisplay &&
				    info.mres_info.res_info[j].height == pm->mode.vdisplay) {
					dup = true;
					break;
				}
			}
			if (dup)
				continue;

			info.mres_info.res_info[n].width = pm->mode.hdisplay;
			info.mres_info.res_info[n].height = pm->mode.vdisplay;
			info.mres_info.res_info[n].dsc_en = pm->exynos_mode.dsc.enabled ? 1 : 0;
			if (pm->exynos_mode.dsc.enabled && pm->exynos_mode.dsc.dsc_count) {
				info.mres_info.res_info[n].dsc_width =
					pm->mode.hdisplay / pm->exynos_mode.dsc.dsc_count;
				info.mres_info.res_info[n].dsc_height =
					pm->exynos_mode.dsc.slice_height;
			}
			if (n > 0 && (prev_w != pm->mode.hdisplay || prev_h != pm->mode.vdisplay))
				info.mres_info.en = 1;
			prev_w = pm->mode.hdisplay;
			prev_h = pm->mode.vdisplay;
			n++;
		}
		info.mres_info.number = n;
	} else if (hdev->decon->crtc->base.state) {
		const struct drm_display_mode *m = &hdev->decon->crtc->base.state->mode;
#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DP)
		struct dp_device *dp = hwc_find_dp(hdev->decon);

		if ((!m->hdisplay || !m->vdisplay) && dp &&
		    dp->cur_mode.hdisplay && dp->cur_mode.vdisplay)
			m = &dp->cur_mode;
#endif
		info.mres_info.number = 1;
		info.mres_info.res_info[0].width = m->hdisplay;
		info.mres_info.res_info[0].height = m->vdisplay;
	}

	if (copy_to_user((void __user *)arg, &info, sizeof(info)))
		return -EFAULT;

	return 0;
}

static void hwc_fill_size_range(struct dpu30_size_range *dst,
				const struct dpp_size_range *src)
{
	dst->min = src->min;
	dst->max = src->max;
	dst->align = src->align;
}

static void hwc_fill_dpp_ch(struct dpp_device *dpp,
			    struct dpu30_dpp_ch_restriction *ch)
{
	struct device_node *np = dpp->dev->of_node;
	const struct dpp_restriction *r = &dpp->restriction;
	u32 fmt_cnt = 0;
	u32 rot_max = 0;
	u32 lib_rsvd = 0;
	int i;

	memset(ch, 0, sizeof(*ch));
	ch->id = dpp->id;
	ch->attr = dpp->attr;

	hwc_fill_size_range(&ch->restriction.src_f_w, &r->src_f_w);
	hwc_fill_size_range(&ch->restriction.src_f_h, &r->src_f_h);
	hwc_fill_size_range(&ch->restriction.src_w, &r->src_w);
	hwc_fill_size_range(&ch->restriction.src_h, &r->src_h);
	ch->restriction.src_x_align = r->src_x_align;
	ch->restriction.src_y_align = r->src_y_align;

	hwc_fill_size_range(&ch->restriction.dst_f_w, &r->dst_f_w);
	hwc_fill_size_range(&ch->restriction.dst_f_h, &r->dst_f_h);
	hwc_fill_size_range(&ch->restriction.dst_w, &r->dst_w);
	hwc_fill_size_range(&ch->restriction.dst_h, &r->dst_h);
	ch->restriction.dst_x_align = r->dst_x_align;
	ch->restriction.dst_y_align = r->dst_y_align;

	hwc_fill_size_range(&ch->restriction.blk_w, &r->blk_w);
	hwc_fill_size_range(&ch->restriction.blk_h, &r->blk_h);
	ch->restriction.blk_x_align = r->blk_x_align;
	ch->restriction.blk_y_align = r->blk_y_align;

	ch->restriction.src_h_rot_max = r->src_h_rot_max;
	ch->restriction.scale_down = r->scale_down;
	ch->restriction.scale_up = r->scale_up;

	for (i = 0; i < DPU30_DEFAULT_FMT_CNT; i++)
		ch->restriction.format[i] = dpu30_default_fmts[i];
	ch->restriction.format_cnt = DPU30_DEFAULT_FMT_CNT;

	if (np) {
		of_property_read_u32(np, "src_w_rot_max", &rot_max);
		if (of_property_read_u32(np, "lib_reserved", &lib_rsvd) &&
		    of_property_read_bool(np, "lib_reserved"))
			lib_rsvd = 1;
		ch->restriction.reserved[DPU30_SRC_W_ROT_MAX] = rot_max;
		ch->restriction.reserved[DPU30_LIB_RESERVED] = lib_rsvd;

		if (!of_property_read_u32(np, "fmt_cnt", &fmt_cnt) &&
		    fmt_cnt > 0 &&
		    fmt_cnt + DPU30_DEFAULT_FMT_CNT <= DPU30_MAX_FMT_CNT) {
			if (!of_property_read_u32_array(np, "fmt",
					&ch->restriction.format[DPU30_DEFAULT_FMT_CNT],
					fmt_cnt))
				ch->restriction.format_cnt =
					DPU30_DEFAULT_FMT_CNT + fmt_cnt;
		}
	}
}

static int hwc_get_disp_restrictions(unsigned long arg)
{
	struct dpu30_dpp_restrictions_info *info;
	int i, cnt = 0;

	info = kzalloc(sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->ver = DPU30_DISP_RESTRICTION_VER;
	for (i = 0; i < MAX_DPP_CNT && cnt < DPU30_MAX_DPP_CNT; i++) {
		struct dpp_device *dpp = get_dpp_drvdata(i);

		if (!dpp)
			continue;
		hwc_fill_dpp_ch(dpp, &info->dpp_ch[cnt++]);
	}
	info->dpp_cnt = cnt;

	if (copy_to_user((void __user *)arg, info, sizeof(*info))) {
		kfree(info);
		return -EFAULT;
	}

	kfree(info);
	return 0;
}

static int hwc_get_dpp_cnt(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	u32 i, cnt = hdev->decon->dpp_cnt;

	if (!cnt) {
		for (i = 0; i < MAX_DPP_CNT; i++) {
			if (get_dpp_drvdata(i))
				cnt++;
		}
	}

	if (copy_to_user((void __user *)arg, &cnt, sizeof(cnt)))
		return -EFAULT;

	return 0;
}

static int hwc_get_dpp_restriction(unsigned long arg)
{
	struct dpu30_dpp_ch_restriction ch;
	struct dpp_device *dpp;

	if (copy_from_user(&ch, (void __user *)arg, sizeof(ch)))
		return -EFAULT;

	if (ch.id < 0 || ch.id >= MAX_DPP_CNT)
		return -EINVAL;

	dpp = get_dpp_drvdata(ch.id);
	if (!dpp)
		return -ENODEV;

	hwc_fill_dpp_ch(dpp, &ch);
	if (copy_to_user((void __user *)arg, &ch, sizeof(ch)))
		return -EFAULT;

	return 0;
}

static int hwc_get_hdr_capa_num(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dpu30_hdr_capabilities_info info;
	struct exynos_panel *panel = hwc_find_panel(hdev->decon);
	int count = 0;

	memset(&info, 0, sizeof(info));
	if (panel && panel->desc) {
		const struct exynos_panel_desc *desc = panel->desc;

		count = hweight32(desc->hdr_formats & 0x1e);
		info.out_num = count;
		info.max_luminance = desc->max_luminance;
		info.max_average_luminance = desc->max_avg_luminance;
		info.min_luminance = desc->min_luminance;
	}

	if (copy_to_user((void __user *)arg, &info, sizeof(info)))
		return -EFAULT;

	return 0;
}

static int hwc_get_hdr_capa(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dpu30_hdr_capabilities capa;
	struct exynos_panel *panel = hwc_find_panel(hdev->decon);
	int i, n = 0;

	memset(&capa, 0, sizeof(capa));
	if (panel && panel->desc) {
		u32 fmts = panel->desc->hdr_formats;

		for (i = 1; i <= DPU30_HDR_CAPA_NUM; i++) {
			if (fmts & BIT(i))
				capa.out_types[n++] = i;
		}
	}

	if (copy_to_user((void __user *)arg, &capa, sizeof(capa)))
		return -EFAULT;

	return 0;
}

static const u32 dpu30_color_modes[] = {
	HAL_COLOR_MODE_NATIVE,
	HAL_COLOR_MODE_SRGB,
	HAL_COLOR_MODE_DCI_P3,
	HAL_COLOR_MODE_DISPLAY_P3,
};

static const u32 dpu30_render_intents[] = {
	HAL_RENDER_INTENT_COLORIMETRIC,
	HAL_RENDER_INTENT_ENHANCE,
};

static int hwc_get_color_mode_num(unsigned long arg)
{
	u32 cnt = ARRAY_SIZE(dpu30_color_modes);

	if (copy_to_user((void __user *)arg, &cnt, sizeof(cnt)))
		return -EFAULT;
	return 0;
}

static int hwc_get_color_mode(unsigned long arg)
{
	struct dpu30_color_mode_info info;

	if (copy_from_user(&info, (void __user *)arg, sizeof(info)))
		return -EFAULT;

	if (info.index < 0 || info.index >= ARRAY_SIZE(dpu30_color_modes))
		return -EINVAL;

	info.color_mode = dpu30_color_modes[info.index];
	if (copy_to_user((void __user *)arg, &info, sizeof(info)))
		return -EFAULT;

	return 0;
}

static int hwc_get_render_intents_num(unsigned long arg)
{
	struct dpu30_render_intents_num_info info;

	if (copy_from_user(&info, (void __user *)arg, sizeof(info)))
		return -EFAULT;

	info.render_intent_num = ARRAY_SIZE(dpu30_render_intents);
	if (copy_to_user((void __user *)arg, &info, sizeof(info)))
		return -EFAULT;

	return 0;
}

static int hwc_get_render_intent(unsigned long arg)
{
	struct dpu30_render_intent_info info;

	if (copy_from_user(&info, (void __user *)arg, sizeof(info)))
		return -EFAULT;

	if (info.index >= ARRAY_SIZE(dpu30_render_intents))
		return -EINVAL;

	info.render_intent = dpu30_render_intents[info.index];
	if (copy_to_user((void __user *)arg, &info, sizeof(info)))
		return -EFAULT;

	return 0;
}

static int hwc_apply_crtc_color_mode(struct exynos_fb_hwc_dev *hdev,
				     u32 color_mode, u32 render_intent)
{
	struct drm_device *drm_dev = hdev->ctx->drm_dev;
	struct drm_crtc *crtc = &hdev->decon->crtc->base;
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state;
	struct drm_crtc_state *crtc_state;
	struct exynos_drm_crtc_state *exynos_crtc_state;
	int ret;

	drm_modeset_acquire_init(&ctx, 0);
retry:
	state = drm_atomic_state_alloc(drm_dev);
	if (!state) {
		ret = -ENOMEM;
		goto out_fini;
	}
	state->acquire_ctx = &ctx;

	crtc_state = drm_atomic_get_crtc_state(state, crtc);
	if (IS_ERR(crtc_state)) {
		ret = PTR_ERR(crtc_state);
		goto out_put;
	}

	exynos_crtc_state = to_exynos_crtc_state(crtc_state);
	exynos_crtc_state->color_mode = color_mode;
	exynos_crtc_state->render_intent = render_intent;

	if (!crtc_state->enable) {
		ret = 0;
		goto out_put;
	}

	ret = drm_atomic_commit(state);
out_put:
	drm_atomic_state_put(state);
	if (ret == -EDEADLK) {
		drm_modeset_backoff(&ctx);
		goto retry;
	}
out_fini:
	drm_modeset_drop_locks(&ctx);
	drm_modeset_acquire_fini(&ctx);
	return ret;
}

static int hwc_set_color_mode(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	u32 color_mode;

	if (copy_from_user(&color_mode, (void __user *)arg, sizeof(color_mode)))
		return -EFAULT;

	hdev->color_mode = color_mode;
	hdev->render_intent = HAL_RENDER_INTENT_COLORIMETRIC;
	return hwc_apply_crtc_color_mode(hdev, hdev->color_mode, hdev->render_intent);
}

static int hwc_set_color_mode_with_intent(struct exynos_fb_hwc_dev *hdev,
					  unsigned long arg)
{
	struct dpu30_color_mode_with_render_intent_info info;

	if (copy_from_user(&info, (void __user *)arg, sizeof(info)))
		return -EFAULT;

	hdev->color_mode = info.color_mode;
	hdev->render_intent = info.render_intent;
	return hwc_apply_crtc_color_mode(hdev, info.color_mode, info.render_intent);
}

static int hwc_get_readback_attr(unsigned long arg)
{
	struct dpu30_readback_attribute attr = {
		.format = DPU30_FMT_BGRA_8888,
		.dataspace = 0,
	};

	if (copy_to_user((void __user *)arg, &attr, sizeof(attr)))
		return -EFAULT;
	return 0;
}

static int hwc_get_display_mode_num(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct exynos_panel *panel = hwc_find_panel(hdev->decon);
	struct drm_connector *conn = hwc_find_connector(hdev->decon, -1);
	struct drm_display_mode *m;
	u32 cnt = 0;

	if (panel && panel->desc && panel->desc->num_modes > 0) {
		cnt = panel->desc->num_modes;
	} else if (conn) {
		mutex_lock(&hdev->ctx->drm_dev->mode_config.mutex);
		list_for_each_entry(m, &conn->modes, head)
			cnt++;
		mutex_unlock(&hdev->ctx->drm_dev->mode_config.mutex);
	}

	if (!cnt && hdev->decon->crtc->base.state &&
	    hdev->decon->crtc->base.state->mode.hdisplay > 0)
		cnt = 1;

	if (copy_to_user((void __user *)arg, &cnt, sizeof(cnt)))
		return -EFAULT;

	return 0;
}

static int hwc_get_display_mode(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dpu30_display_mode mode_info;
	struct exynos_panel *panel = hwc_find_panel(hdev->decon);
	struct drm_connector *conn = hwc_find_connector(hdev->decon, -1);
	struct drm_display_mode *m, *target = NULL;
	u32 idx = 0;

	if (copy_from_user(&mode_info, (void __user *)arg, sizeof(mode_info)))
		return -EFAULT;

	if (panel && panel->desc && panel->desc->modes &&
	    panel->desc->num_modes > 0) {
		const struct drm_display_mode *pm;

		if (mode_info.index >= panel->desc->num_modes)
			return -EINVAL;
		pm = &panel->desc->modes[mode_info.index].mode;
		mode_info.width = pm->hdisplay;
		mode_info.height = pm->vdisplay;
		mode_info.mm_width = pm->width_mm ? pm->width_mm :
			(conn ? conn->display_info.width_mm : 0);
		mode_info.mm_height = pm->height_mm ? pm->height_mm :
			(conn ? conn->display_info.height_mm : 0);
		mode_info.fps = drm_mode_vrefresh(pm);
		mode_info.group = 0;
		goto out_copy;
	}

	if (conn) {
		mutex_lock(&hdev->ctx->drm_dev->mode_config.mutex);
		list_for_each_entry(m, &conn->modes, head) {
			if (idx == mode_info.index) {
				target = m;
				break;
			}
			idx++;
		}
		if (target) {
			mode_info.width = target->hdisplay;
			mode_info.height = target->vdisplay;
			mode_info.mm_width = target->width_mm ? target->width_mm :
				conn->display_info.width_mm;
			mode_info.mm_height = target->height_mm ? target->height_mm :
				conn->display_info.height_mm;
			mode_info.fps = drm_mode_vrefresh(target);
			mode_info.group = 0;
		}
		mutex_unlock(&hdev->ctx->drm_dev->mode_config.mutex);
	}

	if (!target) {
		if (mode_info.index != 0 || !hdev->decon->crtc->base.state ||
		    !hdev->decon->crtc->base.state->mode.hdisplay)
			return -EINVAL;
		m = &hdev->decon->crtc->base.state->mode;
		mode_info.width = m->hdisplay;
		mode_info.height = m->vdisplay;
		mode_info.mm_width = conn ? conn->display_info.width_mm : m->width_mm;
		mode_info.mm_height = conn ? conn->display_info.height_mm : m->height_mm;
		mode_info.fps = drm_mode_vrefresh(m);
		mode_info.group = 0;
	}

out_copy:
	if (copy_to_user((void __user *)arg, &mode_info, sizeof(mode_info)))
		return -EFAULT;

	return 0;
}

static int hwc_get_display_current_mode(struct exynos_fb_hwc_dev *hdev,
					unsigned long arg)
{
	struct exynos_panel *panel = hwc_find_panel(hdev->decon);
	struct drm_connector *conn = hwc_find_connector(hdev->decon, -1);
	struct drm_crtc_state *crtc_state = hdev->decon->crtc->base.state;
	struct drm_display_mode *m;
	u32 idx = 0, cur_idx = 0;

	if (panel && panel->desc && panel->desc->modes && panel->current_mode) {
		cur_idx = panel->current_mode - panel->desc->modes;
		if (cur_idx >= panel->desc->num_modes)
			cur_idx = 0;
	} else if (conn && crtc_state) {
		mutex_lock(&hdev->ctx->drm_dev->mode_config.mutex);
		list_for_each_entry(m, &conn->modes, head) {
			if (drm_mode_equal(m, &crtc_state->mode)) {
				cur_idx = idx;
				break;
			}
			idx++;
		}
		mutex_unlock(&hdev->ctx->drm_dev->mode_config.mutex);
	}

	if (copy_to_user((void __user *)arg, &cur_idx, sizeof(cur_idx)))
		return -EFAULT;

	return 0;
}

static int hwc_get_edid(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dpu30_edid_data *edid;
	struct drm_connector *conn;
	int ret = 0;

	edid = kzalloc(sizeof(*edid), GFP_KERNEL);
	if (!edid)
		return -ENOMEM;

	conn = hwc_find_connector(hdev->decon, -1);
#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DP)
	if (conn && conn->connector_type == DRM_MODE_CONNECTOR_DisplayPort &&
	    !conn->edid_blob_ptr)
		hwc_ensure_dp_modes(hwc_find_dp(hdev->decon), false);
#endif
	if (conn && conn->edid_blob_ptr && conn->edid_blob_ptr->data) {
		size_t copy_len = min_t(size_t, conn->edid_blob_ptr->length,
					sizeof(edid->edid_data));

		edid->size = copy_len;
		memcpy(edid->edid_data, conn->edid_blob_ptr->data, copy_len);
	}

	if (copy_to_user((void __user *)arg, edid, sizeof(*edid)))
		ret = -EFAULT;

	kfree(edid);
	return ret;
}

static struct drm_display_mode *hwc_match_mode(struct drm_connector *conn,
					       const struct drm_display_mode *cur,
					       u32 req_w, u32 req_h, u32 req_fps,
					       bool prefer_phs);

static bool hwc_panel_supports_doze(const struct exynos_panel *panel)
{
	const struct exynos_panel_desc *desc = panel ? panel->desc : NULL;

	return desc && (desc->num_lp_modes ||
			(IS_ENABLED(CONFIG_DRM_PANEL_MCD_COMMON) &&
			 IS_ENABLED(CONFIG_MCD_PANEL_LPM) && desc->num_modes &&
			 !(desc->modes[0].exynos_mode.mode_flags & MIPI_DSI_MODE_VIDEO)));
}

static bool hwc_panel_mode_is_lp(struct exynos_panel *panel,
				 const struct drm_display_mode *mode)
{
	int i;

	if (!panel || !panel->desc || !panel->desc->lp_modes ||
	    !mode || !mode->hdisplay)
		return false;

	for (i = 0; i < (int)panel->desc->num_lp_modes; i++) {
		if (drm_mode_equal(&panel->desc->lp_modes[i].mode, mode))
			return true;
	}

	return false;
}

static const struct drm_display_mode *
hwc_find_panel_lp_mode(struct exynos_panel *panel,
		       const struct drm_display_mode *ref)
{
	int i;

	if (!panel || !panel->desc || !panel->desc->lp_modes ||
	    !panel->desc->num_lp_modes)
		return NULL;

	if (ref && ref->hdisplay && ref->vdisplay) {
		for (i = 0; i < (int)panel->desc->num_lp_modes; i++) {
			const struct drm_display_mode *m =
				&panel->desc->lp_modes[i].mode;

			if (m->hdisplay == ref->hdisplay &&
			    m->vdisplay == ref->vdisplay)
				return m;
		}
	}

	return &panel->desc->lp_modes[0].mode;
}

static int hwc_commit_power_mode(struct exynos_fb_hwc_dev *hdev, u32 pwr_mode)
{
	struct drm_device *drm_dev = hdev->ctx->drm_dev;
	struct drm_crtc *crtc = &hdev->decon->crtc->base;
	struct drm_connector *conn = hwc_find_connector(hdev->decon, -1);
	struct exynos_panel *panel = (conn && conn->connector_type == DRM_MODE_CONNECTOR_DSI) ?
				     connector_to_exynos_panel(conn) : NULL;
	bool has_lp_modes = panel && panel->desc &&
			    panel->desc->lp_modes && panel->desc->num_lp_modes > 0;
	bool supports_doze = hwc_panel_supports_doze(panel);
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state;
	struct drm_crtc_state *crtc_state;
	struct drm_connector_state *conn_state;
	struct exynos_drm_connector_state *exynos_conn_state;
	bool want_lp = (pwr_mode == DPU30_PWR_DOZE ||
			pwr_mode == DPU30_PWR_DOZE_SUSPEND);
	bool active = pwr_mode != DPU30_PWR_OFF &&
		      (!supports_doze || pwr_mode != DPU30_PWR_DOZE_SUSPEND);
	int ret;

	drm_modeset_acquire_init(&ctx, 0);
retry:
	state = drm_atomic_state_alloc(drm_dev);
	if (!state) {
		ret = -ENOMEM;
		goto out_fini;
	}
	state->acquire_ctx = &ctx;

	crtc_state = drm_atomic_get_crtc_state(state, crtc);
	if (IS_ERR(crtc_state)) {
		ret = PTR_ERR(crtc_state);
		goto out_put;
	}

	if (crtc_state->enable && crtc_state->active == active &&
	    (!has_lp_modes ||
	     hwc_panel_mode_is_lp(panel, &crtc_state->mode) == want_lp)) {
		mutex_lock(&hdev->lock);
		if (hdev->pwr_mode == pwr_mode) {
			mutex_unlock(&hdev->lock);
			ret = 0;
			goto out_put;
		}
		mutex_unlock(&hdev->lock);
	}

	crtc_state->active = active;

	if (!active) {
		struct drm_plane *plane;

		drm_for_each_plane(plane, drm_dev) {
			struct drm_plane_state *pstate;

			if (!plane->state || plane->state->crtc != crtc)
				continue;
			pstate = drm_atomic_get_plane_state(state, plane);
			if (IS_ERR(pstate)) {
				ret = PTR_ERR(pstate);
				goto out_put;
			}
			ret = drm_atomic_set_crtc_for_plane(pstate, NULL);
			if (ret)
				goto out_put;
			drm_atomic_set_fb_for_plane(pstate, NULL);
		}
	}

	if (conn) {
		conn_state = drm_atomic_get_connector_state(state, conn);
		if (IS_ERR(conn_state)) {
			ret = PTR_ERR(conn_state);
			goto out_put;
		}
		if (has_lp_modes) {
			bool cur_is_lp = hwc_panel_mode_is_lp(panel, &crtc_state->mode);

			if (want_lp) {
				const struct drm_display_mode *lp_mode;

				if (!cur_is_lp && crtc_state->mode.hdisplay) {
					drm_mode_copy(&hdev->saved_normal_mode,
						      &crtc_state->mode);
					hdev->has_saved_normal_mode = true;
				}
				lp_mode = hwc_find_panel_lp_mode(panel,
					hdev->has_saved_normal_mode ?
					&hdev->saved_normal_mode : &crtc_state->mode);
				if (lp_mode && !drm_mode_equal(lp_mode, &crtc_state->mode)) {
					ret = drm_atomic_set_mode_for_crtc(crtc_state, lp_mode);
					if (ret)
						goto out_put;
				}
			} else if (cur_is_lp || (active && !crtc_state->enable)) {
				const struct drm_display_mode *target = NULL;

				if (hdev->has_saved_normal_mode)
					target = &hdev->saved_normal_mode;
				else
					target = hwc_match_mode(conn, &crtc_state->mode,
								0, 0, 0, false);
				if (target && !drm_mode_equal(target, &crtc_state->mode)) {
					ret = drm_atomic_set_mode_for_crtc(crtc_state, target);
					if (ret)
						goto out_put;
				}
			}
		} else if (active && !crtc_state->enable) {
			const struct drm_display_mode *pref = &crtc_state->mode;
			struct drm_display_mode *m;

#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DP)
			if (conn->connector_type == DRM_MODE_CONNECTOR_DisplayPort) {
				struct dp_device *dp = container_of(conn, struct dp_device,
								    connector);

				if (dp->cur_mode.hdisplay && dp->cur_mode.vdisplay)
					pref = &dp->cur_mode;
			}
#endif
			m = hwc_match_mode(conn, pref, 0, 0, 0, false);

			if (m) {
				ret = drm_atomic_set_mode_for_crtc(crtc_state, m);
				if (ret)
					goto out_put;
			}
		} else if (!active &&
			   conn->connector_type == DRM_MODE_CONNECTOR_DisplayPort) {
			ret = drm_atomic_set_mode_for_crtc(crtc_state, NULL);
			if (ret)
				goto out_put;
		}
		if (active || !crtc_state->enable ||
		    conn->connector_type == DRM_MODE_CONNECTOR_DisplayPort) {
			ret = drm_atomic_set_crtc_for_connector(conn_state,
								active ? crtc : NULL);
			if (ret)
				goto out_put;
		}

		if (supports_doze && !has_lp_modes) {
			exynos_conn_state = to_exynos_connector_state(conn_state);
			exynos_conn_state->exynos_mode.is_lp_mode = want_lp;
		}
	}

	ret = drm_atomic_commit(state);
	if (!ret) {
		mutex_lock(&hdev->lock);
		hdev->pwr_mode = pwr_mode;
		hwc_sync_vblank_ref(hdev);
		mutex_unlock(&hdev->lock);
	}
out_put:
	drm_atomic_state_put(state);
	if (ret == -EDEADLK) {
		drm_modeset_backoff(&ctx);
		goto retry;
	}
out_fini:
	drm_modeset_drop_locks(&ctx);
	drm_modeset_acquire_fini(&ctx);
	return ret;
}

static int hwc_set_power_mode_val(struct exynos_fb_hwc_dev *hdev, u32 pwr_mode)
{
	struct drm_connector *conn = hwc_find_connector(hdev->decon, -1);
	struct exynos_panel *panel = (conn && conn->connector_type == DRM_MODE_CONNECTOR_DSI) ?
				     connector_to_exynos_panel(conn) : NULL;
	u32 cur_pwr;
	int ret;

	if (pwr_mode >= DPU30_PWR_MAX)
		return -EINVAL;

	/*
	 * Flush queued async commits without holding submit_lock: the
	 * worker may busy-wait on hw_done and every WIN_CONFIG/power
	 * ioctl would pile up behind it. New work can only be queued
	 * under submit_lock, so once pending_commits reaches zero
	 * under the lock, no new work can appear until we unlock.
	 */
	if (hdev->commit_worker && atomic_read(&hdev->pending_commits))
		kthread_flush_worker(hdev->commit_worker);

	mutex_lock(&hdev->submit_lock);
	while (hdev->commit_worker && atomic_read(&hdev->pending_commits)) {
		mutex_unlock(&hdev->submit_lock);
		kthread_flush_worker(hdev->commit_worker);
		mutex_lock(&hdev->submit_lock);
	}

	if (hwc_panel_supports_doze(panel)) {
		mutex_lock(&hdev->lock);
		cur_pwr = hdev->pwr_mode;
		mutex_unlock(&hdev->lock);

		if (pwr_mode == DPU30_PWR_DOZE_SUSPEND &&
		    cur_pwr != DPU30_PWR_DOZE &&
		    cur_pwr != DPU30_PWR_DOZE_SUSPEND) {
			ret = hwc_commit_power_mode(hdev, DPU30_PWR_DOZE);
			if (ret)
				pr_warn_ratelimited("exynos-fb-hwc: intermediate doze step failed (%d), continuing to target power mode\n",
						    ret);
		} else if (cur_pwr == DPU30_PWR_DOZE_SUSPEND &&
			   (pwr_mode == DPU30_PWR_OFF ||
			    (pwr_mode == DPU30_PWR_NORMAL && panel->desc->num_lp_modes))) {
			ret = hwc_commit_power_mode(hdev, DPU30_PWR_DOZE);
			if (ret)
				pr_warn_ratelimited("exynos-fb-hwc: intermediate doze step failed (%d), continuing to target power mode\n",
						    ret);
		}
	}

	ret = hwc_commit_power_mode(hdev, pwr_mode);
	mutex_unlock(&hdev->submit_lock);
	return ret;
}

static int hwc_set_power_mode(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	u32 pwr_mode;

	if (copy_from_user(&pwr_mode, (void __user *)arg, sizeof(pwr_mode)))
		return -EFAULT;

	return hwc_set_power_mode_val(hdev, pwr_mode);
}

int exynos_drm_fb_hwc_blank(int blank, struct fb_info *info)
{
	struct exynos_fb_hwc_dev *hdev = hwc_find_dev(info);
	u32 pwr_mode;

	if (!hdev || !hdev->decon)
		return 0;

	pwr_mode = (blank == FB_BLANK_UNBLANK) ? DPU30_PWR_NORMAL : DPU30_PWR_OFF;
	return hwc_set_power_mode_val(hdev, pwr_mode);
}
EXPORT_SYMBOL_GPL(exynos_drm_fb_hwc_blank);

static struct drm_framebuffer *hwc_create_colormap_fb(struct drm_device *drm_dev,
						    u32 w, u32 h)
{
	struct exynos_drm_gem *exynos_gem;
	struct drm_gem_object *objs[4] = { NULL };
	struct drm_mode_fb_cmd2 cmd = { 0 };
	struct drm_framebuffer *fb;

	w = max_t(u32, w, 1);
	h = max_t(u32, h, 1);

	exynos_gem = exynos_drm_gem_alloc(drm_dev, PAGE_SIZE,
					  EXYNOS_DRM_GEM_FLAG_COLORMAP);
	if (IS_ERR(exynos_gem))
		return ERR_CAST(exynos_gem);

	objs[0] = &exynos_gem->base;
	cmd.width = w;
	cmd.height = h;
	cmd.pixel_format = DRM_FORMAT_BGRA8888;
	cmd.pitches[0] = w * 4;
	cmd.modifier[0] = DRM_FORMAT_MOD_SAMSUNG_COLORMAP;
	cmd.flags = DRM_MODE_FB_MODIFIERS;

	fb = exynos_drm_framebuffer_init(drm_dev, &cmd, objs, 1);
	if (IS_ERR(fb))
		drm_gem_object_put(objs[0]);

	return fb;
}

static void hwc_fill_yuv_offsets(const struct dpu30_fmt_desc *fdesc,
				 const struct dpu30_frame *src,
				 struct drm_mode_fb_cmd2 *cmd)
{
	u32 f_w = max_t(u32, src->f_w, src->w);
	u32 f_h = max_t(u32, src->f_h, src->h);

	if (fdesc->sbwc_blk) {
		if (fdesc->sbwc_lossy) {
			u32 stride = fdesc->is_10bpc ?
				SBWCL_10B_STRIDE(f_w, fdesc->sbwc_ratio) :
				SBWCL_8B_STRIDE(f_w, fdesc->sbwc_ratio);

			cmd->pitches[0] = stride;
			cmd->pitches[1] = stride;
			if (fdesc->num_buffers == 1)
				cmd->offsets[1] = Y_SIZE_SBWCL(f_w, f_h,
					fdesc->sbwc_ratio, fdesc->is_10bpc);
		} else {
			u32 stride = PL_STRIDE_SIZE_SBWC(f_w, fdesc->is_10bpc);

			cmd->pitches[0] = stride;
			cmd->pitches[1] = stride;
			if (fdesc->num_buffers == 1)
				cmd->offsets[1] = Y_SIZE_SBWC(f_w, f_h,
							      fdesc->is_10bpc);
		}
		return;
	}

	if (fdesc->is_nv12n) {
		cmd->pitches[0] = ALIGN(f_w, 16);
		cmd->pitches[1] = ALIGN(f_w, 16);
		cmd->offsets[1] = NV12N_Y_SIZE(f_w, f_h);
		return;
	}

	if (fdesc->is_p010_packed) {
		cmd->pitches[0] = f_w * 2;
		cmd->pitches[1] = f_w * 2;
		cmd->offsets[1] = f_w * f_h * 2;
		return;
	}

	if (fdesc->is_10bpc) {
		cmd->pitches[0] = f_w * 2;
		cmd->pitches[1] = f_w * 2;
	} else {
		cmd->pitches[0] = f_w;
		cmd->pitches[1] = f_w;
	}

	if (fdesc->num_buffers == 1 && fdesc->num_planes == 2)
		cmd->offsets[1] = f_w * f_h * (fdesc->is_10bpc ? 2 : 1);
}

static u64 hwc_build_modifier(const struct dpu30_win_config *cfg,
			      const struct dpu30_fmt_desc *fdesc)
{
	u64 mod = DRM_FORMAT_MOD_LINEAR;

	if (fdesc->sbwc_blk) {
		mod = DRM_FORMAT_MOD_SAMSUNG_SBWC(fdesc->sbwc_blk,
						  fdesc->sbwc_lossy);
	} else if (cfg->compression) {
		mod = DRM_FORMAT_MOD_ARM_AFBC(0);
		if (cfg->dpp_parm.comp_src == DPU30_COMP_SRC_GPU)
			mod |= AFBC_FORMAT_MOD_SOURCE_GPU;
		else if (cfg->dpp_parm.comp_src == DPU30_COMP_SRC_G2D)
			mod |= AFBC_FORMAT_MOD_SOURCE_G2D;
	} else if (cfg->votf_en) {
		mod = DRM_FORMAT_MOD_SAMSUNG_VOTF(cfg->votf_buf_idx);
	}

	if (cfg->protection)
		mod |= DRM_FORMAT_MOD_PROTECTION;

	return mod;
}

static struct drm_framebuffer *hwc_create_fb_from_cfg(struct drm_device *drm_dev,
						      const struct dpu30_win_config *cfg,
						      int override_fd0)
{
	const struct dpu30_fmt_desc *fdesc;
	struct drm_gem_object *objs[4] = { NULL };
	struct drm_mode_fb_cmd2 cmd = { 0 };
	struct drm_framebuffer *fb;
	int i, fd_cnt;
	u64 mod;

	if (cfg->format >= DPU30_FMT_MAX)
		return ERR_PTR(-EINVAL);

	fdesc = &dpu30_fmt_map[cfg->format];
	if (!fdesc->drm_fmt)
		return ERR_PTR(-EINVAL);

	fd_cnt = fdesc->num_buffers;
	for (i = 0; i < fd_cnt; i++) {
		int fd = (i == 0 && override_fd0 >= 0) ? override_fd0 : cfg->fd_idma[i];
		struct dma_buf *dmabuf;

		if (fd < 0) {
			fb = ERR_PTR(-EINVAL);
			goto err_put_objs;
		}
		dmabuf = dma_buf_get(fd);
		if (IS_ERR(dmabuf)) {
			fb = ERR_CAST(dmabuf);
			goto err_put_objs;
		}
		objs[i] = exynos_drm_gem_prime_import(drm_dev, dmabuf);
		dma_buf_put(dmabuf);
		if (IS_ERR(objs[i])) {
			fb = ERR_CAST(objs[i]);
			objs[i] = NULL;
			goto err_put_objs;
		}
	}

	if (fdesc->num_planes == 2 && fd_cnt == 1) {
		objs[1] = objs[0];
		drm_gem_object_get(objs[1]);
	}

	cmd.width = max_t(u32, cfg->src.f_w, cfg->src.w);
	cmd.height = max_t(u32, cfg->src.f_h, cfg->src.h);
	cmd.pixel_format = fdesc->drm_fmt;
	cmd.flags = DRM_MODE_FB_MODIFIERS;
	mod = hwc_build_modifier(cfg, fdesc);

	for (i = 0; i < fdesc->num_planes; i++)
		cmd.modifier[i] = mod;

	if (fdesc->num_planes == 1)
		cmd.pitches[0] = cmd.width * (fdesc->bpp >> 3);
	else
		hwc_fill_yuv_offsets(fdesc, &cfg->src, &cmd);

	fb = exynos_drm_framebuffer_init(drm_dev, &cmd, objs, fdesc->num_planes);
	if (!IS_ERR(fb))
		return fb;

err_put_objs:
	for (i = 0; i < ARRAY_SIZE(objs); i++) {
		if (objs[i])
			drm_gem_object_put(objs[i]);
	}
	return fb;
}

static bool hwc_is_buffer_state(u32 state)
{
	return state == DPU30_WIN_STATE_BUFFER ||
	       state == DPU30_WIN_STATE_CURSOR ||
	       state == DPU30_WIN_STATE_FINGERPRINT;
}

static struct drm_plane *hwc_find_free_plane(struct decon_device *decon,
					     u32 preferred_ch,
					     unsigned long *used_mask)
{
	int i;

	if (preferred_ch < MAX_DPP_CNT) {
		for (i = 0; i < decon->dpp_cnt && i < DPU30_MAX_DECON_WIN; i++) {
			struct dpp_device *dpp = decon->dpp[i];

			if (dpp && dpp->id == preferred_ch &&
			    !test_and_set_bit(i, used_mask))
				return &dpp->plane.base;
		}
	}

	for (i = 0; i < decon->dpp_cnt && i < DPU30_MAX_DECON_WIN; i++) {
		struct dpp_device *dpp = decon->dpp[i];

		if (!dpp)
			continue;
		if (!test_and_set_bit(i, used_mask))
			return &dpp->plane.base;
	}

	return NULL;
}

static u32 hwc_map_csc_standard(u32 std)
{
	switch (std) {
	case DPU30_CSC_BT_709:
	case DPU30_CSC_BT709_C:
		return EXYNOS_STANDARD_BT709;
	case DPU30_CSC_BT_2020:
	case DPU30_CSC_BT2020_C:
		return EXYNOS_STANDARD_BT2020;
	case DPU30_CSC_DCI_P3:
	case DPU30_CSC_DCI_P3_C:
		return EXYNOS_STANDARD_DCI_P3;
	case DPU30_CSC_BT_601_625:
		return EXYNOS_STANDARD_BT601_625;
	case DPU30_CSC_BT_601_625_UNADJUSTED:
		return EXYNOS_STANDARD_BT601_625_UNADJUSTED;
	case DPU30_CSC_BT_601:
	case DPU30_CSC_BT_601_525:
		return EXYNOS_STANDARD_BT601_525;
	case DPU30_CSC_BT_601_525_UNADJUSTED:
		return EXYNOS_STANDARD_BT601_525_UNADJUSTED;
	case DPU30_CSC_BT_2020_CONSTANT_LUMINANCE:
		return EXYNOS_STANDARD_BT2020_CONSTANT_LUMINANCE;
	case DPU30_CSC_BT_470M:
		return EXYNOS_STANDARD_BT470M;
	case DPU30_CSC_FILM:
		return EXYNOS_STANDARD_FILM;
	case DPU30_CSC_ADOBE_RGB:
		return EXYNOS_STANDARD_ADOBE_RGB;
	default:
		return EXYNOS_STANDARD_UNSPECIFIED;
	}
}

static u32 hwc_map_csc_range(u32 rng)
{
	switch (rng) {
	case DPU30_CSC_RANGE_LIMITED:
		return EXYNOS_RANGE_LIMITED;
	case DPU30_CSC_RANGE_FULL:
		return EXYNOS_RANGE_FULL;
	case DPU30_CSC_RANGE_EXTENDED:
		return EXYNOS_RANGE_EXTENDED;
	default:
		return EXYNOS_RANGE_UNSPECIFIED;
	}
}

static int hwc_apply_plane_state(struct drm_atomic_state *state,
				 struct drm_crtc *crtc,
				 struct drm_plane *plane,
				 struct drm_framebuffer *fb,
				 struct dma_fence *acq_fence,
				 const struct dpu30_win_config *cfg,
				 u32 zpos,
				 bool is_color)
{
	struct drm_plane_state *ps;
	struct exynos_drm_plane_state *eps;
	u32 eq = cfg->dpp_parm.eq_mode;
	u32 std = (eq >> DPU30_CSC_STANDARD_SHIFT) & DPU30_CSC_STANDARD_MASK;
	u32 rng = (eq >> DPU30_CSC_RANGE_SHIFT) & DPU30_CSC_RANGE_MASK;
	u32 xfer = (eq >> DPU30_CSC_TRANSFER_SHIFT) & DPU30_CSC_TRANSFER_MASK;
	int ret;

	ps = drm_atomic_get_plane_state(state, plane);
	if (IS_ERR(ps))
		return PTR_ERR(ps);

	ret = drm_atomic_set_crtc_for_plane(ps, crtc);
	if (ret)
		return ret;

	drm_atomic_set_fb_for_plane(ps, fb);
	ps->zpos = zpos;
	ps->crtc_x = cfg->dst.x;
	ps->crtc_y = cfg->dst.y;
	ps->crtc_w = cfg->dst.w;
	ps->crtc_h = cfg->dst.h;

	ps->pixel_blend_mode = (cfg->blending < DPU30_BLENDING_MAX) ?
		dpu30_blend_map[cfg->blending] : DRM_MODE_BLEND_PREMULTI;
	if (cfg->plane_alpha < 0 || cfg->plane_alpha >= 255)
		ps->alpha = DRM_BLEND_ALPHA_OPAQUE;
	else
		ps->alpha = (cfg->plane_alpha << 8) | cfg->plane_alpha;

	if (cfg->plane_alpha == 0 && ps->pixel_blend_mode == DRM_MODE_BLEND_PIXEL_NONE)
		ps->pixel_blend_mode = DRM_MODE_BLEND_PREMULTI;

	if (is_color) {
		ps->src_x = 0;
		ps->src_y = 0;
		ps->src_w = max_t(u32, cfg->dst.w, 1) << 16;
		ps->src_h = max_t(u32, cfg->dst.h, 1) << 16;
		ps->rotation = DRM_MODE_ROTATE_0;
	} else {
		ps->src_x = cfg->src.x << 16;
		ps->src_y = cfg->src.y << 16;
		ps->src_w = cfg->src.w << 16;
		ps->src_h = cfg->src.h << 16;

		ps->rotation = (cfg->dpp_parm.rot < ARRAY_SIZE(dpu30_rot_map)) ?
			dpu30_rot_map[cfg->dpp_parm.rot] : DRM_MODE_ROTATE_0;

		if (acq_fence) {
			if (ps->fence)
				dma_fence_put(ps->fence);
			ps->fence = dma_fence_get(acq_fence);
		}
	}

	eps = to_exynos_plane_state(ps);
	eps->colormap = is_color ? (cfg->color | 0xFF000000U) : 0;
	eps->standard = hwc_map_csc_standard(std);
	eps->range = hwc_map_csc_range(rng);
	eps->transfer = xfer;
	if (!eps->transfer && cfg->dpp_parm.hdr_std) {
		if (cfg->dpp_parm.hdr_std == DPU30_HDR_ST2084)
			eps->transfer = EXYNOS_TRANSFER_ST2084;
		else if (cfg->dpp_parm.hdr_std == DPU30_HDR_HLG)
			eps->transfer = EXYNOS_TRANSFER_HLG;
		else if (cfg->dpp_parm.hdr_std >= DPU30_TRANSFER_LINEAR &&
			 cfg->dpp_parm.hdr_std <= DPU30_TRANSFER_GAMMA2_8)
			eps->transfer = cfg->dpp_parm.hdr_std - 2;
	}
	eps->hdr_fd = (!is_color && cfg->fd_hdr >= 0) ? cfg->fd_hdr : -1;

	return 0;
}

static struct drm_display_mode *hwc_match_mode(struct drm_connector *conn,
					       const struct drm_display_mode *cur,
					       u32 req_w, u32 req_h, u32 req_fps,
					       bool prefer_phs)
{
	struct drm_display_mode *m, *best = NULL;
	u32 target_w = req_w ? req_w : cur->hdisplay;
	u32 target_h = req_h ? req_h : cur->vdisplay;
	u32 target_fps = req_fps ? req_fps : drm_mode_vrefresh(cur);

	mutex_lock(&conn->dev->mode_config.mutex);
	list_for_each_entry(m, &conn->modes, head) {
		bool is_phs = (m->vscan > 1) || !!strstr(m->name, "phs");

		if (!target_w || !target_h) {
			if (!best || (m->type & DRM_MODE_TYPE_PREFERRED))
				best = m;
			continue;
		}
		if (m->hdisplay != target_w || m->vdisplay != target_h)
			continue;
		if (drm_mode_vrefresh(m) == target_fps) {
			if (prefer_phs == is_phs) {
				best = m;
				break;
			}
			if (!best || drm_mode_vrefresh(best) != target_fps)
				best = m;
		}
		if (!best)
			best = m;
	}
	mutex_unlock(&conn->dev->mode_config.mutex);

	return best;
}

struct hwc_fence_fds {
	struct sync_file *retire;
	struct sync_file *writeback;
};

static int hwc_reserve_fence_fd(int *fd)
{
	int ret = get_unused_fd_flags(O_CLOEXEC);

	if (ret < 0)
		return ret;
	*fd = ret;
	return 0;
}

static int hwc_reserve_retire_fds(struct dpu30_win_config_data *data,
				  struct hwc_fence_fds *fences,
				  struct dma_fence *fence, bool release)
{
	int i, ret;

	fences->retire = sync_file_create(fence);
	if (!fences->retire)
		return -ENOMEM;

	ret = hwc_reserve_fence_fd(&data->retire_fence);
	if (ret || !release)
		return ret;

	for (i = 0; i < DPU30_MAX_DECON_WIN; i++) {
		if (!hwc_is_buffer_state(data->config[i].state) &&
		    data->config[i].state != DPU30_WIN_STATE_COLOR)
			continue;
		ret = hwc_reserve_fence_fd(&data->config[i].rel_fence);
		if (ret)
			return ret;
	}
	return 0;
}

static void hwc_finish_fence_fd(int *fd, struct sync_file *sf, bool install)
{
	if (*fd < 0)
		return;
	if (install && !sf) {
		/* Never install a file we do not have; leaking a slot is
		 * recoverable, dereferencing NULL is not.
		 */
		put_unused_fd(*fd);
		*fd = -1;
	} else if (install) {
		fd_install(*fd, get_file(sf->file));
	} else {
		put_unused_fd(*fd);
		*fd = -1;
	}
}

static void hwc_finish_fence_fds(struct dpu30_win_config_data *data,
				 struct hwc_fence_fds *fences, bool install)
{
	int i;

	hwc_finish_fence_fd(&data->retire_fence, fences->retire, install);
	for (i = 0; i < DPU30_MAX_DECON_WIN; i++)
		hwc_finish_fence_fd(&data->config[i].rel_fence, fences->retire, install);
	hwc_finish_fence_fd(&data->config[DPU30_MAX_DECON_WIN + 1].rel_fence,
			    fences->writeback, install);
	if (fences->retire)
		fput(fences->retire->file);
	if (fences->writeback)
		fput(fences->writeback->file);
	*fences = (struct hwc_fence_fds) { };
}

static int hwc_setup_writeback(struct exynos_fb_hwc_dev *hdev,
			       struct drm_atomic_state *state,
			       struct dpu30_win_config_data *data,
			       struct sync_file **wb_file_out)
{
	struct decon_device *decon = hdev->decon;
	struct dpu30_win_config *wb_cfg = &data->config[DPU30_MAX_DECON_WIN + 1];
	struct drm_connector *wb_conn_base;
	struct drm_writeback_connector *wb_conn;
	struct drm_connector_state *wb_conn_state;
	struct exynos_drm_writeback_state *exynos_wb_state;
	struct drm_framebuffer *wb_fb;
	struct dma_fence *out_fence;
	int ret;

	if (wb_cfg->state != DPU30_WIN_STATE_BUFFER)
		return 0;

	wb_conn_base = hwc_find_connector(decon, DRM_MODE_CONNECTOR_WRITEBACK);
	if (!wb_conn_base)
		return -ENODEV;

	wb_fb = hwc_create_fb_from_cfg(decon->drm_dev, wb_cfg, data->fd_odma);
	if (IS_ERR(wb_fb))
		return PTR_ERR(wb_fb);

	wb_conn_state = drm_atomic_get_connector_state(state, wb_conn_base);
	if (IS_ERR(wb_conn_state)) {
		ret = PTR_ERR(wb_conn_state);
		goto err_put_fb;
	}

	ret = drm_atomic_set_crtc_for_connector(wb_conn_state, &decon->crtc->base);
	if (ret)
		goto err_put_fb;

	if (!wb_conn_state->writeback_job) {
		wb_conn_state->writeback_job =
			kzalloc(sizeof(*wb_conn_state->writeback_job), GFP_KERNEL);
		if (!wb_conn_state->writeback_job) {
			drm_framebuffer_put(wb_fb);
			return -ENOMEM;
		}
		wb_conn_state->writeback_job->connector =
			drm_connector_to_writeback(wb_conn_base);
	}
	drm_framebuffer_assign(&wb_conn_state->writeback_job->fb, wb_fb);
	drm_framebuffer_put(wb_fb);

	exynos_wb_state = to_exynos_wb_state(wb_conn_state);
	exynos_wb_state->type = decon->config.out_type == DECON_OUT_WB ?
		EXYNOS_WB_SWB : EXYNOS_WB_CWB;

	wb_conn = conn_to_wb_conn(wb_conn_base);
	out_fence = drm_writeback_get_out_fence(wb_conn);
	if (!out_fence)
		return -ENOMEM;

	wb_conn_state->writeback_job->out_fence = out_fence;
	*wb_file_out = sync_file_create(out_fence);
	return *wb_file_out ? 0 : -ENOMEM;

err_put_fb:
	drm_framebuffer_put(wb_fb);
	return ret;
}

static int hwc_finish_off_state_config(struct dpu30_win_config_data *data,
				      struct hwc_fence_fds *fences,
				      bool has_active_win, bool has_wb)
{
	struct dpu30_win_config *wb_cfg = &data->config[DPU30_MAX_DECON_WIN + 1];
	struct dma_fence *f;
	int ret = 0;

	/*
	 * Always hand back a retire fence, even for modeset-only or
	 * empty configurations. Userspace treats retire_fence == -1
	 * after a successful ioctl as a failed present (fbdev HWC
	 * historically always received a signalled fence here).
	 */
	f = hwc_create_fence(0, 0, true);
	if (!f)
		return -ENOMEM;

	ret = hwc_reserve_retire_fds(data, fences, f, has_active_win);
	if (!ret && has_wb) {
		fences->writeback = sync_file_create(f);
		if (fences->writeback)
			ret = hwc_reserve_fence_fd(&wb_cfg->rel_fence);
		else
			ret = -ENOMEM;
	}
	dma_fence_put(f);
	return ret;
}

struct hwc_prepared_win {
	struct drm_plane *plane;
	struct drm_framebuffer *fb;
	struct dma_fence *acq_fence;
	struct dpu30_win_config cfg;
	bool is_color;
};

struct hwc_async_commit {
	struct kthread_work work;
	struct exynos_fb_hwc_dev *hdev;
	struct hwc_prepared_win wins[DPU30_MAX_DECON_WIN];
	struct dma_fence *out_fence;
	unsigned long used_dpp_mask;
	struct drm_clip_rect partial_clip;
	bool has_partial;
	bool fp_mask;
	bool modeset_only;
};

static void hwc_release_prepared_wins(struct hwc_prepared_win *wins)
{
	int i;

	for (i = 0; i < DPU30_MAX_DECON_WIN; i++) {
		if (wins[i].fb) {
			drm_framebuffer_put(wins[i].fb);
			wins[i].fb = NULL;
		}
		if (wins[i].acq_fence) {
			dma_fence_put(wins[i].acq_fence);
			wins[i].acq_fence = NULL;
		}
		wins[i].plane = NULL;
	}
}

static int hwc_submit_prepared_commit(struct exynos_fb_hwc_dev *hdev,
				      const struct hwc_prepared_win *wins,
				      unsigned long used_dpp_mask,
				      const struct drm_clip_rect *partial_clip,
				      bool has_partial,
				      struct dpu30_win_config_data *wb_data,
				      u32 req_w, u32 req_h, u32 req_fps,
				      bool fp_mask, bool need_modeset,
				      bool prefer_phs, bool modeset_only,
				      struct dma_fence *out_fence,
				      struct sync_file **wb_file_out,
				      bool allow_busy_wait)
{
	struct decon_device *decon = hdev->decon;
	struct drm_device *drm_dev = decon->drm_dev;
	struct drm_crtc *crtc = &decon->crtc->base;
	struct drm_connector *conn = hwc_find_connector(decon, -1);
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state;
	struct drm_crtc_state *crtc_state;
	struct exynos_drm_crtc_state *exynos_crtc_state;
	struct sync_file *wb_file = NULL;
	int busy_retries = 0;
	int i, ret;

	drm_modeset_acquire_init(&ctx, 0);
retry:
	state = drm_atomic_state_alloc(drm_dev);
	if (!state) {
		ret = -ENOMEM;
		goto out_fini;
	}
	state->acquire_ctx = &ctx;

	crtc_state = drm_atomic_get_crtc_state(state, crtc);
	if (IS_ERR(crtc_state)) {
		ret = PTR_ERR(crtc_state);
		goto out_put_state;
	}
	exynos_crtc_state = to_exynos_crtc_state(crtc_state);

	if (!crtc_state->active && decon->config.out_type != DECON_OUT_WB) {
		ret = -ENODEV;
		goto out_put_state;
	}

	if (conn) {
		struct exynos_panel *panel =
			(conn->connector_type == DRM_MODE_CONNECTOR_DSI) ?
			connector_to_exynos_panel(conn) : NULL;
		bool in_lp = hwc_panel_mode_is_lp(panel, &crtc_state->mode);
		bool do_modeset = !in_lp && (need_modeset ||
			(req_fps && req_fps != drm_mode_vrefresh(&crtc_state->mode)));
		bool need_conn_state = do_modeset;
#if IS_ENABLED(CONFIG_SUPPORT_MASK_LAYER) || IS_ENABLED(CONFIG_USDM_PANEL_MASK_LAYER)
		if (conn->connector_type == DRM_MODE_CONNECTOR_DSI && conn->state &&
		    to_exynos_connector_state(conn->state)->fingerprint_mask != fp_mask)
			need_conn_state = true;
#endif
		if (need_conn_state) {
			struct drm_connector_state *conn_state =
				drm_atomic_get_connector_state(state, conn);

			if (IS_ERR(conn_state)) {
				ret = PTR_ERR(conn_state);
				goto out_put_state;
			}
#if IS_ENABLED(CONFIG_SUPPORT_MASK_LAYER) || IS_ENABLED(CONFIG_USDM_PANEL_MASK_LAYER)
			if (conn->connector_type == DRM_MODE_CONNECTOR_DSI)
				to_exynos_connector_state(conn_state)->fingerprint_mask = fp_mask;
#endif
			if (do_modeset) {
				struct drm_display_mode *m =
					hwc_match_mode(conn, &crtc_state->mode,
						       req_w, req_h, req_fps, prefer_phs);

				if (m && !drm_mode_equal(m, &crtc_state->mode)) {
					ret = drm_atomic_set_mode_for_crtc(crtc_state, m);
					if (ret)
						goto out_put_state;
					if (conn_state->crtc != crtc) {
						ret = drm_atomic_set_crtc_for_connector(conn_state, crtc);
						if (ret)
							goto out_put_state;
					}
				}
			}
		}
	}

	for (i = 0; i < DPU30_MAX_DECON_WIN; i++) {
		if (!wins[i].plane || !wins[i].fb)
			continue;

		ret = hwc_apply_plane_state(state, crtc, wins[i].plane,
					    wins[i].fb, wins[i].acq_fence,
					    &wins[i].cfg, i, wins[i].is_color);
		if (ret) {
			pr_err_ratelimited("exynos-fb-hwc: win%d apply failed (%d) acq=%d\n",
					   i, ret, wins[i].cfg.acq_fence);
			goto out_put_state;
		}
	}

	if (!modeset_only) {
		for (i = 0; i < decon->dpp_cnt && i < DPU30_MAX_DECON_WIN; i++) {
			struct dpp_device *dpp = decon->dpp[i];
			struct drm_plane_state *ps;

			if (!dpp || test_bit(i, &used_dpp_mask))
				continue;
			if (!dpp->plane.base.state || dpp->plane.base.state->crtc != crtc)
				continue;

			ps = drm_atomic_get_plane_state(state, &dpp->plane.base);
			if (IS_ERR(ps)) {
				ret = PTR_ERR(ps);
				goto out_put_state;
			}
			ret = drm_atomic_set_crtc_for_plane(ps, NULL);
			if (ret)
				goto out_put_state;
			drm_atomic_set_fb_for_plane(ps, NULL);
		}
	}

	drm_property_blob_put(exynos_crtc_state->partial);
	exynos_crtc_state->partial = NULL;
	if (has_partial) {
		struct drm_property_blob *blob =
			drm_property_create_blob(drm_dev, sizeof(*partial_clip),
						 partial_clip);

		if (IS_ERR(blob)) {
			ret = PTR_ERR(blob);
			goto out_put_state;
		}
		exynos_crtc_state->partial = blob;
	}

	if (wb_data) {
		ret = hwc_setup_writeback(hdev, state, wb_data, &wb_file);
		if (ret) {
			pr_err_ratelimited("exynos-fb-hwc: writeback setup failed (%d)\n", ret);
			goto out_put_state;
		}
	}

	exynos_crtc_state->hwc_retire_fence = dma_fence_get(out_fence);

	ret = drm_atomic_nonblocking_commit(state);
	if (ret) {
		if (ret != -EBUSY || (allow_busy_wait && busy_retries >= 15))
			pr_err_ratelimited("exynos-fb-hwc: atomic commit failed (%d) modeset=%d\n",
					   ret, drm_atomic_crtc_needs_modeset(crtc_state));
		goto out_put_state;
	}

	if (wb_file_out) {
		*wb_file_out = wb_file;
		wb_file = NULL;
	}

out_put_state:
	drm_atomic_state_put(state);
	if (wb_file) {
		fput(wb_file->file);
		wb_file = NULL;
	}
	if (ret == -EDEADLK) {
		drm_modeset_backoff(&ctx);
		goto retry;
	}
	if (ret == -EBUSY && allow_busy_wait && busy_retries++ < 15) {
		struct drm_crtc_commit *commit;

		drm_modeset_drop_locks(&ctx);
		spin_lock(&crtc->commit_lock);
		commit = list_first_entry_or_null(&crtc->commit_list,
						  struct drm_crtc_commit,
						  commit_entry);
		if (commit)
			drm_crtc_commit_get(commit);
		spin_unlock(&crtc->commit_lock);

		if (commit) {
			wait_for_completion_timeout(&commit->hw_done,
						    msecs_to_jiffies(100));
			drm_crtc_commit_put(commit);
		} else {
			usleep_range(1000, 2000);
		}
		goto retry;
	}
out_fini:
	drm_modeset_drop_locks(&ctx);
	drm_modeset_acquire_fini(&ctx);
	return ret;
}

static void hwc_async_commit_fn(struct kthread_work *work)
{
	struct hwc_async_commit *ac =
		container_of(work, struct hwc_async_commit, work);
	struct exynos_fb_hwc_dev *hdev = ac->hdev;
	int ret;

	ret = hwc_submit_prepared_commit(hdev, ac->wins, ac->used_dpp_mask,
					 &ac->partial_clip, ac->has_partial,
					 NULL, 0, 0, 0, ac->fp_mask,
					 false, false, ac->modeset_only,
					 ac->out_fence, NULL, true);
	if (!ret)
		hdev->fp_mask = ac->fp_mask;
	else
		dma_fence_signal(ac->out_fence);

	hwc_release_prepared_wins(ac->wins);
	dma_fence_put(ac->out_fence);
	kfree(ac);
	atomic_dec(&hdev->pending_commits);
}

static bool hwc_queue_async_commit(struct exynos_fb_hwc_dev *hdev,
				   struct hwc_prepared_win *wins,
				   unsigned long used_dpp_mask,
				   const struct drm_clip_rect *partial_clip,
				   bool has_partial, bool fp_mask,
				   bool modeset_only, bool has_active_win,
				   struct dma_fence *out_fence,
				   struct dpu30_win_config_data *data)
{
	struct hwc_async_commit *ac;
	int pending;

	ac = kzalloc(sizeof(*ac), GFP_KERNEL);
	if (!ac)
		return false;

	kthread_init_work(&ac->work, hwc_async_commit_fn);
	ac->hdev = hdev;
	memcpy(ac->wins, wins, sizeof(ac->wins));
	memset(wins, 0, sizeof(ac->wins));
	ac->out_fence = out_fence;
	ac->used_dpp_mask = used_dpp_mask;
	ac->partial_clip = *partial_clip;
	ac->has_partial = has_partial;
	ac->fp_mask = fp_mask;
	ac->modeset_only = modeset_only;

	if (has_active_win) {
		hdev->presented_once = true;
		hdev->has_pending_mode = false;
	}
	hdev->vsync_applied_time = ktime_get();

	pending = atomic_inc_return(&hdev->pending_commits);
	data->extra.remained_frames = pending;
	kthread_queue_work(hdev->commit_worker, &ac->work);
	return true;
}

static int hwc_commit_win_config(struct exynos_fb_hwc_dev *hdev,
				 struct dpu30_win_config_data *data,
				 struct hwc_fence_fds *fences,
				 struct dma_fence **mask_fence_out)
{
	struct decon_device *decon = hdev->decon;
	struct drm_device *drm_dev = decon->drm_dev;
	struct drm_crtc *crtc = &decon->crtc->base;
	struct hwc_prepared_win wins[DPU30_MAX_DECON_WIN] = { };
	struct drm_clip_rect partial_clip = { };
	struct dpu30_win_config *wb_cfg = &data->config[DPU30_MAX_DECON_WIN + 1];
	struct dma_fence *out_fence = NULL;
	struct dma_fence *mask_fence = NULL;
	unsigned long used_dpp_mask = 0;
	u32 req_w = 0, req_h = 0, req_fps = data->fps;
	u32 cur_fps;
	bool fp_mask = false;
	bool need_modeset = false;
	bool fps_changed;
	bool prefer_phs = false;
	bool modeset_only = false;
	bool has_active_win = false;
	bool has_partial = false;
	bool has_wb = wb_cfg->state == DPU30_WIN_STATE_BUFFER;
	bool has_hdr_fd = false;
	bool mask_changed;
	bool can_defer;
	bool was_queued = false;
	int i, ret;

	for (i = 0; i <= DPU30_WIN_UPDATE_IDX; i++) {
		const struct dpu30_win_config *cfg = &data->config[i];

		if (cfg->state == DPU30_WIN_STATE_MRESOL) {
			req_w = cfg->dst.w ? cfg->dst.w : cfg->dst.f_w;
			req_h = cfg->dst.h ? cfg->dst.h : cfg->dst.f_h;
			if (cfg->plane_alpha > 0 && !req_fps)
				req_fps = cfg->plane_alpha;
			need_modeset = true;
		} else if (cfg->state >= DPU30_WIN_STATE_VRR_NORMALMODE &&
			   cfg->state <= DPU30_WIN_STATE_VRR_PASSIVEMODE) {
			if (cfg->dst.f_w && cfg->dst.f_h) {
				req_w = cfg->dst.f_w;
				req_h = cfg->dst.f_h;
			}
			if (cfg->plane_alpha > 0 && !req_fps)
				req_fps = cfg->plane_alpha;
			if (cfg->state == DPU30_WIN_STATE_VRR_PASSIVEMODE)
				prefer_phs = true;
			need_modeset = true;
		} else if (cfg->state == DPU30_WIN_STATE_FINGERPRINT) {
			fp_mask = true;
		}
	}

	for (i = 0; i < DPU30_MAX_DECON_WIN; i++) {
		const struct dpu30_win_config *cfg = &data->config[i];

		if (cfg->dst.w && cfg->dst.h &&
		    (cfg->state == DPU30_WIN_STATE_COLOR ||
		     (hwc_is_buffer_state(cfg->state) &&
		      cfg->src.w && cfg->src.h)))
			has_active_win = true;

		if (hwc_is_buffer_state(cfg->state) &&
		    cfg->dst.w && cfg->dst.h && cfg->src.w && cfg->src.h) {
			u32 ch = cfg->channel;

			if (cfg->fd_hdr >= 0)
				has_hdr_fd = true;

			if (ch < MAX_DPP_CNT && get_dpp_drvdata(ch)) {
				int idx;

				for (idx = 0; idx < decon->dpp_cnt; idx++) {
					if (decon->dpp[idx] && decon->dpp[idx]->id == ch) {
						set_bit(idx, &used_dpp_mask);
						break;
					}
				}
			}
		}
	}

	if (!has_active_win && !hdev->presented_once &&
	    decon->config.out_type != DECON_OUT_WB) {
		if (need_modeset || req_fps) {
			hdev->pending_req_w = req_w;
			hdev->pending_req_h = req_h;
			hdev->pending_req_fps = req_fps;
			hdev->pending_prefer_phs = prefer_phs;
			hdev->has_pending_mode = true;
		}
		return hwc_finish_off_state_config(data, fences, has_active_win, has_wb);
	}

	if (!(need_modeset || req_fps) && hdev->has_pending_mode) {
		req_w = hdev->pending_req_w;
		req_h = hdev->pending_req_h;
		req_fps = hdev->pending_req_fps;
		prefer_phs = hdev->pending_prefer_phs;
		need_modeset = true;
	}

	if (data->config[DPU30_WIN_UPDATE_IDX].state == DPU30_WIN_STATE_UPDATE) {
		const struct dpu30_frame *dst = &data->config[DPU30_WIN_UPDATE_IDX].dst;

		partial_clip.x1 = dst->x;
		partial_clip.y1 = dst->y;
		partial_clip.x2 = dst->x + dst->w;
		partial_clip.y2 = dst->y + dst->h;
		has_partial = true;
	}

	for (i = 0; i < DPU30_MAX_DECON_WIN; i++) {
		const struct dpu30_win_config *cfg = &data->config[i];
		struct drm_plane *plane = NULL;
		struct drm_framebuffer *fb = NULL;
		struct dma_fence *acq_fence = NULL;
		bool is_color = false;

		if (!cfg->dst.w || !cfg->dst.h)
			continue;

		if (hwc_is_buffer_state(cfg->state)) {
			if (!cfg->src.w || !cfg->src.h)
				continue;
			if (cfg->channel < MAX_DPP_CNT && get_dpp_drvdata(cfg->channel))
				plane = &get_dpp_drvdata(cfg->channel)->plane.base;
			if (!plane)
				continue;

			fb = hwc_create_fb_from_cfg(drm_dev, cfg, -1);
			if (IS_ERR(fb)) {
				ret = PTR_ERR(fb);
				pr_err_ratelimited("exynos-fb-hwc: win%d fb failed (%d) fmt=%u ch=%u fd=%d\n",
						   i, ret, cfg->format, cfg->channel, cfg->fd_idma[0]);
				goto out_release_wins;
			}
			if (cfg->acq_fence >= 0) {
				acq_fence = sync_file_get_fence(cfg->acq_fence);
				if (!acq_fence) {
					drm_framebuffer_put(fb);
					ret = -EINVAL;
					goto out_release_wins;
				}
			}
		} else if (cfg->state == DPU30_WIN_STATE_COLOR) {
			is_color = true;
			plane = hwc_find_free_plane(decon, cfg->channel, &used_dpp_mask);
			if (!plane)
				continue;

			fb = hwc_create_colormap_fb(drm_dev, cfg->dst.w, cfg->dst.h);
			if (IS_ERR(fb)) {
				ret = PTR_ERR(fb);
				pr_err_ratelimited("exynos-fb-hwc: win%d color fb failed (%d)\n",
						   i, ret);
				goto out_release_wins;
			}
		} else {
			continue;
		}

		wins[i].plane = plane;
		wins[i].fb = fb;
		wins[i].acq_fence = acq_fence;
		wins[i].cfg = *cfg;
		wins[i].is_color = is_color;
	}

	out_fence = hwc_create_fence(crtc->base.id,
				     ++hdev->vsync_config_id, false);
	if (!out_fence) {
		ret = -ENOMEM;
		goto out_release_wins;
	}
	/* Reserve the retire fence unconditionally: modeset-only frames
	 * (e.g. first config after screen-on with a refresh-rate change)
	 * still need a valid retire fence for userspace.
	 */
	ret = hwc_reserve_retire_fds(data, fences, out_fence, true);
	if (ret)
		goto out_put_fence;
	if (has_wb) {
		ret = hwc_reserve_fence_fd(&wb_cfg->rel_fence);
		if (ret)
			goto out_put_fence;
	}

	cur_fps = crtc->state ? drm_mode_vrefresh(&crtc->state->mode) : 0;
	fps_changed = req_fps && req_fps != cur_fps;
	mask_changed = (IS_ENABLED(CONFIG_SUPPORT_MASK_LAYER) ||
			IS_ENABLED(CONFIG_USDM_PANEL_MASK_LAYER)) &&
		       sec_get_feat_support_mask_layer_fast() && decon->id == 0 &&
		       (decon->config.out_type & DECON_OUT_DSI) &&
		       hdev->fp_mask != fp_mask;
	if (mask_changed)
		mask_fence = dma_fence_get(out_fence);

	modeset_only = !has_active_win && (need_modeset || fps_changed);

	can_defer = hdev->commit_worker && !need_modeset && !fps_changed &&
		    !has_wb && !has_hdr_fd;

	if (hdev->commit_worker) {
		int pending = atomic_read(&hdev->pending_commits);

		if ((!can_defer && pending > 0) ||
		    pending >= HWC_MAX_PENDING_COMMITS)
			kthread_flush_worker(hdev->commit_worker);
	}

	if (can_defer && atomic_read(&hdev->pending_commits) > 0) {
		if (hwc_queue_async_commit(hdev, wins, used_dpp_mask,
					   &partial_clip, has_partial,
					   fp_mask, modeset_only,
					   has_active_win, out_fence, data))
			goto queued;
		kthread_flush_worker(hdev->commit_worker);
	}

	ret = hwc_submit_prepared_commit(hdev, wins, used_dpp_mask,
					 &partial_clip, has_partial,
					 has_wb ? data : NULL,
					 req_w, req_h, req_fps,
					 fp_mask, need_modeset, prefer_phs,
					 modeset_only, out_fence, &fences->writeback,
					 !can_defer);

	if (ret == -EBUSY && can_defer) {
		if (hwc_queue_async_commit(hdev, wins, used_dpp_mask,
					   &partial_clip, has_partial,
					   fp_mask, modeset_only,
					   has_active_win, out_fence, data))
			goto queued;

		ret = hwc_submit_prepared_commit(hdev, wins, used_dpp_mask,
						 &partial_clip, has_partial,
						 NULL, req_w, req_h, req_fps,
						 fp_mask, need_modeset, prefer_phs,
						 modeset_only, out_fence, NULL,
						 true);
	}

	if (ret == -ENODEV) {
		hwc_finish_fence_fds(data, fences, false);
		ret = hwc_finish_off_state_config(data, fences, has_active_win, has_wb);
		goto out_put_fence;
	}
	if (ret)
		goto out_put_fence;

	if (has_active_win) {
		hdev->presented_once = true;
		hdev->has_pending_mode = false;
	}

	data->extra.remained_frames = atomic_read(&hdev->pending_commits);
	hdev->vsync_applied_time = ktime_get();
	goto wait_mask;

queued:
	out_fence = NULL;
	ret = 0;
	was_queued = true;
wait_mask:
	if (mask_fence) {
		/*
		 * Record the mask as applied only for synchronous commits.
		 * For queued commits the worker updates fp_mask after its
		 * submit succeeds; recording it here would desync state
		 * if the queued commit later fails.
		 */
		if (!was_queued && !ret)
			hdev->fp_mask = fp_mask;
		/*
		 * Hand the fence to the caller, which waits for it after
		 * dropping submit_lock. Waiting here would stall every
		 * WIN_CONFIG and power-mode ioctl for the whole panel
		 * mask transition.
		 */
		if (mask_fence_out) {
			*mask_fence_out = mask_fence;
			mask_fence = NULL;
		} else if (!dma_fence_wait_timeout(mask_fence, true,
						   msecs_to_jiffies(HWC_MASK_WAIT_TIMEOUT_MS))) {
			pr_warn_ratelimited("exynos-fb-hwc: fingerprint mask update timed out\n");
		}
	}
out_put_fence:
	dma_fence_put(mask_fence);
	if (out_fence)
		dma_fence_put(out_fence);
out_release_wins:
	hwc_release_prepared_wins(wins);
	return ret;
}

static int hwc_handle_win_config(struct exynos_fb_hwc_dev *hdev, unsigned long arg,
				 bool is_old)
{
	struct dpu30_win_config_data *data;
	struct hwc_fence_fds fences = { };
	struct dma_fence *mask_fence = NULL;
	size_t user_sz = is_old ? sizeof(struct dpu30_win_config_data_old) :
				  sizeof(struct dpu30_win_config_data);
	int i, ret;

	data = kzalloc(sizeof(*data), GFP_KERNEL);
	if (!data)
		return -ENOMEM;

	if (copy_from_user(data, (void __user *)arg, user_sz)) {
		kfree(data);
		return -EFAULT;
	}

	data->retire_fence = -1;
	for (i = 0; i < DPU30_MAX_DECON_WIN + 2; i++)
		data->config[i].rel_fence = -1;

	mutex_lock(&hdev->submit_lock);
	ret = hwc_commit_win_config(hdev, data, &fences, &mask_fence);
	mutex_unlock(&hdev->submit_lock);

	/*
	 * Copy the fd numbers back first, then install the reserved
	 * fds. Userspace cannot use the numbers before the ioctl
	 * returns, and on copy failure the reserved slots are simply
	 * released without ever being installed.
	 */
	if (!ret && copy_to_user((void __user *)arg, data, user_sz))
		ret = -EFAULT;
	hwc_finish_fence_fds(data, &fences, !ret);

	if (mask_fence) {
		if (!dma_fence_wait_timeout(mask_fence, true,
					    msecs_to_jiffies(HWC_MASK_WAIT_TIMEOUT_MS)))
			pr_warn_ratelimited("exynos-fb-hwc: fingerprint mask update timed out\n");
		dma_fence_put(mask_fence);
	}

	kfree(data);
	return ret;
}

static int hwc_handle_crc(struct exynos_fb_hwc_dev *hdev, unsigned int cmd,
			  unsigned long arg)
{
	struct exynos_drm_crtc *exynos_crtc = hdev->decon->crtc;

	if (cmd == S3CFB_GET_CRC_DATA) {
		u32 crc[3] = { 0 };

		if (exynos_crtc->ops && exynos_crtc->ops->get_crc_data)
			exynos_crtc->ops->get_crc_data(exynos_crtc);
		if (copy_to_user((void __user *)arg, &crc[0], sizeof(crc[0])))
			return -EFAULT;
	}

	return 0;
}

static int hwc_handle_dpu_dump(struct exynos_fb_hwc_dev *hdev)
{
	struct exynos_drm_crtc *exynos_crtc = hdev->decon->crtc;

	if (exynos_crtc->ops && exynos_crtc->ops->dump_register)
		exynos_crtc->ops->dump_register(exynos_crtc);

	return 0;
}

static int hwc_get_aclk(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	u32 aclk = 667000;

	if (hdev->decon->res.aclk && !IS_ERR(hdev->decon->res.aclk))
		aclk = clk_get_rate(hdev->decon->res.aclk) / 1000;

	if (copy_to_user((void __user *)arg, &aclk, sizeof(aclk)))
		return -EFAULT;

	return 0;
}

static int hwc_set_cursor_pos(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dpu30_user_window pos;

	if (copy_from_user(&pos, (void __user *)arg, sizeof(pos)))
		return -EFAULT;

	hdev->cursor_x = pos.x;
	hdev->cursor_y = pos.y;
	hdev->cursor_pos_set = true;
	return 0;
}

static int hwc_get_vsync_timeline(struct exynos_fb_hwc_dev *hdev, unsigned long arg)
{
	struct dpu30_vsync_applied_time_data data;

	memset(&data, 0, sizeof(data));
	if (copy_from_user(&data, (void __user *)arg, sizeof(data)))
		return -EFAULT;

	data.config = hdev->vsync_config_id;
	data.time = ktime_to_ns(hdev->vsync_applied_time);

	if (copy_to_user((void __user *)arg, &data, sizeof(data)))
		return -EFAULT;

	return 0;
}

int exynos_drm_fb_hwc_ioctl(struct fb_info *info, unsigned int cmd,
			    unsigned long arg)
{
	struct exynos_fb_hwc_dev *hdev = hwc_find_dev(info);
	int ret = 0;

	if (!hdev || !hdev->decon)
		return -ENOTTY;

	switch (cmd) {
	case FBIO_WAITFORVSYNC:
		ret = hwc_wait_for_vsync(hdev, arg);
		break;
	case S3CFB_SET_VSYNC_INT:
		ret = hwc_set_vsync_int(hdev, arg);
		break;
	case S3CFB_WIN_CONFIG:
		ret = hwc_handle_win_config(hdev, arg, false);
		break;
	case S3CFB_WIN_CONFIG_OLD:
		ret = hwc_handle_win_config(hdev, arg, true);
		break;
	case S3CFB_POWER_MODE:
		ret = hwc_set_power_mode(hdev, arg);
		break;
	case EXYNOS_DISP_INFO:
		ret = hwc_get_disp_info(hdev, arg);
		break;
	case EXYNOS_DISP_RESTRICTIONS:
		ret = hwc_get_disp_restrictions(arg);
		break;
	case EXYNOS_GET_DPP_CNT:
		ret = hwc_get_dpp_cnt(hdev, arg);
		break;
	case EXYNOS_GET_DPP_RESTRICTION:
		ret = hwc_get_dpp_restriction(arg);
		break;
	case S3CFB_GET_HDR_CAPABILITIES_NUM:
		ret = hwc_get_hdr_capa_num(hdev, arg);
		break;
	case S3CFB_GET_HDR_CAPABILITIES:
		ret = hwc_get_hdr_capa(hdev, arg);
		break;
	case EXYNOS_GET_COLOR_MODE_NUM:
		ret = hwc_get_color_mode_num(arg);
		break;
	case EXYNOS_GET_COLOR_MODE:
		ret = hwc_get_color_mode(arg);
		break;
	case EXYNOS_SET_COLOR_MODE:
		ret = hwc_set_color_mode(hdev, arg);
		break;
	case EXYNOS_GET_RENDER_INTENTS_NUM:
		ret = hwc_get_render_intents_num(arg);
		break;
	case EXYNOS_GET_RENDER_INTENT:
		ret = hwc_get_render_intent(arg);
		break;
	case EXYNOS_SET_COLOR_MODE_WITH_RENDER_INTENT:
		ret = hwc_set_color_mode_with_intent(hdev, arg);
		break;
	case EXYNOS_SET_COLOR_TRANSFORM:
		ret = 0;
		break;
	case EXYNOS_GET_READBACK_ATTRIBUTE:
		ret = hwc_get_readback_attr(arg);
		break;
	case EXYNOS_GET_DISPLAY_MODE_NUM:
		ret = hwc_get_display_mode_num(hdev, arg);
		break;
	case EXYNOS_GET_DISPLAY_MODE:
		ret = hwc_get_display_mode(hdev, arg);
		break;
	case EXYNOS_GET_DISPLAY_CURRENT_MODE:
		ret = hwc_get_display_current_mode(hdev, arg);
		break;
	case EXYNOS_GET_EDID:
		ret = hwc_get_edid(hdev, arg);
		break;
	case EXYNOS_GET_VSYNC_CHANGE_TIMELINE:
		ret = hwc_get_vsync_timeline(hdev, arg);
		break;
	case EXYNOS_DPU_DUMP:
		ret = hwc_handle_dpu_dump(hdev);
		break;
	case EXYNOS_DPU_GET_ACLK:
		ret = hwc_get_aclk(hdev, arg);
		break;
	case S3CFB_START_CRC:
	case S3CFB_SEL_CRC_BITS:
	case S3CFB_GET_CRC_DATA:
		ret = hwc_handle_crc(hdev, cmd, arg);
		break;
	case DECON_WIN_CURSOR_POS:
		ret = hwc_set_cursor_pos(hdev, arg);
		break;
	case S3CFB_DECON_SELF_REFRESH:
	case EXYNOS_SET_REPEATER_BUF:
		ret = 0;
		break;
	case EXYNOS_GET_DISPLAYPORT_CONFIG:
#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DP)
		ret = hwc_get_dp_config(hdev, arg);
#else
		ret = -ENODEV;
#endif
		break;
	case EXYNOS_SET_DISPLAYPORT_CONFIG:
#if IS_ENABLED(CONFIG_DRM_SAMSUNG_DP)
		ret = hwc_set_dp_config(hdev, arg);
#else
		ret = -ENODEV;
#endif
		break;
	default:
		pr_warn_ratelimited("exynos-fb-hwc: unknown ioctl cmd=0x%08x nr=%u sz=%u\n",
				    cmd, _IOC_NR(cmd), _IOC_SIZE(cmd));
		return -ENOTTY;
	}

	if (ret && ret != -ERESTARTSYS && ret != -EINTR &&
	    !(cmd == EXYNOS_GET_DISPLAYPORT_CONFIG && ret == -E2BIG))
		pr_err_ratelimited("exynos-fb-hwc: decon%u ioctl cmd=0x%08x nr=%u failed (%d)\n",
				   hdev->decon->id, cmd, _IOC_NR(cmd), ret);

	return ret;
}
EXPORT_SYMBOL_GPL(exynos_drm_fb_hwc_ioctl);

int exynos_drm_fb_hwc_compat_ioctl(struct fb_info *info, unsigned int cmd,
				   unsigned long arg)
{
	return exynos_drm_fb_hwc_ioctl(info, cmd, arg);
}
EXPORT_SYMBOL_GPL(exynos_drm_fb_hwc_compat_ioctl);

int exynos_drm_fb_hwc_release(struct fb_info *info, int user)
{
	struct exynos_fb_hwc_dev *hdev = hwc_find_dev(info);

	if (!hdev)
		return 0;

	mutex_lock(&hdev->lock);
	hdev->vsync_requested = false;
	hwc_sync_vblank_ref(hdev);
	mutex_unlock(&hdev->lock);

	return 0;
}
EXPORT_SYMBOL_GPL(exynos_drm_fb_hwc_release);

static int hwc_aux_fb_blank(int blank, struct fb_info *info)
{
	struct exynos_fb_hwc_dev *hdev = hwc_find_dev(info);

	if (hdev && hdev->decon && (hdev->decon->config.out_type & DECON_OUT_DP))
		return exynos_drm_fb_hwc_blank(blank, info);

	return 0;
}

static struct fb_ops hwc_aux_fb_ops = {
	.owner = THIS_MODULE,
	.fb_blank = hwc_aux_fb_blank,
	.fb_ioctl = exynos_drm_fb_hwc_ioctl,
	.fb_compat_ioctl = exynos_drm_fb_hwc_compat_ioctl,
	.fb_release = exynos_drm_fb_hwc_release,
};

static struct fb_info *hwc_register_aux_fb(struct decon_device *decon,
					     struct fb_info *fb0)
{
	struct fb_info *fbi;
	const struct drm_display_mode *m;
	u32 w = fb0 ? fb0->var.xres : 0;
	u32 h = fb0 ? fb0->var.yres : 0;

	fbi = framebuffer_alloc(0, decon->dev);
	if (!fbi)
		return NULL;

	if (decon->crtc && decon->crtc->base.state) {
		m = &decon->crtc->base.state->mode;
		if (m->hdisplay && m->vdisplay) {
			w = m->hdisplay;
			h = m->vdisplay;
		}
	}

	snprintf(fbi->fix.id, sizeof(fbi->fix.id), "exynos_decon%u", decon->id);
	fbi->fix.type = FB_TYPE_PACKED_PIXELS;
	fbi->fix.visual = FB_VISUAL_TRUECOLOR;
	fbi->var.xres = w;
	fbi->var.yres = h;
	fbi->var.xres_virtual = w;
	fbi->var.yres_virtual = h;
	fbi->var.bits_per_pixel = 32;
	fbi->fbops = &hwc_aux_fb_ops;
	fbi->flags = FBINFO_DEFAULT;

	if (register_framebuffer(fbi) < 0) {
		framebuffer_release(fbi);
		return NULL;
	}

	return fbi;
}

static void hwc_set_rt_prio(struct task_struct *task)
{
	struct sched_param param = { .sched_priority = 20 };

	if (task)
		sched_setscheduler_nocheck(task, SCHED_FIFO, &param);
}

int exynos_drm_fb_hwc_init(struct drm_device *drm_dev, struct fb_info *fb0)
{
	struct exynos_fb_hwc_ctx *ctx;
	int i;

	if (!fb0)
		return 0;

	mutex_lock(&hwc_global_lock);
	if (hwc_global_ctx) {
		mutex_unlock(&hwc_global_lock);
		return 0;
	}

	ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
	if (!ctx) {
		mutex_unlock(&hwc_global_lock);
		return -ENOMEM;
	}
	ctx->drm_dev = drm_dev;

	for (i = 0; i < MAX_DECON_CNT; i++) {
		struct decon_device *decon = get_decon_drvdata(i);
		struct exynos_fb_hwc_dev *hdev;

		if (!decon || !decon->crtc)
			continue;

		hdev = kzalloc(sizeof(*hdev), GFP_KERNEL);
		if (!hdev)
			continue;

		hdev->ctx = ctx;
		hdev->decon = decon;
		hdev->pwr_mode = DPU30_PWR_OFF;
		mutex_init(&hdev->lock);
		mutex_init(&hdev->submit_lock);
		init_waitqueue_head(&hdev->vsync_wait);
		atomic_set(&hdev->pending_commits, 0);
		hdev->commit_worker = kthread_create_worker(0, "decon%d-hwc", i);
		if (IS_ERR(hdev->commit_worker))
			hdev->commit_worker = NULL;
		else
			hwc_set_rt_prio(hdev->commit_worker->task);

		if (!device_create_file(decon->dev, &dev_attr_vsync))
			hdev->sysfs_on_decon = true;

		if (i == 0) {
			hdev->fbi = fb0;
			hdev->own_fbi = false;
			if (hdev->sysfs_on_decon)
				device_create_file(decon->dev, &dev_attr_psr_info);
			if (drm_dev->dev &&
			    !device_create_file(drm_dev->dev, &dev_attr_vsync)) {
				hdev->sysfs_on_drm = true;
				device_create_file(drm_dev->dev, &dev_attr_psr_info);
			}

			hdev->vsync_thread = kthread_run(hwc_vsync_thread_fn,
							 hdev, "decon0-vsync");
			if (IS_ERR(hdev->vsync_thread))
				hdev->vsync_thread = NULL;
			else
				hwc_set_rt_prio(hdev->vsync_thread);

			pr_info("exynos-fb-hwc: attached decon0 -> %s (sysfs decon=%d drm=%d)\n",
				fb0 ? dev_name(fb0->dev) : "none",
				hdev->sysfs_on_decon, hdev->sysfs_on_drm);
		} else {
			hdev->fbi = hwc_register_aux_fb(decon, fb0);
			hdev->own_fbi = true;
			if (decon->config.out_type & DECON_OUT_DP) {
				hdev->vsync_thread = kthread_run(hwc_vsync_thread_fn,
								 hdev, "decon%d-vsync", i);
				if (IS_ERR(hdev->vsync_thread))
					hdev->vsync_thread = NULL;
				else
					hwc_set_rt_prio(hdev->vsync_thread);
			}
			pr_info("exynos-fb-hwc: registered aux decon%d -> %s\n",
				i, hdev->fbi ? dev_name(hdev->fbi->dev) : "failed");
		}

		ctx->devs[i] = hdev;
	}

	hwc_global_ctx = ctx;
	mutex_unlock(&hwc_global_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(exynos_drm_fb_hwc_init);

void exynos_drm_fb_hwc_fini(struct drm_device *drm_dev)
{
	struct exynos_fb_hwc_ctx *ctx;
	int i;

	mutex_lock(&hwc_global_lock);
	ctx = hwc_global_ctx;
	hwc_global_ctx = NULL;
	mutex_unlock(&hwc_global_lock);

	if (!ctx)
		return;

	for (i = 0; i < MAX_DECON_CNT; i++) {
		struct exynos_fb_hwc_dev *hdev = ctx->devs[i];

		if (!hdev)
			continue;

		if (hdev->commit_worker) {
			kthread_destroy_worker(hdev->commit_worker);
			hdev->commit_worker = NULL;
		}
		if (hdev->vsync_thread) {
			kthread_stop(hdev->vsync_thread);
			hdev->vsync_thread = NULL;
		}
		if (hdev->sysfs_on_decon && hdev->decon && hdev->decon->dev) {
			if (hdev->decon->id == 0)
				device_remove_file(hdev->decon->dev, &dev_attr_psr_info);
			device_remove_file(hdev->decon->dev, &dev_attr_vsync);
		}
		if (hdev->sysfs_on_drm && ctx->drm_dev && ctx->drm_dev->dev) {
			device_remove_file(ctx->drm_dev->dev, &dev_attr_psr_info);
			device_remove_file(ctx->drm_dev->dev, &dev_attr_vsync);
		}

		mutex_lock(&hdev->lock);
		hdev->vsync_requested = false;
		if (hdev->decon && hdev->decon->crtc)
			hwc_sync_vblank_ref(hdev);
		mutex_unlock(&hdev->lock);

		if (hdev->own_fbi && hdev->fbi) {
			unregister_framebuffer(hdev->fbi);
			framebuffer_release(hdev->fbi);
		}
		kfree(hdev);
	}

	kfree(ctx);
}
EXPORT_SYMBOL_GPL(exynos_drm_fb_hwc_fini);
