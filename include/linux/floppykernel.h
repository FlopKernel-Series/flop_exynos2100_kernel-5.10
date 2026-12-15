/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _FLOPPYKERNEL_H
#define _FLOPPYKERNEL_H

#include <linux/jump_label.h>
#include <linux/types.h>

/*
 * Private feature-query interface for use with fkfeatctl.
 */
#define PR_GET_FK_FEATURE		0x46504b01

#define PR_FK_FEATURE_SUPPORTED		(1U << 0)
#define PR_FK_FEATURE_BY_INDEX		(1U << 1)

enum fk_feature_id {
	FK_FEATURE_UNAME_BPF_SPOOF = 1,
	FK_FEATURE_MASS_STORAGE_HACK = 2,
	FK_FEATURE_SELINUX_MODE = 3,
	FK_FEATURE_INIT_PROTECTION = 4,
	FK_FEATURE_AOSP_MODE = 5,
	FK_FEATURE_USB_SL_DISABLE = 6,
	FK_FEATURE_INIT_DEBUG = 7,
	FK_FEATURE_ENABLE_DMA_BUF = 8,
	FK_FEATURE_MALI_VERSION = 9,
	FK_FEATURE_USB_AOFFLOAD_DISABLE = 10,
	FK_FEATURE_DEFAULT_SBWC_MODE = 11,
	FK_FEATURE_PANEL_LEGACY_MODE = 12,
	FK_FEATURE_SUPERFLOPPY = 13,
	FK_FEATURE_AOSP_NODRM = 14,
};

enum fk_selinux_mode {
	FK_SELINUX_MODE_DEFAULT = 0,
	FK_SELINUX_MODE_ENFORCING = 1,
	FK_SELINUX_MODE_PERMISSIVE = 2,
};

enum fk_default_sbwc_mode {
	FK_SBWC_MODE_FULL = 0,
	FK_SBWC_MODE_NO_SBWC = 1,
	FK_SBWC_MODE_NONE = 2,
};

struct prctl_fk_feature_state {
	u32 flags;
	u32 reserved;
	u64 value;
};

#define FK_FEATURE_NAME_LEN		32

struct prctl_fk_feature_info {
	u32 feature_id;
	u32 flags;
	u64 value;
	char name[FK_FEATURE_NAME_LEN];
};

bool is_mass_storage_hack_enabled(void);
int get_selinux_mode(void);
int get_default_sbwc_mode(void);
bool is_panel_legacy_mode(void);
bool is_aosp_nodrm_enabled(void);
bool is_usb_aoffload_disabled(void);
bool is_usb_sl_disabled(void);
bool init_protection_enabled(void);
bool is_init_debug_enabled(void);

#if defined(CONFIG_DEFAULT_SUPPORT_AOSP)
static inline bool is_aosp_mode(void)
{
	return true;
}

static inline bool is_aosp_mode_fast(void)
{
	return true;
}
#else
bool is_aosp_mode(void);

/* Optimized hot path version using static branch */
extern struct static_key_false aosp_mode_key;
static inline bool is_aosp_mode_fast(void)
{
	return static_branch_unlikely(&aosp_mode_key);
}
#endif

bool is_superfloppy_mode(void);
signed char get_superfloppy_mode(void);

/* Optimized hot path version using static branch */
extern struct static_key_false superfloppy_mode_key;
static inline bool is_superfloppy_mode_fast(void)
{
	return static_branch_unlikely(&superfloppy_mode_key);
}

bool is_superfloppy_overclock_mode(void);
int is_bpf_spoof_enabled(void);
const char *get_bpf_spoof_version(void);

#endif /* _FLOPPYKERNEL_H */
