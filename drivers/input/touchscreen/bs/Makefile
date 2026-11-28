# SPDX-License-Identifier: GPL-2.0
ccflags-y += -I$(srctree)/drivers/input/touchscreen/bs/compat -DCONFIG_DRV_SAMSUNG -DCONFIG_SEC_SYSFS

obj-$(CONFIG_TOUCHSCREEN_MTK_BS) += \
	tpd_control.o \
	tpd_button.o \
	tpd_debug.o \
	tpd_default.o \
	tpd_misc.o \
	tpd_setting.o \
	sec_class.o \
	sec_cmd.o
