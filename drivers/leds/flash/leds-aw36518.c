// SPDX-License-Identifier: GPL-2.0-only
/*
 * Awinic AW36518 I2C dual-mode Flash/Torch LED driver for Samsung Galaxy A04e.
 */

#include <linux/i2c.h>
#include <linux/led-class-flash.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regmap.h>

#define AW36518_REG_ENABLE		0x01
#define AW36518_REG_FLASH_BRIGHTNESS	0x03
#define AW36518_REG_TORCH_BRIGHTNESS	0x05
#define AW36518_REG_BOOST_CONF		0x07
#define AW36518_REG_TIMING_CONF		0x08

#define AW36518_MODE_OFF		0x00
#define AW36518_MODE_TORCH_LED1		0x0B
#define AW36518_MODE_FLASH_LED1		0x0F

struct aw36518_led {
	struct led_classdev_flash fled_cdev;
	struct regmap *regmap;
	struct mutex lock;
};

static const struct regmap_config aw36518_regmap_cfg = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0x0f,
};

static int aw36518_torch_set(struct led_classdev *cdev, enum led_brightness level)
{
	struct led_classdev_flash *fled = lcdev_to_flcdev(cdev);
	struct aw36518_led *led = container_of(fled, struct aw36518_led, fled_cdev);
	int ret;

	mutex_lock(&led->lock);
	if (level == LED_OFF) {
		ret = regmap_write(led->regmap, AW36518_REG_ENABLE, AW36518_MODE_OFF);
	} else {
		u8 val = clamp_t(unsigned int, level, 1, 0x7f);

		ret = regmap_write(led->regmap, AW36518_REG_TORCH_BRIGHTNESS, val);
		if (!ret)
			ret = regmap_write(led->regmap, AW36518_REG_ENABLE,
					   AW36518_MODE_TORCH_LED1);
	}
	mutex_unlock(&led->lock);
	return ret;
}

static int aw36518_strobe_set(struct led_classdev_flash *fled, bool state)
{
	struct aw36518_led *led = container_of(fled, struct aw36518_led, fled_cdev);
	int ret;

	mutex_lock(&led->lock);
	ret = regmap_write(led->regmap, AW36518_REG_ENABLE,
			   state ? AW36518_MODE_FLASH_LED1 : AW36518_MODE_OFF);
	mutex_unlock(&led->lock);
	return ret;
}

static int aw36518_flash_brightness_set(struct led_classdev_flash *fled, u32 ua)
{
	struct aw36518_led *led = container_of(fled, struct aw36518_led, fled_cdev);
	u8 code = clamp_t(u32, ua / 12000, 1, 0x7f);

	return regmap_write(led->regmap, AW36518_REG_FLASH_BRIGHTNESS, code);
}

static int aw36518_timeout_set(struct led_classdev_flash *fled, u32 timeout_us)
{
	struct aw36518_led *led = container_of(fled, struct aw36518_led, fled_cdev);
	u8 val = clamp_t(u32, (timeout_us / 100000) & 0x0f, 1, 0x0f) | 0x10;

	return regmap_write(led->regmap, AW36518_REG_TIMING_CONF, val);
}

static const struct led_flash_ops aw36518_flash_ops = {
	.strobe_set = aw36518_strobe_set,
	.flash_brightness_set = aw36518_flash_brightness_set,
	.timeout_set = aw36518_timeout_set,
};

static int aw36518_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct led_init_data init_data = {};
	struct aw36518_led *led;
	unsigned int dummy;
	int ret;

	led = devm_kzalloc(dev, sizeof(*led), GFP_KERNEL);
	if (!led)
		return -ENOMEM;

	mutex_init(&led->lock);
	led->regmap = devm_regmap_init_i2c(client, &aw36518_regmap_cfg);
	if (IS_ERR(led->regmap))
		return PTR_ERR(led->regmap);

	/* Verify chip responds on I2C before registering */
	ret = regmap_read(led->regmap, AW36518_REG_BOOST_CONF, &dummy);
	if (ret)
		return -ENODEV;

	regmap_write(led->regmap, AW36518_REG_TIMING_CONF, 0x1a);
	regmap_write(led->regmap, AW36518_REG_ENABLE, AW36518_MODE_OFF);

	led->fled_cdev.ops = &aw36518_flash_ops;
	led->fled_cdev.brightness.min = 12000;
	led->fled_cdev.brightness.max = 1000000;
	led->fled_cdev.brightness.step = 12000;
	led->fled_cdev.brightness.val = 500000;
	led->fled_cdev.timeout.min = 100000;
	led->fled_cdev.timeout.max = 1500000;
	led->fled_cdev.timeout.step = 100000;
	led->fled_cdev.timeout.val = 400000;

	led->fled_cdev.led_cdev.name = "torch";
	led->fled_cdev.led_cdev.max_brightness = 0x7f;
	led->fled_cdev.led_cdev.brightness_set_blocking = aw36518_torch_set;
	led->fled_cdev.led_cdev.flags |= LED_DEV_CAP_FLASH;

	init_data.fwnode = dev_fwnode(dev);
	return devm_led_classdev_flash_register_ext(dev, &led->fled_cdev, &init_data);
}

static const struct of_device_id aw36518_of_match[] = {
	{ .compatible = "awinic,aw36518" },
	{ }
};
MODULE_DEVICE_TABLE(of, aw36518_of_match);

static struct i2c_driver aw36518_driver = {
	.driver = {
		.name = "leds-aw36518",
		.of_match_table = aw36518_of_match,
	},
	.probe = aw36518_probe,
};
module_i2c_driver(aw36518_driver);

MODULE_DESCRIPTION("Awinic AW36518 flash LED driver");
MODULE_LICENSE("GPL");
