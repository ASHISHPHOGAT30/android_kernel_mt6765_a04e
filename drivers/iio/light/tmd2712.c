// SPDX-License-Identifier: GPL-2.0
/*
 * ams OSRAM TMD2712 Ambient Light and Proximity sensor IIO driver.
 * Initialization registers and thresholds calibrated for Samsung Galaxy A04e (SM-A042F).
 */

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm.h>
#include <linux/property.h>

#define TMD2712_REG_ENABLE		0x80
#define TMD2712_ENABLE_PON		BIT(0)
#define TMD2712_ENABLE_AEN		BIT(1)
#define TMD2712_ENABLE_PEN		BIT(2)

#define TMD2712_REG_ID			0x92
#define TMD2712_ID_MASK			0xfc
#define TMD2712_ID_EXPECTED		0x64

#define TMD2712_REG_STATUS		0x94
#define TMD2712_REG_CDATA_L		0x95
#define TMD2712_REG_PDATA		0x99

struct tmd2712_reg {
	u8 reg;
	u8 val;
};

static const struct tmd2712_reg tmd2712_init_regs[] = {
	{ 0x81, 0x23 }, /* ATIME ~100 ms */
	{ 0x82, 0x1f }, /* PTIME */
	{ 0x83, 0x11 }, /* WTIME */
	{ 0x8c, 0x10 }, /* CFG0 */
	{ 0x8d, 0x50 }, /* PCFG0 */
	{ 0x8e, 0x1f }, /* PCFG1 */
	{ 0x8f, 0x35 }, /* PCFG2: PGAIN + PLDRIVE */
	{ 0x90, 0x26 }, /* CFG1: AGAIN */
	{ 0x93, 0x28 }, /* CFG */
	{ 0xab, 0x01 }, /* CFG3 */
	{ 0xa9, 0x23 },
	{ 0xaa, 0x29 },
	{ 0xae, 0x7f },
	{ 0xd9, 0x59 },
	{ 0xf9, 0x06 }, /* INTENAB */
	{ 0xd8, 0x20 }, /* CALIBCFG */
};

struct tmd2712_data {
	struct i2c_client *client;
	struct mutex lock;
	u32 near_level;
	bool active;
};

static int tmd2712_hw_init(struct tmd2712_data *data)
{
	size_t i;
	int ret;

	ret = i2c_smbus_write_byte_data(data->client, TMD2712_REG_ENABLE,
					TMD2712_ENABLE_PON);
	if (ret < 0)
		return ret;
	usleep_range(5000, 6000);

	for (i = 0; i < ARRAY_SIZE(tmd2712_init_regs); i++) {
		ret = i2c_smbus_write_byte_data(data->client,
						tmd2712_init_regs[i].reg,
						tmd2712_init_regs[i].val);
		if (ret < 0)
			return ret;
	}

	ret = i2c_smbus_write_byte_data(data->client, TMD2712_REG_ENABLE,
					TMD2712_ENABLE_PON |
					TMD2712_ENABLE_AEN |
					TMD2712_ENABLE_PEN);
	if (ret < 0)
		return ret;

	data->active = true;
	return 0;
}

static ssize_t tmd2712_read_near_level(struct iio_dev *indio_dev,
				       uintptr_t priv,
				       const struct iio_chan_spec *chan,
				       char *buf)
{
	struct tmd2712_data *data = iio_priv(indio_dev);

	return sysfs_emit(buf, "%u\n", data->near_level);
}

static const struct iio_chan_spec_ext_info tmd2712_prox_ext_info[] = {
	{
		.name = "nearlevel",
		.shared = IIO_SEPARATE,
		.read = tmd2712_read_near_level,
	},
	{ }
};

static const struct iio_chan_spec tmd2712_channels[] = {
	{
		.type = IIO_LIGHT,
		.info_mask_separate = BIT(IIO_CHAN_INFO_PROCESSED),
	},
	{
		.type = IIO_PROXIMITY,
		.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
		.ext_info = tmd2712_prox_ext_info,
	},
};

static int tmd2712_read_als_lux(struct tmd2712_data *data, int *lux)
{
	u8 buf[4];
	u32 ch0, ch1;
	s64 val1, val2, best;
	int ret;

	ret = i2c_smbus_read_i2c_block_data(data->client, TMD2712_REG_CDATA_L,
					    sizeof(buf), buf);
	if (ret < 0)
		return ret;

	ch0 = buf[0] | ((u32)buf[1] << 8);
	ch1 = buf[2] | ((u32)buf[3] << 8);

	/*
	 * Two-segment ams TMD2712 lux equation scaled for ATIME=0x23 (~100ms)
	 * and CFG1=0x26 through smartphone cover glass.
	 */
	val1 = (s64)ch0 * 1000 - (s64)ch1 * 1870;
	val2 = (s64)ch0 * 630 - (s64)ch1 * 1000;
	best = max_t(s64, val1, val2);
	if (best < 0)
		best = 0;

	/* Convert to integer lux; cap at 65535 lux */
	*lux = clamp_t(int, div_s64(best, 2500), 0, 65535);
	return 0;
}

static int tmd2712_read_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int *val, int *val2, long mask)
{
	struct tmd2712_data *data = iio_priv(indio_dev);
	int ret;

	mutex_lock(&data->lock);
	switch (chan->type) {
	case IIO_LIGHT:
		if (mask != IIO_CHAN_INFO_PROCESSED) {
			ret = -EINVAL;
			break;
		}
		ret = tmd2712_read_als_lux(data, val);
		if (!ret)
			ret = IIO_VAL_INT;
		break;
	case IIO_PROXIMITY:
		if (mask != IIO_CHAN_INFO_RAW) {
			ret = -EINVAL;
			break;
		}
		ret = i2c_smbus_read_byte_data(data->client, TMD2712_REG_PDATA);
		if (ret >= 0) {
			*val = ret;
			ret = IIO_VAL_INT;
		}
		break;
	default:
		ret = -EINVAL;
		break;
	}
	mutex_unlock(&data->lock);
	return ret;
}

static const struct iio_info tmd2712_info = {
	.read_raw = tmd2712_read_raw,
};

static int tmd2712_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct iio_dev *indio_dev;
	struct tmd2712_data *data;
	int id, ret;

	id = i2c_smbus_read_byte_data(client, TMD2712_REG_ID);
	if (id < 0)
		return dev_err_probe(dev, id, "failed to read TMD2712 ID\n");

	if ((id & TMD2712_ID_MASK) != (TMD2712_ID_EXPECTED & TMD2712_ID_MASK)) {
		dev_err(dev, "unexpected TMD2712 chip id: 0x%02x\n", id);
		return -ENODEV;
	}

	indio_dev = devm_iio_device_alloc(dev, sizeof(*data));
	if (!indio_dev)
		return -ENOMEM;

	data = iio_priv(indio_dev);
	data->client = client;
	data->near_level = 100;
	device_property_read_u32(dev, "proximity-near-level", &data->near_level);
	mutex_init(&data->lock);
	i2c_set_clientdata(client, indio_dev);

	ret = tmd2712_hw_init(data);
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to init TMD2712\n");

	indio_dev->name = "tmd2712";
	indio_dev->info = &tmd2712_info;
	indio_dev->modes = INDIO_DIRECT_MODE;
	indio_dev->channels = tmd2712_channels;
	indio_dev->num_channels = ARRAY_SIZE(tmd2712_channels);

	ret = devm_iio_device_register(dev, indio_dev);
	if (ret)
		return ret;

	dev_info(dev, "ams TMD2712 ALS/PS registered (id=0x%02x, near_level=%u)\n",
		 id, data->near_level);
	return 0;
}

static int tmd2712_suspend(struct device *dev)
{
	struct iio_dev *indio_dev = dev_get_drvdata(dev);
	struct tmd2712_data *data = iio_priv(indio_dev);

	mutex_lock(&data->lock);
	/* Keep proximity active only if needed; otherwise power down ALS */
	i2c_smbus_write_byte_data(data->client, TMD2712_REG_ENABLE,
				  TMD2712_ENABLE_PON | TMD2712_ENABLE_PEN);
	mutex_unlock(&data->lock);
	return 0;
}

static int tmd2712_resume(struct device *dev)
{
	struct iio_dev *indio_dev = dev_get_drvdata(dev);
	struct tmd2712_data *data = iio_priv(indio_dev);

	mutex_lock(&data->lock);
	i2c_smbus_write_byte_data(data->client, TMD2712_REG_ENABLE,
				  TMD2712_ENABLE_PON |
				  TMD2712_ENABLE_AEN |
				  TMD2712_ENABLE_PEN);
	mutex_unlock(&data->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(tmd2712_pm_ops, tmd2712_suspend, tmd2712_resume);

static const struct of_device_id tmd2712_of_match[] = {
	{ .compatible = "ams,tmd2712" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, tmd2712_of_match);

static const struct i2c_device_id tmd2712_id[] = {
	{ "tmd2712", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, tmd2712_id);

static struct i2c_driver tmd2712_driver = {
	.driver = {
		.name = "tmd2712",
		.of_match_table = tmd2712_of_match,
		.pm = pm_sleep_ptr(&tmd2712_pm_ops),
	},
	.probe = tmd2712_probe,
	.id_table = tmd2712_id,
};
module_i2c_driver(tmd2712_driver);

MODULE_DESCRIPTION("ams OSRAM TMD2712 ALS and Proximity IIO driver");
MODULE_LICENSE("GPL");
