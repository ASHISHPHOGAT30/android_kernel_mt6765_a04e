# SPDX-License-Identifier: GPL-2.0
ccflags-y += \
	-I$(srctree)/drivers/input/touchscreen/bs \
	-I$(srctree)/drivers/input/touchscreen/bs/compat \
	-I$(srctree)/drivers/misc/mediatek/include/mt-plat \
	-I$(srctree)/drivers/misc/mediatek/include/mt-plat/mt6765/include \
	-DCONFIG_DRV_SAMSUNG -DCONFIG_SEC_SYSFS

obj-$(CONFIG_TOUCHSCREEN_CHIPONE_ICNL9911C) += chipone-tddi.o

chipone-tddi-objs := \
	cts_tpd_driver.o \
	cts_i2c_driver.o \
	cts_core.o \
	cts_platform.o \
	cts_sfctrlv2.o \
	cts_spi_flash.o \
	cts_firmware.o \
	cts_strerror.o \
	cts_sec.o
