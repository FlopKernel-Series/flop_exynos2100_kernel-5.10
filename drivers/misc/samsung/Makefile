# SPDX-License-Identifier: GPL-2.0

# BTS
obj-$(CONFIG_EXYNOS_BTS)    += bts/

# TEEGRIS kernel driver
ccflags-y += -I$(srctree)/drivers/misc/samsung/tzdev/include
obj-y += tzdev/

# Dev-Ril-Bridge driver
obj-$(CONFIG_DEV_RIL_BRIDGE)	+= drb/

# Trustzone Teegris UI
obj-$(CONFIG_SAMSUNG_TUI)	+= tui/

# Security
obj-y				+= icdrv/
obj-y				+= tzic/
obj-y				+= five_tee_driver/

# Muic
obj-y				+= muic/

# KQ Balancer
obj-$(SEC_KQ_BALANCER)	+= balancer/

# vibrator
obj-y				+= vibrator/

# sensors_lego
obj-$(CONFIG_SENSORS_LEGO) += sensors_lego/

# sti
obj-y				+= sti/abc/

# optics
obj-y				+= optics/

# vision drivers
obj-${CONFIG_VISION_SUPPORT}	+= vision/

# mcps module.
obj-$(CONFIG_MCPS)	+= mcps/
