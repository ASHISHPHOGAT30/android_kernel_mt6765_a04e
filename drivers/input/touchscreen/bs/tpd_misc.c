// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2019 MediaTek Inc.
 */

#include "tpd.h"
#include <linux/touchscreen_info.h>

enum tp_module_used tp_is_used = UNKNOWN_TP;
EXPORT_SYMBOL(tp_is_used);

char *mtp_chip_name = "UNKNOWN";
EXPORT_SYMBOL(mtp_chip_name);

int mtp_fw_ver;
EXPORT_SYMBOL(mtp_fw_ver);

int smart_wakeup_open_flag;
EXPORT_SYMBOL(smart_wakeup_open_flag);

int tp_get_boot_mode(void)
{
	return 0;
}
EXPORT_SYMBOL(tp_get_boot_mode);

int tpd_calibrate_en;
module_param(tpd_calibrate_en, int, 0664);

int tpd_show_version;
module_param(tpd_show_version, int, 0664);

/* switch touch panel into single scan mode for decreasing interference */
void tpd_switch_single_mode(void)
{
#ifdef HAVE_SINGLE_MULTIPLE_SCAN_MODE
	_tpd_switch_single_mode();
#endif
}
EXPORT_SYMBOL(tpd_switch_single_mode);

/* switch touch panel into multiple scan mode for better performance */
void tpd_switch_multiple_mode(void)
{
#ifdef HAVE_SINGLE_MULTIPLE_SCAN_MODE
	_tpd_switch_multiple_mode();
#endif
}
EXPORT_SYMBOL(tpd_switch_multiple_mode);

/* switch touch panel into deep sleep mode */
void tpd_switch_sleep_mode(void)
{
#ifdef HAVE_SLEEP_NORMAL_MODE
	_tpd_switch_sleep_mode();
#endif
}
EXPORT_SYMBOL(tpd_switch_sleep_mode);

/* switch touch panel back to normal mode */
void tpd_switch_normal_mode(void)
{
#ifdef HAVE_SLEEP_NORMAL_MODE
	_tpd_switch_normal_mode();
#endif
}
EXPORT_SYMBOL(tpd_switch_normal_mode);
