#
# Exynos HDCP drivers
#

ccflags-y += -I$(srctree)/drivers/gpu/drm/samsung/dp_logger

obj-$(CONFIG_EXYNOS_HDCP2) += hdcp2.o
hdcp2-y := exynos-hdcp2.o
hdcp2-y += exynos-hdcp2-teeif.o
hdcp2-y += exynos-hdcp2-crypto.o
hdcp2-y += exynos-hdcp2-session.o
hdcp2-y += exynos-hdcp2-misc.o
hdcp2-y += exynos-hdcp2-encrypt.o
hdcp2-y += exynos-hdcp2-protocol-msg.o
hdcp2-y += iia_link/exynos-hdcp2-iia-auth.o
hdcp2-y += iia_link/exynos-hdcp2-iia.o
hdcp2-y += dp_link/exynos-hdcp2-dplink-inter.o
hdcp2-y += dp_link/exynos-hdcp2-dplink.o
hdcp2-y += dp_link/exynos-hdcp2-dplink-if.o
hdcp2-y += dp_link/exynos-hdcp2-dplink-auth.o
hdcp2-y += dp_link/exynos-hdcp2-dplink-protocol-msg.o

hdcp2-$(HDCP2_EMULATION_MODE) += dp_link/exynos-hdcp2-dplink-selftest.o
hdcp2-$(HDCP2_EMULATION_MODE) += iia_link/exynos-hdcp2-iia-selftest.o
