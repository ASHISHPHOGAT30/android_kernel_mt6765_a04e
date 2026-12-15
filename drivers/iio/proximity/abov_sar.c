// SPDX-License-Identifier: GPL-2.0-only
/*
 * ABOV A96T3X6 / A96T349 capacitive grip SAR sensor driver for Galaxy A04e.
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/iio/events.h>
#include <linux/iio/iio.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>

#define ABOV_REG_IRQSTAT	0x00
#define ABOV_REG_VERSION	0x01
#define ABOV_REG_MODELNO	0x02
#define ABOV_REG_VENDOR_ID	0x03
#define ABOV_REG_SOFTRESET	0x06
#define ABOV_REG_CTRL_MODE	0x07
#define ABOV_REG_CTRL_CHANNEL	0x08
#define ABOV_REG_CH0_DIFF_MSB	0x1C
#define ABOV_REG_RECALI		0xFB

#define ABOV_CH0_NEAR_MASK	0x03
#define ABOV_CH1_NEAR_MASK	0x0C

struct abov_sar_data {
	struct device *dev;
	struct regmap *regmap;
	struct input_dev *input;
	bool near;
};

static const struct regmap_config abov_sar_regmap_cfg = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0xff,
};

static irqreturn_t abov_sar_irq_thread(int irq, void *priv)
{
	struct abov_sar_data *data = priv;
	unsigned int val = 0;
	bool near;

	if (regmap_read(data->regmap, ABOV_REG_IRQSTAT, &val))
		return IRQ_HANDLED;

	near = !!(val & (ABOV_CH0_NEAR_MASK | ABOV_CH1_NEAR_MASK));
	if (near != data->near) {
		data->near = near;
		input_report_switch(data->input, SW_TABLET_MODE, near);
		input_report_abs(data->input, ABS_DISTANCE, near ? 0 : 1);
		input_sync(data->input);
	}
	return IRQ_HANDLED;
}

static int abov_sar_read_raw(struct iio_dev *indio_dev,
			     struct iio_chan_spec const *chan,
			     int *val, int *val2, long mask)
{
	struct abov_sar_data *data = iio_priv(indio_dev);
	unsigned int regval = 0;

	if (mask != IIO_CHAN_INFO_RAW)
		return -EINVAL;
	if (regmap_read(data->regmap, ABOV_REG_IRQSTAT, &regval))
		return -EIO;
	*val = !!(regval & (ABOV_CH0_NEAR_MASK | ABOV_CH1_NEAR_MASK));
	return IIO_VAL_INT;
}

static const struct iio_chan_spec abov_sar_channels[] = {
	{
		.type = IIO_CAPACITANCE,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
	},
};

static const struct iio_info abov_sar_iio_info = {
	.read_raw = abov_sar_read_raw,
};

static int abov_sar_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct iio_dev *indio_dev;
	struct abov_sar_data *data;
	unsigned int vid = 0;
	int ret;

	indio_dev = devm_iio_device_alloc(dev, sizeof(*data));
	if (!indio_dev)
		return -ENOMEM;

	data = iio_priv(indio_dev);
	data->dev = dev;
	data->regmap = devm_regmap_init_i2c(client, &abov_sar_regmap_cfg);
	if (IS_ERR(data->regmap))
		return PTR_ERR(data->regmap);

	ret = regmap_read(data->regmap, ABOV_REG_VENDOR_ID, &vid);
	if (ret)
		return -ENODEV;

	regmap_write(data->regmap, ABOV_REG_CTRL_MODE, 0x00);
	regmap_write(data->regmap, ABOV_REG_RECALI, 0x01);

	data->input = devm_input_allocate_device(dev);
	if (!data->input)
		return -ENOMEM;
	data->input->name = "abov_sar_grip";
	data->input->id.bustype = BUS_I2C;
	input_set_capability(data->input, EV_SW, SW_TABLET_MODE);
	input_set_capability(data->input, EV_ABS, ABS_DISTANCE);
	input_set_abs_params(data->input, ABS_DISTANCE, 0, 1, 0, 0);
	ret = input_register_device(data->input);
	if (ret)
		return ret;

	if (client->irq) {
		ret = devm_request_threaded_irq(dev, client->irq, NULL,
						abov_sar_irq_thread,
						IRQF_TRIGGER_LOW | IRQF_ONESHOT,
						"abov_sar", data);
		if (ret)
			return ret;
	}

	indio_dev->name = "abov-sar";
	indio_dev->modes = INDIO_DIRECT_MODE;
	indio_dev->channels = abov_sar_channels;
	indio_dev->num_channels = ARRAY_SIZE(abov_sar_channels);
	indio_dev->info = &abov_sar_iio_info;
	return devm_iio_device_register(dev, indio_dev);
}

static const struct of_device_id abov_sar_of_match[] = {
	{ .compatible = "abov,abov_sar" },
	{ }
};
MODULE_DEVICE_TABLE(of, abov_sar_of_match);

static struct i2c_driver abov_sar_driver = {
	.driver = {
		.name = "abov-sar",
		.of_match_table = abov_sar_of_match,
	},
	.probe = abov_sar_probe,
};
module_i2c_driver(abov_sar_driver);

MODULE_DESCRIPTION("ABOV A96T3x6 capacitive grip SAR sensor");
MODULE_LICENSE("GPL");
