/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_SEC_CLASS_H_
#define _LINUX_SEC_CLASS_H_

#include <linux/device.h>

struct device *sec_device_find(const char *name);
struct device *sec_device_create(void *drvdata, const char *fmt);
void sec_device_destroy(dev_t devt);

#endif /* _LINUX_SEC_CLASS_H_ */
