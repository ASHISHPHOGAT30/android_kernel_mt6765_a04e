# SPDX-License-Identifier: GPL-2.0
ccflags-y += \
	-I$(srctree)/drivers/input/touchscreen/bs \
	-I$(srctree)/drivers/input/touchscreen/bs/compat \
	-I$(srctree)/drivers/misc/mediatek/include/mt-plat \
	-DCONFIG_DRV_SAMSUNG -DCONFIG_SEC_SYSFS

obj-$(CONFIG_TOUCHSCREEN_GCORE_GC7202) += gcore_tddi.o
gcore_tddi-y := \
	gcore_drv_main.o \
	gcore_drv_mtk.o \
	gcore_drv_fw_update.o \
	gcore_drv_interface.o \
	gcore_drv_mp_test.o \
	gcore_sec.o
