# SPDX-License-Identifier: GPL-2.0

obj-$(CONFIG_MCD_PANEL)		  += panel/
obj-$(CONFIG_DRM_SAMSUNG_DPU)	+= dpu/

obj-$(CONFIG_SEC_DISPLAYPORT_EXT_FUNCTION)	+= dp_logger/
subdir-ccflags-$(CONFIG_SEC_KUNIT) += \
	-Wframe-larger-than=8192 \
	-Wno-unused-variable \
	-Wno-unused-function \
	-Wno-missing-braces \
	-Wno-format \
	-Wno-unused-result

subdir-ccflags-y += -I$(srctree)/drivers/gpu/drm/samsung/panel
