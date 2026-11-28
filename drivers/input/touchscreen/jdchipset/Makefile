ccflags-y += \
	-I$(srctree)/drivers/input/touchscreen/bs \
	-I$(srctree)/drivers/input/touchscreen/bs/compat \
	-I$(srctree)/drivers/misc/mediatek/include/mt-plat \
	-DCONFIG_DRV_SAMSUNG -DCONFIG_SEC_SYSFS
# Makefile for the Jadard touchscreen drivers.
obj-$(CONFIG_TOUCHSCREEN_JADARD_COMMON)         += jadard_tddi.o
jadard_tddi-y := jadard_common.o jadard_platform.o
jadard_tddi-$(CONFIG_TOUCHSCREEN_JADARD_MODULE) += jadard_module.o
jadard_tddi-$(CONFIG_TOUCHSCREEN_JADARD_IC_JD9365T) += jadard_ic_JD9365T.o
jadard_tddi-$(CONFIG_TOUCHSCREEN_JADARD_DEBUG)  += jadard_debug.o
jadard_tddi-$(CONFIG_TOUCHSCREEN_JADARD_SORTING) += jadard_sorting.o
jadard_tddi-$(CONFIG_TOUCHSCREEN_JADARD_SEC)    += jadard_sec.o
