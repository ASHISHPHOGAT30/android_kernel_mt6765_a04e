// SPDX-License-Identifier: GPL-2.0-only
/*
 * Dual VSP/VSN LCD bias regulator for Samsung Galaxy A04e (SM-A042F).
 * Supports both GPIO-only ENP/ENN enable (GPIO21/GPIO22) and optional
 * I2C bias voltage programming at 0x3e (OCP2131 / SM5109 / KTD2151).
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/of_regulator.h>

#define BIAS_REG_VPOS	0x00
#define BIAS_REG_VNEG	0x01
#define BIAS_VMIN_UV	4000000
#define BIAS_VSTEP_UV	100000
#define BIAS_N_VOLTAGES	21

struct a04e_bias_data {
	struct i2c_client *client;
	struct gpio_desc *gpios[2];
	bool enabled[2];
	int sel_uv[2];
};

static int a04e_bias_enable(struct regulator_dev *rdev)
{
	struct a04e_bias_data *bias = rdev_get_drvdata(rdev);
	int id = rdev_get_id(rdev);

	if (bias->gpios[id])
		gpiod_set_value_cansleep(bias->gpios[id], 1);

	if (bias->client) {
		u8 reg = id == 0 ? BIAS_REG_VPOS : BIAS_REG_VNEG;
		int sel = (bias->sel_uv[id] - BIAS_VMIN_UV) / BIAS_VSTEP_UV;

		if (sel >= 0 && sel < BIAS_N_VOLTAGES)
			i2c_smbus_write_byte_data(bias->client, reg, (u8)sel);
	}
	bias->enabled[id] = true;
	return 0;
}

static int a04e_bias_disable(struct regulator_dev *rdev)
{
	struct a04e_bias_data *bias = rdev_get_drvdata(rdev);
	int id = rdev_get_id(rdev);

	if (bias->gpios[id])
		gpiod_set_value_cansleep(bias->gpios[id], 0);
	bias->enabled[id] = false;
	return 0;
}

static int a04e_bias_is_enabled(struct regulator_dev *rdev)
{
	struct a04e_bias_data *bias = rdev_get_drvdata(rdev);

	return bias->enabled[rdev_get_id(rdev)];
}

static int a04e_bias_set_voltage_sel(struct regulator_dev *rdev, unsigned sel)
{
	struct a04e_bias_data *bias = rdev_get_drvdata(rdev);
	int id = rdev_get_id(rdev);

	bias->sel_uv[id] = BIAS_VMIN_UV + sel * BIAS_VSTEP_UV;
	if (bias->client && bias->enabled[id]) {
		u8 reg = id == 0 ? BIAS_REG_VPOS : BIAS_REG_VNEG;

		i2c_smbus_write_byte_data(bias->client, reg, (u8)sel);
	}
	return 0;
}

static int a04e_bias_get_voltage_sel(struct regulator_dev *rdev)
{
	struct a04e_bias_data *bias = rdev_get_drvdata(rdev);
	int id = rdev_get_id(rdev);

	return clamp((bias->sel_uv[id] - BIAS_VMIN_UV) / BIAS_VSTEP_UV,
		     0, BIAS_N_VOLTAGES - 1);
}

static const struct regulator_ops a04e_bias_ops = {
	.enable = a04e_bias_enable,
	.disable = a04e_bias_disable,
	.is_enabled = a04e_bias_is_enabled,
	.list_voltage = regulator_list_voltage_linear,
	.set_voltage_sel = a04e_bias_set_voltage_sel,
	.get_voltage_sel = a04e_bias_get_voltage_sel,
};

static const struct regulator_desc a04e_bias_descs[2] = {
	{
		.name = "vsp",
		.of_match = of_match_ptr("vsp"),
		.regulators_node = of_match_ptr("regulators"),
		.id = 0,
		.ops = &a04e_bias_ops,
		.type = REGULATOR_VOLTAGE,
		.n_voltages = BIAS_N_VOLTAGES,
		.min_uV = BIAS_VMIN_UV,
		.uV_step = BIAS_VSTEP_UV,
		.owner = THIS_MODULE,
	},
	{
		.name = "vsn",
		.of_match = of_match_ptr("vsn"),
		.regulators_node = of_match_ptr("regulators"),
		.id = 1,
		.ops = &a04e_bias_ops,
		.type = REGULATOR_VOLTAGE,
		.n_voltages = BIAS_N_VOLTAGES,
		.min_uV = BIAS_VMIN_UV,
		.uV_step = BIAS_VSTEP_UV,
		.owner = THIS_MODULE,
	},
};

static int a04e_bias_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct a04e_bias_data *bias;
	struct regulator_config cfg = {};
	int i;

	bias = devm_kzalloc(dev, sizeof(*bias), GFP_KERNEL);
	if (!bias)
		return -ENOMEM;

	bias->client = client;
	bias->sel_uv[0] = 5800000;
	bias->sel_uv[1] = 5800000;
	bias->gpios[0] = devm_gpiod_get_optional(dev, "enp", GPIOD_ASIS);
	if (IS_ERR(bias->gpios[0]))
		return PTR_ERR(bias->gpios[0]);
	bias->gpios[1] = devm_gpiod_get_optional(dev, "enn", GPIOD_ASIS);
	if (IS_ERR(bias->gpios[1]))
		return PTR_ERR(bias->gpios[1]);

	for (i = 0; i < 2; i++)
		if (bias->gpios[i])
			bias->enabled[i] = gpiod_get_value_cansleep(bias->gpios[i]) > 0;

	cfg.dev = dev;
	cfg.driver_data = bias;
	for (i = 0; i < 2; i++) {
		struct regulator_dev *rdev;

		rdev = devm_regulator_register(dev, &a04e_bias_descs[i], &cfg);
		if (IS_ERR(rdev))
			return dev_err_probe(dev, PTR_ERR(rdev),
					     "failed to register bias %d\n", i);
	}
	return 0;
}

static const struct of_device_id a04e_bias_of_match[] = {
	{ .compatible = "samsung,a04e-lcd-bias" },
	{ }
};
MODULE_DEVICE_TABLE(of, a04e_bias_of_match);

static struct i2c_driver a04e_bias_driver = {
	.driver = {
		.name = "lcd-bias-a04e",
		.of_match_table = a04e_bias_of_match,
	},
	.probe = a04e_bias_probe,
};
module_i2c_driver(a04e_bias_driver);

MODULE_DESCRIPTION("Samsung Galaxy A04e LCD VSP/VSN bias regulator");
MODULE_LICENSE("GPL");
