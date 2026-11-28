/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _LINUX_OF_GPIO_COMPAT_H_
#define _LINUX_OF_GPIO_COMPAT_H_

#include <linux/gpio/consumer.h>
#include <linux/of.h>

enum of_gpio_flags {
	OF_GPIO_ACTIVE_LOW = 0x1,
};

static inline int of_get_named_gpio_flags(const struct device_node *np,
					  const char *propname, int index,
					  enum of_gpio_flags *flags)
{
	struct gpio_desc *desc;
	int gpio;

	desc = fwnode_gpiod_get_index(of_fwnode_handle((struct device_node *)np),
				      propname, index, GPIOD_ASIS, "of_gpio");
	if (IS_ERR(desc))
		return PTR_ERR(desc);

	gpio = desc_to_gpio(desc);
	if (flags)
		*flags = gpiod_is_active_low(desc) ? OF_GPIO_ACTIVE_LOW : 0;
	gpiod_put(desc);
	return gpio;
}

static inline int of_get_named_gpio(const struct device_node *np,
				    const char *propname, int index)
{
	return of_get_named_gpio_flags(np, propname, index, NULL);
}

#endif /* _LINUX_OF_GPIO_COMPAT_H_ */
