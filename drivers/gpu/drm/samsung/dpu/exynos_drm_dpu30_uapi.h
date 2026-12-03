/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _EXYNOS_DRM_DPU30_UAPI_H_
#define _EXYNOS_DRM_DPU30_UAPI_H_

#include <linux/types.h>
#include <linux/ioctl.h>
#include <linux/videodev2.h>

#define DPU30_MAX_DECON_WIN		16
#define DPU30_MAX_DPP_CNT		17
#define DPU30_MAX_FMT_CNT		64
#define DPU30_DEFAULT_FMT_CNT		8
#define DPU30_MAX_RES_NUMBER		5
#define DPU30_HDR_CAPA_NUM		4
#define DPU30_MATRIX_ELEMENT_NUM	16
#define DPU30_EDID_BLOCK_SIZE		128
#define DPU30_MAX_EDID_BLOCK		4
#define DPU30_DISP_RESTRICTION_VER	20200115
#define DPU30_WIN_UPDATE_IDX		DPU30_MAX_DECON_WIN

enum dpu30_pixel_format {
	DPU30_FMT_ARGB_8888 = 0,
	DPU30_FMT_ABGR_8888,
	DPU30_FMT_RGBA_8888,
	DPU30_FMT_BGRA_8888,
	DPU30_FMT_XRGB_8888,
	DPU30_FMT_XBGR_8888,
	DPU30_FMT_RGBX_8888,
	DPU30_FMT_BGRX_8888,
	DPU30_FMT_RGBA_5551,
	DPU30_FMT_BGRA_5551,
	DPU30_FMT_ABGR_4444,
	DPU30_FMT_RGBA_4444,
	DPU30_FMT_BGRA_4444,
	DPU30_FMT_RGB_565,
	DPU30_FMT_BGR_565,

	DPU30_FMT_ARGB_2101010,
	DPU30_FMT_ABGR_2101010,
	DPU30_FMT_RGBA_1010102,
	DPU30_FMT_BGRA_1010102,

	DPU30_FMT_NV16,
	DPU30_FMT_NV61,
	DPU30_FMT_YVU422_3P,
	DPU30_FMT_NV12,
	DPU30_FMT_NV21,
	DPU30_FMT_NV12M,
	DPU30_FMT_NV21M,
	DPU30_FMT_YUV420,
	DPU30_FMT_YVU420,
	DPU30_FMT_YUV420M,
	DPU30_FMT_YVU420M,
	DPU30_FMT_NV12N,
	DPU30_FMT_NV12N_10B,

	DPU30_FMT_NV12M_P010,
	DPU30_FMT_NV21M_P010,
	DPU30_FMT_NV12M_S10B,
	DPU30_FMT_NV21M_S10B,
	DPU30_FMT_NV16M_P210,
	DPU30_FMT_NV61M_P210,
	DPU30_FMT_NV16M_S10B,
	DPU30_FMT_NV61M_S10B,
	DPU30_FMT_NV12_P010,

	DPU30_FMT_NV12M_SBWC_8B,
	DPU30_FMT_NV12M_SBWC_10B,
	DPU30_FMT_NV21M_SBWC_8B,
	DPU30_FMT_NV21M_SBWC_10B,
	DPU30_FMT_NV12N_SBWC_8B,
	DPU30_FMT_NV12N_SBWC_10B,

	DPU30_FMT_NV12M_SBWC_8B_L50,
	DPU30_FMT_NV12M_SBWC_8B_L75,
	DPU30_FMT_NV12N_SBWC_8B_L50,
	DPU30_FMT_NV12N_SBWC_8B_L75,
	DPU30_FMT_NV12M_SBWC_10B_L40,
	DPU30_FMT_NV12M_SBWC_10B_L60,
	DPU30_FMT_NV12M_SBWC_10B_L80,
	DPU30_FMT_NV12N_SBWC_10B_L40,
	DPU30_FMT_NV12N_SBWC_10B_L60,
	DPU30_FMT_NV12N_SBWC_10B_L80,

	DPU30_FMT_MAX,
};

enum dpu30_blending {
	DPU30_BLENDING_NONE = 0,
	DPU30_BLENDING_PREMULT = 1,
	DPU30_BLENDING_COVERAGE = 2,
	DPU30_BLENDING_MAX = 3,
};

enum dpu30_rotate {
	DPU30_ROT_NORMAL = 0x0,
	DPU30_ROT_XFLIP,
	DPU30_ROT_YFLIP,
	DPU30_ROT_180,
	DPU30_ROT_90,
	DPU30_ROT_90_XFLIP,
	DPU30_ROT_90_YFLIP,
	DPU30_ROT_270,
};

#define DPU30_CSC_STANDARD_MASK		0x3F
#define DPU30_CSC_RANGE_MASK		0x7
#define DPU30_CSC_TRANSFER_MASK		0x1F
#define DPU30_CSC_STANDARD_SHIFT	0
#define DPU30_CSC_RANGE_SHIFT		6
#define DPU30_CSC_TRANSFER_SHIFT	9

enum dpu30_csc_standard {
	DPU30_CSC_BT_601 = 0,
	DPU30_CSC_BT_709 = 1,
	DPU30_CSC_BT_2020 = 2,
	DPU30_CSC_DCI_P3 = 3,
	DPU30_CSC_BT_601_625 = 4,
	DPU30_CSC_BT_601_625_UNADJUSTED = 5,
	DPU30_CSC_BT_601_525 = 6,
	DPU30_CSC_BT_601_525_UNADJUSTED = 7,
	DPU30_CSC_BT_2020_CONSTANT_LUMINANCE = 8,
	DPU30_CSC_BT_470M = 9,
	DPU30_CSC_FILM = 10,
	DPU30_CSC_ADOBE_RGB = 11,
	DPU30_CSC_BT709_C = 12,
	DPU30_CSC_BT2020_C = 13,
	DPU30_CSC_DCI_P3_C = 14,
	DPU30_CSC_STANDARD_UNSPECIFIED = 63,
};

enum dpu30_csc_range {
	DPU30_CSC_RANGE_LIMITED = 0,
	DPU30_CSC_RANGE_FULL = 1,
	DPU30_CSC_RANGE_EXTENDED = 2,
	DPU30_CSC_RANGE_UNSPECIFIED = 7,
};

enum dpu30_comp_src {
	DPU30_COMP_SRC_NONE = 0,
	DPU30_COMP_SRC_G2D,
	DPU30_COMP_SRC_GPU,
};

enum dpu30_hdr_standard {
	DPU30_HDR_OFF = 0,
	DPU30_HDR_ST2084 = 1,
	DPU30_HDR_HLG = 2,
	DPU30_TRANSFER_LINEAR = 3,
	DPU30_TRANSFER_SRGB = 4,
	DPU30_TRANSFER_SMPTE_170M = 5,
	DPU30_TRANSFER_GAMMA2_2 = 6,
	DPU30_TRANSFER_GAMMA2_6 = 7,
	DPU30_TRANSFER_GAMMA2_8 = 8,
};

enum dpu30_psr_mode {
	DPU30_VIDEO_MODE = 0,
	DPU30_DP_PSR_MODE = 1,
	DPU30_MIPI_COMMAND_MODE = 2,
};

enum dpu30_pwr_mode {
	DPU30_PWR_OFF = 0,
	DPU30_PWR_DOZE,
	DPU30_PWR_NORMAL,
	DPU30_PWR_DOZE_SUSPEND,
	DPU30_PWR_MAX,
};

enum dpu30_win_state {
	DPU30_WIN_STATE_DISABLED = 0,
	DPU30_WIN_STATE_COLOR,
	DPU30_WIN_STATE_BUFFER,
	DPU30_WIN_STATE_UPDATE,
	DPU30_WIN_STATE_CURSOR,
	DPU30_WIN_STATE_BUFFER_LIBREQ,
	DPU30_WIN_STATE_MRESOL = 0x10000,
	DPU30_WIN_STATE_VRR_NORMALMODE = 0x20000,
	DPU30_WIN_STATE_VRR_HSMODE = 0x20001,
	DPU30_WIN_STATE_VRR_PASSIVEMODE = 0x20002,
	DPU30_WIN_STATE_FINGERPRINT = 0x30000,
};

enum dpu30_dpp_restriction_rsvd {
	DPU30_SRC_W_ROT_MAX = 0,
	DPU30_LIB_RESERVED = 1,
};

struct dpu30_win_rect {
	int x;
	int y;
	u32 w;
	u32 h;
};

struct dpu30_frame {
	int x;
	int y;
	u32 w;
	u32 h;
	u32 f_w;
	u32 f_h;
};

struct dpu30_dpp_params {
	dma_addr_t addr[3];
	u32 rot;
	u32 eq_mode;
	u32 comp_src;
	u32 hdr_std;
	u32 min_luminance;
	u32 max_luminance;
};

struct dpu30_aux_frame {
	u32 spl_en;
	u32 padd_w;
	u32 padd_h;
	u32 spl_drtn;
};

struct dpu30_win_config {
	u32 state;
	union {
		__u32 color;
		struct {
			int fd_idma[3];
			int fd_hdr;
			int acq_fence;
			int rel_fence;
			u32 blending;
			u32 channel;
			u32 format;
			struct dpu30_dpp_params dpp_parm;
			struct dpu30_win_rect block_area;
			struct dpu30_win_rect transparent_area;
			struct dpu30_win_rect opaque_area;
			struct dpu30_frame src;
			struct dpu30_aux_frame aux_src;
		};
	};
	struct dpu30_frame dst;
	bool protection;
	bool compression;
	int plane_alpha;
	bool votf_en;
	u32 votf_buf_idx;
};

struct dpu30_win_config_extra {
	int remained_frames;
	u32 reserved[7];
};

struct dpu30_win_config_data_old {
	int retire_fence;
	int fd_odma;
	u32 fps;
	struct dpu30_win_config config[DPU30_MAX_DECON_WIN + 2];
};

struct dpu30_win_config_data {
	int retire_fence;
	int fd_odma;
	u32 fps;
	struct dpu30_win_config config[DPU30_MAX_DECON_WIN + 2];
	struct dpu30_win_config_extra extra;
};

struct dpu30_user_window {
	int x;
	int y;
};

struct dpu30_lcd_res_info {
	unsigned int width;
	unsigned int height;
	unsigned int dsc_en;
	unsigned int dsc_width;
	unsigned int dsc_height;
};

struct dpu30_lcd_mres_info {
	unsigned int en;
	unsigned int number;
	struct dpu30_lcd_res_info res_info[DPU30_MAX_RES_NUMBER];
};

struct dpu30_disp_info {
	u32 ver;
	u32 psr_mode;
	struct dpu30_lcd_mres_info mres_info;
	u32 chip_ver;
	unsigned char reserved[128];
};

struct dpu30_size_range {
	u32 min;
	u32 max;
	u32 align;
};

struct dpu30_dpp_restriction {
	struct dpu30_size_range src_f_w;
	struct dpu30_size_range src_f_h;
	struct dpu30_size_range src_w;
	struct dpu30_size_range src_h;
	u32 src_x_align;
	u32 src_y_align;

	struct dpu30_size_range dst_f_w;
	struct dpu30_size_range dst_f_h;
	struct dpu30_size_range dst_w;
	struct dpu30_size_range dst_h;
	u32 dst_x_align;
	u32 dst_y_align;

	struct dpu30_size_range blk_w;
	struct dpu30_size_range blk_h;
	u32 blk_x_align;
	u32 blk_y_align;

	u32 src_h_rot_max;

	u32 format[DPU30_MAX_FMT_CNT];
	int format_cnt;

	u32 scale_down;
	u32 scale_up;

	u32 reserved[6];
};

struct dpu30_dpp_ch_restriction {
	int id;
	unsigned long attr;
	struct dpu30_dpp_restriction restriction;
	u32 reserved[4];
};

struct dpu30_dpp_restrictions_info {
	u32 ver;
	struct dpu30_dpp_ch_restriction dpp_ch[DPU30_MAX_DPP_CNT];
	int dpp_cnt;
	u32 reserved[4];
};

struct dpu30_hdr_capabilities {
	unsigned int out_types[DPU30_HDR_CAPA_NUM];
};

struct dpu30_hdr_capabilities_info {
	int out_num;
	int max_luminance;
	int max_average_luminance;
	int min_luminance;
};

struct dpu30_color_mode_info {
	int index;
	u32 color_mode;
};

struct dpu30_render_intents_num_info {
	u32 color_mode;
	u32 render_intent_num;
};

struct dpu30_render_intent_info {
	u32 color_mode;
	u32 index;
	u32 render_intent;
};

struct dpu30_color_transform_info {
	u32 hint;
	int matrix[DPU30_MATRIX_ELEMENT_NUM];
};

struct dpu30_color_mode_with_render_intent_info {
	u32 color_mode;
	u32 render_intent;
};

struct dpu30_readback_attribute {
	u32 format;
	u32 dataspace;
};

struct dpu30_display_mode {
	unsigned int index;
	unsigned int width;
	unsigned int height;
	unsigned int mm_width;
	unsigned int mm_height;
	unsigned int fps;
	unsigned int group;
};

struct dpu30_edid_data {
	int size;
	u8 edid_data[DPU30_EDID_BLOCK_SIZE * DPU30_MAX_EDID_BLOCK];
};

struct dpu30_vsync_applied_time_data {
	u32 config;
	u64 time;
	u32 reserved[4];
};

enum dpu30_displayport_state {
	DPU30_DP_STATE_PRESET = 0,
	DPU30_DP_STATE_ENUM_PRESET,
	DPU30_DP_STATE_RECONNECTION,
	DPU30_DP_STATE_HDR_INFO,
	DPU30_DP_STATE_AUDIO,
};

struct dpu30_displayport_data {
	u32 state;
	struct v4l2_dv_timings timings;
	struct v4l2_enum_dv_timings etimings;
	__u32 audio_info;
	int hdr_support;
};

#define S3CFB_SET_VSYNC_INT		_IOW('F', 206, __u32)
#define S3CFB_DECON_SELF_REFRESH	_IOW('F', 207, __u32)
#define S3CFB_WIN_CONFIG_OLD		_IOW('F', 209, struct dpu30_win_config_data_old)
#define S3CFB_WIN_CONFIG		_IOW('F', 209, struct dpu30_win_config_data)
#define DECON_WIN_CURSOR_POS		_IOW('F', 222, struct dpu30_user_window)
#define S3CFB_POWER_MODE		_IOW('F', 223, __u32)
#define EXYNOS_DISP_INFO		_IOW('F', 260, struct dpu30_disp_info)
#define EXYNOS_DISP_RESTRICTIONS	_IOW('F', 261, struct dpu30_dpp_restrictions_info)
#define EXYNOS_GET_DPP_CNT		_IOW('F', 262, __u32)
#define EXYNOS_GET_DPP_RESTRICTION	_IOW('F', 263, struct dpu30_dpp_ch_restriction)
#define S3CFB_START_CRC			_IOW('F', 270, u32)
#define S3CFB_SEL_CRC_BITS		_IOW('F', 271, u32)
#define S3CFB_GET_CRC_DATA		_IOR('F', 272, u32)
#define EXYNOS_GET_DISPLAYPORT_CONFIG	_IOW('F', 300, struct dpu30_displayport_data)
#define EXYNOS_SET_DISPLAYPORT_CONFIG	_IOW('F', 301, struct dpu30_displayport_data)
#define EXYNOS_DPU_DUMP			_IOW('F', 302, struct dpu30_win_config_data)
#define S3CFB_GET_HDR_CAPABILITIES	_IOW('F', 400, struct dpu30_hdr_capabilities)
#define S3CFB_GET_HDR_CAPABILITIES_NUM	_IOW('F', 401, struct dpu30_hdr_capabilities_info)
#define EXYNOS_DPU_GET_ACLK		_IOR('F', 500, u32)
#define EXYNOS_GET_COLOR_MODE_NUM	_IOW('F', 600, __u32)
#define EXYNOS_GET_COLOR_MODE		_IOW('F', 601, struct dpu30_color_mode_info)
#define EXYNOS_SET_COLOR_MODE		_IOW('F', 602, __u32)
#define EXYNOS_GET_RENDER_INTENTS_NUM	_IOW('F', 610, struct dpu30_render_intents_num_info)
#define EXYNOS_GET_RENDER_INTENT	_IOW('F', 611, struct dpu30_render_intent_info)
#define EXYNOS_SET_COLOR_TRANSFORM	_IOW('F', 612, struct dpu30_color_transform_info)
#define EXYNOS_SET_COLOR_MODE_WITH_RENDER_INTENT _IOW('F', 613, struct dpu30_color_mode_with_render_intent_info)
#define EXYNOS_GET_READBACK_ATTRIBUTE	_IOW('F', 614, struct dpu30_readback_attribute)
#define EXYNOS_SET_REPEATER_BUF		_IOW('F', 615, bool)
#define EXYNOS_GET_DISPLAY_MODE_NUM	_IOW('F', 700, u32)
#define EXYNOS_GET_DISPLAY_MODE		_IOW('F', 701, struct dpu30_display_mode)
#define EXYNOS_GET_DISPLAY_CURRENT_MODE	_IOW('F', 705, u32)
#define EXYNOS_GET_EDID			_IOW('F', 800, struct dpu30_edid_data)
#define EXYNOS_GET_VSYNC_CHANGE_TIMELINE _IOW('F', 850, struct dpu30_vsync_applied_time_data)

#endif /* _EXYNOS_DRM_DPU30_UAPI_H_ */
