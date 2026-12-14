// SPDX-License-Identifier: GPL-2.0-only
/* exynos_drm_freq_hop.c
 *
 * Copyright (C) 2021 Samsung Electronics Co.Ltd
 * Authors:
 *	Hwangjae Lee <hj-yo.lee@samsung.com>
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 *
 */

#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/mutex.h>
#include <linux/pm_runtime.h>
#include <linux/sched.h>
#include <linux/err.h>
#include <linux/atomic.h>
#include <uapi/linux/sched/types.h>

#include <dpu_trace.h>

#include <exynos_drm_crtc.h>
#include <exynos_drm_decon.h>
#include <exynos_drm_freq_hop.h>
#include <exynos_drm_dsim.h>

#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
#include "../panel/panel-samsung-drv.h"
#endif

static inline bool is_freq_hop_enabled(const struct dsim_device *dsim)
{
	if (!dsim)
		return false;

	if (!dsim->freq_hop || !dsim->freq_hop->enabled)
		return false;

	return true;
}

static int dsim_set_freq_hop(struct dsim_device *dsim,
		const struct dsim_freq_hop *freq, bool en)
{
	struct stdphy_pms *pms;

	if (dsim->state != DSIM_STATE_HSCLKEN) {
		pr_info("dsim power is off state(0x%x)\n", dsim->state);
		return -EINVAL;
	}

	pms = &dsim->config.dphy_pms;
	dsim_reg_set_dphy_freq_hopping(dsim->id, pms->p, freq->target_m,
			freq->target_k,	en);

	return 0;
}

#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
int dpu_request_freq_hop(struct dsim_device *dsim, struct device_node *ddi,
		       u32 freq_khz)
{
	struct dsim_freq_hop *hop = dsim->freq_hop;
	struct device_node *entry;
	u32 hs_clk = freq_khz / 1000;
	u32 rate, pmsk[4], skip_frames = 0;
	int i, ret;

	if (!hop || !ddi || !freq_khz || freq_khz % 1000)
		return -EINVAL;

	for (i = 0; (entry = of_parse_phandle(ddi, "dynamic_mipi_tbl", i)); i++) {
		ret = of_property_read_u32(entry, "hs-clk", &rate);
		if (!ret && rate == hs_clk) {
			ret = of_property_read_u32_array(entry, "pmsk", pmsk,
							  ARRAY_SIZE(pmsk));
			of_node_put(entry);
			if (ret)
				return ret;
			break;
		}
		of_node_put(entry);
	}
	if (!entry)
		return -ENOENT;

	of_property_read_u32(ddi, "dynamic_mipi_skip_frame", &skip_frames);
	mutex_lock(&hop->lock);
	hop->request_hs_clk = hs_clk;
	hop->request_p = pmsk[0];
	hop->request_m = pmsk[1];
	hop->request_s = pmsk[2];
	hop->request_k = pmsk[3];
	hop->skip_frames = skip_frames;
	mutex_unlock(&hop->lock);

	return 0;
}
EXPORT_SYMBOL_GPL(dpu_request_freq_hop);

static int dpu_set_panel_ffc(struct dsim_device *dsim, bool enable)
{
	const struct exynos_panel_funcs *funcs;
	struct exynos_panel *ctx;

	if (!dsim->panel_bridge || !dsim->dsi_device ||
	    !of_device_is_compatible(dsim->dsi_device->dev.of_node,
				     "samsung,mcd-panel-samsung-drv"))
		return -ENODEV;

	ctx = bridge_to_exynos_panel(dsim->panel_bridge);
	funcs = ctx->desc->exynos_panel_func;
	if (!funcs || !funcs->set_ffc)
		return -EOPNOTSUPP;

	return funcs->set_ffc(ctx, enable);
}

static void dpu_restore_panel_ffc(struct dsim_device *dsim)
{
	int ret = dpu_set_panel_ffc(dsim, true);

	dsim->freq_hop->ffc_pending = ret != 0;
	if (ret && ret != -EAGAIN)
		dev_warn_ratelimited(dsim->dev, "Dynamic MIPI: FFC restore failed: %d\n", ret);
}

static void dpu_set_panel_freq_hop(struct decon_device *decon,
				  struct dsim_device *dsim, bool enable)
{
	struct dsim_freq_hop *hop = dsim->freq_hop;
	struct stdphy_pms *pms = &dsim->config.dphy_pms;
	int ret;

	if (enable) {
		if (dsim->state != DSIM_STATE_HSCLKEN)
			return;

		if (hop->ffc_pending) {
			dpu_restore_panel_ffc(dsim);
			return;
		}

		if (dsim->clk_param.hs_clk == hop->target_hs_clk)
			return;

		ret = dpu_set_panel_ffc(dsim, false);
		if (ret) {
			if (ret != -EAGAIN && ret != -ENODEV && ret != -EOPNOTSUPP)
				dpu_restore_panel_ffc(dsim);
			return;
		}

#if defined(CONFIG_EXYNOS_PLL_SLEEP)
		decon_reg_set_pll_wakeup(decon->id, true);
		decon_reg_set_pll_sleep(decon->id, false);
#endif
		hop->ffc_pending = true;
		hop->in_progress = !dsim_set_freq_hop(dsim, hop, true);
		if (!hop->in_progress) {
#if defined(CONFIG_EXYNOS_PLL_SLEEP)
			decon_reg_set_pll_sleep(decon->id, true);
#endif
			dpu_restore_panel_ffc(dsim);
		}
		return;
	}

	if (!hop->in_progress)
		return;

	hop->in_progress = false;
	if (!dsim_set_freq_hop(dsim, hop, false) &&
	    dsim_reg_freq_hop_applied(dsim->id, hop->target_m, hop->target_k)) {
		pms->m = hop->target_m;
		pms->k = hop->target_k;
		hop->applied_hs_clk = hop->target_hs_clk;
		WRITE_ONCE(dsim->clk_param.hs_clk, hop->applied_hs_clk);
	} else {
		dev_warn_ratelimited(dsim->dev, "Dynamic MIPI: PLL missed %u MHz request\n",
				     hop->target_hs_clk);
	}

	dpu_restore_panel_ffc(dsim);
#if defined(CONFIG_EXYNOS_PLL_SLEEP)
	decon_reg_set_pll_sleep(decon->id, true);
#endif
}
#endif

void dpu_update_freq_hop(struct exynos_drm_crtc *exynos_crtc)
{
	struct decon_device *decon = exynos_crtc->ctx;
	struct dsim_device *dsim = decon_get_dsim(decon);
	struct dsim_freq_hop *freq_hop;

	if (!is_freq_hop_enabled(dsim))
		return;

	freq_hop = dsim->freq_hop;
	mutex_lock(&freq_hop->lock);
#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
	freq_hop->target_hs_clk = 0;
	freq_hop->target_is_rf = freq_hop->request_hs_clk != 0;
	if (freq_hop->target_is_rf) {
		const struct drm_crtc_state *state = exynos_crtc->base.state;
		const struct exynos_drm_crtc_state *exynos_state = to_exynos_crtc_state(state);
		const struct stdphy_pms *pms = &dsim->config.dphy_pms;

		if (state->no_vblank || !state->plane_mask || exynos_state->modeset_only ||
		    exynos_state->skip_frameupdate ||
		    READ_ONCE(decon->frame_done_count) - freq_hop->start_frame <
			freq_hop->skip_frames ||
		    pms->p != freq_hop->request_p || pms->s != freq_hop->request_s)
			goto unlock;

		freq_hop->target_hs_clk = freq_hop->request_hs_clk;
	}
#endif
	freq_hop->target_m = freq_hop->request_m;
	freq_hop->target_k = freq_hop->request_k;

#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
unlock:
#endif
	mutex_unlock(&freq_hop->lock);
}

void dpu_set_freq_hop(struct exynos_drm_crtc *exynos_crtc, bool en)
{
	struct stdphy_pms *pms;
	struct decon_device *decon = exynos_crtc->ctx;
	struct dsim_device *dsim = decon_get_dsim(decon);
	struct dsim_freq_hop *freq_hop;
	u32 target_m, target_k;

	if (!is_freq_hop_enabled(dsim))
		return;

	freq_hop = dsim->freq_hop;
#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
	if (freq_hop->target_is_rf) {
		if (freq_hop->target_hs_clk)
			dpu_set_panel_freq_hop(decon, dsim, en);
		return;
	}
#endif
	target_m = freq_hop->target_m;
	target_k = freq_hop->target_k;

	pms = &dsim->config.dphy_pms;
	if ((pms->m != target_m) || (pms->k != target_k)) {
		if (en) {
#if defined(CONFIG_EXYNOS_PLL_SLEEP)
			/* wakeup PLL if sleeping... */
			decon_reg_set_pll_wakeup(decon->id, true);
			decon_reg_set_pll_sleep(decon->id, false);
#endif
			dsim_set_freq_hop(dsim, freq_hop, true);
		} else {
			pms->m = freq_hop->target_m;
			pms->k = freq_hop->target_k;
			pr_info("%s: en(%d), pmsk[%d %d %d %d]\n", __func__,
					en, pms->p, pms->m, pms->s, pms->k);
			dsim_set_freq_hop(dsim, freq_hop, false);
#if defined(CONFIG_EXYNOS_PLL_SLEEP)
			decon_reg_set_pll_sleep(decon->id, true);
#endif
		}
	}
}

struct dpu_freq_hop_ops dpu_freq_hop_control = {
	.set_freq_hop	 = dpu_set_freq_hop,
	.update_freq_hop = dpu_update_freq_hop,
};

#if defined(CONFIG_DEBUG_FS)
static int dpu_debug_freq_hop_show(struct seq_file *s, void *unused)
{
	struct decon_device *decon = s->private;
	struct dsim_device *dsim = decon_get_dsim(decon);
	struct dsim_freq_hop *freq_hop;

	if (!is_freq_hop_enabled(dsim))
		return 0;

	freq_hop = dsim->freq_hop;
	mutex_lock(&freq_hop->lock);
	seq_printf(s, "m(%u) k(%u)\n", freq_hop->request_m, freq_hop->request_k);
	mutex_unlock(&freq_hop->lock);

	return 0;
}

static int dpu_debug_freq_hop_open(struct inode *inode, struct file *file)
{
	return single_open(file, dpu_debug_freq_hop_show, inode->i_private);
}

static ssize_t dpu_debug_freq_hop_write(struct file *file,
		const char __user *buf, size_t count, loff_t *f_ops)
{
	struct decon_device *decon = get_decon_drvdata(0);
	struct dsim_device *dsim = decon_get_dsim(decon);
	struct dsim_freq_hop *freq_hop;
	char *buf_data;
	int ret;

	if (!is_freq_hop_enabled(dsim))
		return count;

	if (!count)
		return count;

	buf_data = kmalloc(count, GFP_KERNEL);
	if (buf_data == NULL)
		return count;

	memset(buf_data, 0, count);

	ret = copy_from_user(buf_data, buf, count);
	if (ret < 0)
		goto out;

	freq_hop = dsim->freq_hop;
	mutex_lock(&freq_hop->lock);
#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
	if (freq_hop->request_hs_clk) {
		mutex_unlock(&freq_hop->lock);
		kfree(buf_data);
		return -EBUSY;
	}
#endif
	ret = sscanf(buf_data, "%u %u", &freq_hop->request_m, &freq_hop->request_k);
	mutex_unlock(&freq_hop->lock);
	if (ret < 0)
		goto out;

out:
	kfree(buf_data);
	return count;
}

static const struct file_operations dpu_freq_hop_fops = {
	.open = dpu_debug_freq_hop_open,
	.write = dpu_debug_freq_hop_write,
	.read = seq_read,
	.llseek = seq_lseek,
	.release = seq_release,
};
#endif

void dpu_freq_hop_debugfs(struct exynos_drm_crtc *exynos_crtc)
{
#if defined(CONFIG_DEBUG_FS)
	struct dentry *debug_request_mk;
	struct decon_device *decon = exynos_crtc->ctx;
	struct drm_crtc *crtc = &exynos_crtc->base;

	debug_request_mk = debugfs_create_file("request_mk", 0444,
			crtc->debugfs_entry, decon, &dpu_freq_hop_fops);

	if (!debug_request_mk) {
		pr_err("failed to create debugfs debugfs request_mk directory\n");
	}
#endif
#if IS_ENABLED(CONFIG_DEBUG_FS) || IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
	exynos_crtc->freq_hop = &dpu_freq_hop_control;
#endif
}

void dpu_init_freq_hop(struct dsim_device *dsim)
{
	struct stdphy_pms *pms;
	struct dsim_freq_hop *freq_hop = dsim->freq_hop;
	const struct dsim_pll_params *pll_params = dsim->pll_params;
	const struct dsim_pll_param *p;
#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
	const struct decon_device *decon = dsim_get_decon(dsim);
#endif

	if (!freq_hop)
		return;

	/*
	 * This runs on every fresh DSIM enable. A hop that was in
	 * progress when the link went down is dead: drop its state so
	 * the disable-side of the hop cannot record a stale applied
	 * clock from a hop that never ran in this power session.
	 * The RF request itself is kept and reapplied by the next
	 * update_freq_hop() on an active frame.
	 */
	mutex_lock(&freq_hop->lock);
	freq_hop->in_progress = false;
	freq_hop->ffc_pending = false;
	mutex_unlock(&freq_hop->lock);

	if (dsim->config.mode == DSIM_VIDEO_MODE) {
		freq_hop->enabled = false;
		return;
	}

	if (pll_params->curr_idx < 0)
		return;

	p = pll_params->params[pll_params->curr_idx];
	pms = &dsim->config.dphy_pms;
#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
	if (decon && dsim->state != DSIM_STATE_ULPS)
		freq_hop->start_frame = READ_ONCE(decon->frame_done_count);

	if (!freq_hop->applied_hs_clk)
#endif
	{
		pms->m = p->m;
		pms->k = p->k;
	}

	freq_hop->target_m = pms->m;
	freq_hop->target_k = pms->k;
	if (!freq_hop->enabled) {
		mutex_lock(&freq_hop->lock);
#if IS_ENABLED(CONFIG_PANEL_FREQ_HOP)
		if (!freq_hop->request_hs_clk)
#endif
		{
			freq_hop->request_m = pms->m;
			freq_hop->request_k = pms->k;
		}
		mutex_unlock(&freq_hop->lock);
		freq_hop->enabled = true;
	}
}

struct dsim_freq_hop *dpu_register_freq_hop(struct dsim_device *dsim)
{
	struct dsim_freq_hop *freq_hop;
	const struct device_node *np = dsim->dev->of_node;
	int ret;
	u32 val = 1;

	ret = of_property_read_u32(np, "frequency-hopping", &val);
	if (ret == -EINVAL || (ret == 0 && val == 0)) {
		pr_info("freq-hop feature feature is not supported\n");
		return NULL;
	}

	freq_hop = devm_kzalloc(dsim->dev, sizeof(struct dsim_freq_hop), GFP_KERNEL);
	if (!freq_hop) {
		pr_err("failed to alloc freq_hop");
		return NULL;
	}
	mutex_init(&freq_hop->lock);

	return freq_hop;
}
