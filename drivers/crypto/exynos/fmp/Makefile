# Exynos FMP makefile

ifdef CONFIG_EXYNOS_FMP
ccflags-y += -I$(srctree)/drivers/scsi/ufs/s5e9840
endif

obj-$(CONFIG_EXYNOS_FMP) += fmp-core.o
fmp-core-y += fmp.o
