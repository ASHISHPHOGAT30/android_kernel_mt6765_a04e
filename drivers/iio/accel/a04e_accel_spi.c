// SPDX-License-Identifier: GPL-2.0
/*
 * Samsung Galaxy A04e (SM-A042F) SPI4 3-axis accelerometer IIO driver.
 * Auto-detects the factory A04e SPI accelerometer SKUs wired to SCP_SPI0/SPI4:
 *   - MEMSIC/mCube MC34x9 (MC3419/MC3439)
 *   - Silan SC7A20 (LIS3DH-compatible)
 *   - Bosch BMA253 / BMA2x2
 */

#include <linux/delay.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm.h>
#include <linux/regulator/consumer.h>
#include <linux/spi/spi.h>
#include <linux/unaligned.h>

enum a04e_accel_chip {
	CHIP_UNKNOWN = 0,
	CHIP_MC34X9,
	CHIP_SC7A20,
	CHIP_BMA253,
};

struct a04e_accel_data {
	struct spi_device *spi;
	struct mutex lock;
	struct iio_mount_matrix orientation;
	enum a04e_accel_chip chip;
	int scale_nano; /* m/s^2 per LSB in 1e-9 units */
	u8 tx_buf[8] ____cacheline_aligned;
	u8 rx_buf[8] ____cacheline_aligned;
};

/* Standard 2-byte SPI read [reg|0x80, dummy] -> rx[1] (SC7A20, BMA253) */
static int spi_read_reg8(struct a04e_accel_data *st, u8 reg, u8 *val)
{
	struct spi_transfer xfer = {
		.tx_buf = st->tx_buf,
		.rx_buf = st->rx_buf,
		.len = 2,
	};
	int ret;

	st->tx_buf[0] = reg | 0x80;
	st->tx_buf[1] = 0x00;
	ret = spi_sync_transfer(st->spi, &xfer, 1);
	if (ret)
		return ret;
	*val = st->rx_buf[1];
	return 0;
}

/* MC34x9 3-byte SPI read [reg|0x80, dummy, dummy] -> rx[2] */
static int mc34x9_read_reg8(struct a04e_accel_data *st, u8 reg, u8 *val)
{
	struct spi_transfer xfer = {
		.tx_buf = st->tx_buf,
		.rx_buf = st->rx_buf,
		.len = 3,
	};
	int ret;

	st->tx_buf[0] = reg | 0x80;
	st->tx_buf[1] = 0x00;
	st->tx_buf[2] = 0x00;
	ret = spi_sync_transfer(st->spi, &xfer, 1);
	if (ret)
		return ret;
	*val = st->rx_buf[2];
	return 0;
}

static int spi_write_reg8(struct a04e_accel_data *st, u8 reg, u8 val)
{
	struct spi_transfer xfer = {
		.tx_buf = st->tx_buf,
		.len = 2,
	};

	st->tx_buf[0] = reg & 0x7f;
	st->tx_buf[1] = val;
	return spi_sync_transfer(st->spi, &xfer, 1);
}

static int a04e_accel_detect_and_init(struct a04e_accel_data *st)
{
	struct device *dev = &st->spi->dev;
	u8 sc_id = 0, bma_id = 0, mc_id18 = 0, mc_id3b = 0;
	int ret;

	/* 1. Try SC7A20 (WHO_AM_I @ 0x0f == 0x11 or 0x13) */
	ret = spi_read_reg8(st, 0x0f, &sc_id);
	if (!ret && (sc_id == 0x11 || sc_id == 0x13)) {
		st->chip = CHIP_SC7A20;
		/* CTRL_REG1: 100 Hz, XYZ enable; CTRL_REG4: BDU + +/-4g + HR */
		spi_write_reg8(st, 0x20, 0x57);
		spi_write_reg8(st, 0x23, 0x98);
		/* 12-bit signed at +/-4g -> 2mg/LSB = 0.019613300 m/s^2 */
		st->scale_nano = 19613300;
		dev_info(dev, "detected SC7A20 SPI accelerometer (id=0x%02x)\n",
			 sc_id);
		return 0;
	}

	/* 2. Try BMA253 / BMA2x2 (BGW_CHIPID @ 0x00 == 0xfa / 0xf9 / 0xf8) */
	ret = spi_read_reg8(st, 0x00, &bma_id);
	if (!ret && (bma_id == 0xfa || bma_id == 0xf9 || bma_id == 0xf8)) {
		st->chip = CHIP_BMA253;
		/* PMU_RANGE: +/-4g (0x05), PMU_BW: 125 Hz (0x0c), normal mode */
		spi_write_reg8(st, 0x11, 0x00);
		spi_write_reg8(st, 0x0f, 0x05);
		spi_write_reg8(st, 0x10, 0x0c);
		/* 12-bit signed at +/-4g -> 1.953mg/LSB = 0.019153613 m/s^2 */
		st->scale_nano = 19153613;
		dev_info(dev, "detected BMA2x2 SPI accelerometer (id=0x%02x)\n",
			 bma_id);
		return 0;
	}

	/* 3. Try MC34x9 (MC3419/MC3439): 3-byte read of 0x18 (CHIP_ID) & 0x3b (PCODE) */
	ret = mc34x9_read_reg8(st, 0x18, &mc_id18);
	if (!ret)
		mc34x9_read_reg8(st, 0x3b, &mc_id3b);

	dev_info(dev, "SPI4 probe IDs: sc7a20(0x0f)=0x%02x bma(0x00)=0x%02x mc34x9(0x18=0x%02x, 0x3b=0x%02x)\n",
		 sc_id, bma_id, mc_id18, mc_id3b);

	if (mc_id18 == 0xa4 || mc_id18 == 0x90 || mc_id18 == 0x28 ||
	    mc_id18 == 0xa8 || mc_id18 == 0xb8 ||
	    (mc_id3b != 0x00 && mc_id3b != 0xff && mc_id18 != 0x00 && mc_id18 != 0xff)) {
		st->chip = CHIP_MC34X9;
		/* Standby -> Range +/-8g (0x20=0x29) -> SR 100Hz (0x08=0x08) -> Wake */
		spi_write_reg8(st, 0x07, 0x00);
		usleep_range(2000, 3000);
		spi_write_reg8(st, 0x20, 0x29);
		spi_write_reg8(st, 0x08, 0x08);
		spi_write_reg8(st, 0x07, 0x01);
		usleep_range(5000, 6000);
		/* 16-bit signed at +/-8g -> 8*9.80665/32768 = 0.002394202 m/s^2 */
		st->scale_nano = 2394202;
		dev_info(dev, "detected MC34x9 SPI accelerometer (0x18=0x%02x, 0x3b=0x%02x)\n",
			 mc_id18, mc_id3b);
		return 0;
	}

	return -ENODEV;
}

static int a04e_accel_read_xyz(struct a04e_accel_data *st, s16 xyz[3])
{
	struct spi_transfer xfer = {
		.tx_buf = st->tx_buf,
		.rx_buf = st->rx_buf,
	};
	int ret;

	memset(st->tx_buf, 0, sizeof(st->tx_buf));

	switch (st->chip) {
	case CHIP_MC34X9:
		/* Burst read 6 bytes from 0x0d..0x12 with 1 dummy byte */
		st->tx_buf[0] = 0x0d | 0x80;
		xfer.len = 8;
		ret = spi_sync_transfer(st->spi, &xfer, 1);
		if (ret)
			return ret;
		xyz[0] = (s16)get_unaligned_le16(&st->rx_buf[2]);
		xyz[1] = (s16)get_unaligned_le16(&st->rx_buf[4]);
		xyz[2] = (s16)get_unaligned_le16(&st->rx_buf[6]);
		return 0;

	case CHIP_SC7A20:
		/* Auto-increment burst read (0xC0 | 0x28) */
		st->tx_buf[0] = 0x28 | 0xc0;
		xfer.len = 7;
		ret = spi_sync_transfer(st->spi, &xfer, 1);
		if (ret)
			return ret;
		xyz[0] = ((s16)get_unaligned_le16(&st->rx_buf[1])) >> 4;
		xyz[1] = ((s16)get_unaligned_le16(&st->rx_buf[3])) >> 4;
		xyz[2] = ((s16)get_unaligned_le16(&st->rx_buf[5])) >> 4;
		return 0;

	case CHIP_BMA253:
		/* Burst read 6 bytes from 0x02..0x07 */
		st->tx_buf[0] = 0x02 | 0x80;
		xfer.len = 7;
		ret = spi_sync_transfer(st->spi, &xfer, 1);
		if (ret)
			return ret;
		xyz[0] = ((s16)get_unaligned_le16(&st->rx_buf[1])) >> 4;
		xyz[1] = ((s16)get_unaligned_le16(&st->rx_buf[3])) >> 4;
		xyz[2] = ((s16)get_unaligned_le16(&st->rx_buf[5])) >> 4;
		return 0;

	default:
		return -ENODEV;
	}
}

static const struct iio_mount_matrix *
a04e_accel_get_mount_matrix(const struct iio_dev *indio_dev,
			    const struct iio_chan_spec *chan)
{
	struct a04e_accel_data *st = iio_priv(indio_dev);

	return &st->orientation;
}

static const struct iio_chan_spec_ext_info a04e_accel_ext_info[] = {
	IIO_MOUNT_MATRIX(IIO_SHARED_BY_TYPE, a04e_accel_get_mount_matrix),
	{ }
};

#define A04E_ACCEL_CHAN(axis, idx) {					\
	.type = IIO_ACCEL,						\
	.modified = 1,							\
	.channel2 = IIO_MOD_##axis,					\
	.address = idx,							\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),			\
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE) |		\
				    BIT(IIO_CHAN_INFO_SAMP_FREQ),	\
	.ext_info = a04e_accel_ext_info,				\
}

static const struct iio_chan_spec a04e_accel_channels[] = {
	A04E_ACCEL_CHAN(X, 0),
	A04E_ACCEL_CHAN(Y, 1),
	A04E_ACCEL_CHAN(Z, 2),
};

static IIO_CONST_ATTR_SAMP_FREQ_AVAIL("25 50 100");

static struct attribute *a04e_accel_attrs[] = {
	&iio_const_attr_sampling_frequency_available.dev_attr.attr,
	NULL,
};

static const struct attribute_group a04e_accel_attr_group = {
	.attrs = a04e_accel_attrs,
};

static int a04e_accel_read_raw(struct iio_dev *indio_dev,
			       struct iio_chan_spec const *chan,
			       int *val, int *val2, long mask)
{
	struct a04e_accel_data *st = iio_priv(indio_dev);
	s16 xyz[3];
	int ret;

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		mutex_lock(&st->lock);
		ret = a04e_accel_read_xyz(st, xyz);
		mutex_unlock(&st->lock);
		if (ret)
			return ret;
		*val = xyz[chan->address];
		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SCALE:
		*val = 0;
		*val2 = st->scale_nano;
		return IIO_VAL_INT_PLUS_NANO;

	case IIO_CHAN_INFO_SAMP_FREQ:
		*val = 100;
		return IIO_VAL_INT;

	default:
		return -EINVAL;
	}
}

static int a04e_accel_write_raw(struct iio_dev *indio_dev,
				struct iio_chan_spec const *chan,
				int val, int val2, long mask)
{
	if (mask == IIO_CHAN_INFO_SAMP_FREQ)
		return 0;
	return -EINVAL;
}

static const struct iio_info a04e_accel_info = {
	.attrs = &a04e_accel_attr_group,
	.read_raw = a04e_accel_read_raw,
	.write_raw = a04e_accel_write_raw,
};

static int a04e_accel_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct iio_dev *indio_dev;
	struct a04e_accel_data *st;
	int ret;

	ret = devm_regulator_get_enable_optional(dev, "vdd");
	if (ret < 0 && ret != -ENODEV)
		return dev_err_probe(dev, ret, "failed to enable vdd\n");

	ret = devm_regulator_get_enable_optional(dev, "vddio");
	if (ret < 0 && ret != -ENODEV)
		return dev_err_probe(dev, ret, "failed to enable vddio\n");

	usleep_range(5000, 6000);

	spi->bits_per_word = 8;
	spi->mode = SPI_MODE_3;
	if (!spi->max_speed_hz)
		spi->max_speed_hz = 4000000;
	ret = spi_setup(spi);
	if (ret)
		return ret;

	indio_dev = devm_iio_device_alloc(dev, sizeof(*st));
	if (!indio_dev)
		return -ENOMEM;

	st = iio_priv(indio_dev);
	st->spi = spi;
	mutex_init(&st->lock);
	spi_set_drvdata(spi, indio_dev);

	ret = iio_read_mount_matrix(dev, &st->orientation);
	if (ret)
		return ret;

	ret = a04e_accel_detect_and_init(st);
	if (ret) {
		/* Retry once in SPI_MODE_0 in case the SKU expects CPOL=0/CPHA=0 */
		spi->mode = SPI_MODE_0;
		if (!spi_setup(spi))
			ret = a04e_accel_detect_and_init(st);
	}
	if (ret)
		return dev_err_probe(dev, ret, "no supported A04e SPI accelerometer found\n");

	switch (st->chip) {
	case CHIP_MC34X9:
		indio_dev->name = "mc34x9";
		break;
	case CHIP_SC7A20:
		indio_dev->name = "sc7a20";
		break;
	case CHIP_BMA253:
		indio_dev->name = "bma253";
		break;
	default:
		indio_dev->name = "a04e-accel";
		break;
	}

	indio_dev->info = &a04e_accel_info;
	indio_dev->modes = INDIO_DIRECT_MODE;
	indio_dev->channels = a04e_accel_channels;
	indio_dev->num_channels = ARRAY_SIZE(a04e_accel_channels);

	return devm_iio_device_register(dev, indio_dev);
}

static const struct of_device_id a04e_accel_of_match[] = {
	{ .compatible = "samsung,a04e-accel-spi" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, a04e_accel_of_match);

static const struct spi_device_id a04e_accel_id[] = {
	{ "a04e-accel-spi", 0 },
	{ }
};
MODULE_DEVICE_TABLE(spi, a04e_accel_id);

static struct spi_driver a04e_accel_driver = {
	.driver = {
		.name = "a04e-accel-spi",
		.of_match_table = a04e_accel_of_match,
	},
	.probe = a04e_accel_probe,
	.id_table = a04e_accel_id,
};
module_spi_driver(a04e_accel_driver);

MODULE_DESCRIPTION("Samsung Galaxy A04e SPI4 3-axis accelerometer IIO driver");
MODULE_LICENSE("GPL");
