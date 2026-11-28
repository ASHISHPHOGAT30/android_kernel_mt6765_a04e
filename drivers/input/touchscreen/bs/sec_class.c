// SPDX-License-Identifier: GPL-2.0
/*
 * Samsung sec sysfs class (/sys/class/sec) for Linux 7.3.6.
 */

#include <linux/atomic.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/export.h>

static struct class *sec_class;
static atomic_t sec_dev;

static int match_name(struct device *dev, const void *data)
{
	const char *name = data;

	return sysfs_streq(name, dev_name(dev));
}

struct device *sec_device_find(const char *name)
{
	if (!sec_class)
		return NULL;
	return class_find_device(sec_class, NULL, (void *)name, match_name);
}
EXPORT_SYMBOL(sec_device_find);

struct device *sec_device_create(void *drvdata, const char *fmt)
{
	struct device *dev;

	if (WARN_ON(IS_ERR_OR_NULL(sec_class)))
		return ERR_PTR(-ENODEV);

	dev = device_create(sec_class, NULL, atomic_inc_return(&sec_dev),
			    drvdata, "%s", fmt);
	if (IS_ERR(dev))
		pr_err("Failed to create sec device %s (%ld)\n", fmt, PTR_ERR(dev));

	return dev;
}
EXPORT_SYMBOL(sec_device_create);

void sec_device_destroy(dev_t devt)
{
	if (!IS_ERR_OR_NULL(sec_class))
		device_destroy(sec_class, devt);
}
EXPORT_SYMBOL(sec_device_destroy);

static int __init sec_class_create(void)
{
	sec_class = class_create("sec");
	if (IS_ERR(sec_class)) {
		pr_err("Failed to create class(sec) %ld\n", PTR_ERR(sec_class));
		return PTR_ERR(sec_class);
	}
	return 0;
}
arch_initcall_sync(sec_class_create);
