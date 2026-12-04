#
# Makefile for the Fingerprint sensor driver.
#

# Each configuration option enables a list of files.

ccflags-y := -Wformat

obj-$(CONFIG_SENSORS_FINGERPRINT)	+= fingerprint.o fingerprint_sysfs.o
obj-$(CONFIG_SENSORS_GW9558X)	+= fp_gw9558x.o
obj-$(CONFIG_SENSORS_QBT2000)	+= fp_qbt2000.o

fingerprint-$(CONFIG_SENSORS_FINGERPRINT)	+= fingerprint_common.o
fingerprint-$(CONFIG_SENSORS_FINGERPRINT_LSI)	+= fingerprint_common_lsi.o
fp_gw9558x-$(CONFIG_SENSORS_GW9558X)	+= gw9558x_common.o gw9558x_spidev.o
fp_qbt2000-$(CONFIG_SENSORS_QBT2000)	+= qbt2000_common.o qbt2000_spidev.o
