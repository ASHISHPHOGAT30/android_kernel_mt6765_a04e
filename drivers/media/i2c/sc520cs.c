// SPDX-License-Identifier: GPL-2.0
/*
 * SmartSens SC520CS 5MP MIPI-CSI2 CMOS image sensor driver.
 * Register tables and timings derived from Samsung Galaxy A04e (SM-A042F)
 * o2103_sc520syx_front_mipi_raw configuration.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/unaligned.h>
#include <media/v4l2-async.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>

#define SC520CS_REG_MODE_SELECT		0x0100
#define SC520CS_MODE_STANDBY		0x00
#define SC520CS_MODE_STREAMING		0x01

#define SC520CS_REG_CHIP_ID_H		0x3107
#define SC520CS_REG_CHIP_ID_L		0x3108
#define SC520CS_CHIP_ID			0xee4b

#define SC520CS_REG_HTS_H		0x320c
#define SC520CS_REG_HTS_L		0x320d
#define SC520CS_REG_VTS_H		0x320e
#define SC520CS_REG_VTS_L		0x320f
#define SC520CS_REG_FLIP_MIRROR		0x3221

#define SC520CS_REG_EXPOSURE_H		0x3e00
#define SC520CS_REG_EXPOSURE_M		0x3e01
#define SC520CS_REG_EXPOSURE_L		0x3e02
#define SC520CS_REG_AGAIN_FINE		0x3e07
#define SC520CS_REG_AGAIN_COARSE	0x3e09

#define SC520CS_WIDTH			2592
#define SC520CS_HEIGHT			1944
#define SC520CS_HTS_DEF			1500
#define SC520CS_VTS_DEF			2000
#define SC520CS_VTS_MAX			0x7fff
#define SC520CS_EXPOSURE_MIN		2
#define SC520CS_EXPOSURE_MARGIN		5
#define SC520CS_EXPOSURE_STEP		1

/* 2 lanes * 912 Mbps / 10 bpp = 182.4 MHz MIPI pixel rate; 456 MHz link freq */
#define SC520CS_LINK_FREQ_456MHZ	456000000ULL
#define SC520CS_PIXEL_RATE		182400000ULL

struct sc520cs_reg {
	u16 addr;
	u8 val;
};

static const struct sc520cs_reg sc520cs_init_regs[] = {
	{ 0x0103, 0x01 },
	{ 0x36e9, 0x80 },
	{ 0x37f9, 0x80 },
	{ 0x36ea, 0x13 },
	{ 0x36eb, 0x0c },
	{ 0x36ec, 0x4a },
	{ 0x36ed, 0x18 },
	{ 0x36e9, 0x20 },
	{ 0x37f9, 0x23 },
	{ 0x301f, 0x05 },
	{ 0x3205, 0x27 },
	{ 0x3209, 0x20 },
	{ 0x3211, 0x04 },
	{ 0x3301, 0x08 },
	{ 0x3306, 0x60 },
	{ 0x3308, 0x10 },
	{ 0x3309, 0x80 },
	{ 0x330b, 0xd0 },
	{ 0x3314, 0x15 },
	{ 0x331f, 0x71 },
	{ 0x3333, 0x10 },
	{ 0x3334, 0x40 },
	{ 0x3364, 0x56 },
	{ 0x336c, 0xcf },
	{ 0x3390, 0x09 },
	{ 0x3391, 0x0f },
	{ 0x3392, 0x1f },
	{ 0x3393, 0x18 },
	{ 0x3394, 0x28 },
	{ 0x3395, 0x28 },
	{ 0x33ad, 0x1c },
	{ 0x33af, 0x3f },
	{ 0x33b3, 0x30 },
	{ 0x349f, 0x1e },
	{ 0x34a6, 0x09 },
	{ 0x34a7, 0x0b },
	{ 0x34a8, 0x20 },
	{ 0x34a9, 0x20 },
	{ 0x34f8, 0x0f },
	{ 0x34f9, 0x10 },
	{ 0x3633, 0x34 },
	{ 0x3637, 0x52 },
	{ 0x3638, 0xc1 },
	{ 0x363a, 0x89 },
	{ 0x3670, 0x48 },
	{ 0x3690, 0x43 },
	{ 0x3691, 0x43 },
	{ 0x3692, 0x43 },
	{ 0x3698, 0x89 },
	{ 0x3699, 0x92 },
	{ 0x369a, 0xa5 },
	{ 0x369b, 0xca },
	{ 0x369c, 0x0b },
	{ 0x369d, 0x0f },
	{ 0x36a2, 0x09 },
	{ 0x36a3, 0x0b },
	{ 0x36a4, 0x0f },
	{ 0x36b1, 0x38 },
	{ 0x36b2, 0xc1 },
	{ 0x3724, 0xb1 },
	{ 0x3901, 0x04 },
	{ 0x3905, 0x8c },
	{ 0x391d, 0x04 },
	{ 0x3926, 0x20 },
	{ 0x3e00, 0x00 },
	{ 0x3e01, 0xf9 },
	{ 0x3e02, 0x70 },
	{ 0x3e09, 0x00 },
	{ 0x4401, 0x13 },
	{ 0x4402, 0x02 },
	{ 0x4403, 0x09 },
	{ 0x4404, 0x1b },
	{ 0x4405, 0x24 },
	{ 0x4407, 0x0c },
	{ 0x440c, 0x2d },
	{ 0x440d, 0x2d },
	{ 0x440e, 0x22 },
	{ 0x440f, 0x39 },
	{ 0x4412, 0x01 },
	{ 0x4424, 0x01 },
	{ 0x442d, 0x00 },
	{ 0x442e, 0x00 },
	{ 0x4509, 0x28 },
	{ 0x450d, 0x19 },
	{ 0x451d, 0x28 },
	{ 0x4526, 0x05 },
	{ 0x4819, 0x0e },
	{ 0x481b, 0x08 },
	{ 0x481d, 0x1e },
	{ 0x481f, 0x06 },
	{ 0x4821, 0x0d },
	{ 0x4823, 0x07 },
	{ 0x4825, 0x06 },
	{ 0x4827, 0x07 },
	{ 0x4829, 0x0c },
	{ 0x5000, 0x0e },
	{ 0x5007, 0x00 },
	{ 0x550e, 0x00 },
	{ 0x550f, 0x42 },
	{ 0x5780, 0x66 },
	{ 0x578d, 0x40 },
	{ 0x5787, 0x08 },
	{ 0x5788, 0x04 },
	{ 0x5789, 0x01 },
	{ 0x5790, 0x08 },
	{ 0x5791, 0x04 },
	{ 0x5792, 0x01 },
	{ 0x5799, 0x46 },
	{ 0x57aa, 0xeb },
	{ 0x59f0, 0x00 },
	{ 0x5ae0, 0xfe },
	{ 0x5ae1, 0x40 },
	{ 0x5ae2, 0x38 },
	{ 0x5ae3, 0x30 },
	{ 0x5ae4, 0x0c },
	{ 0x5ae5, 0x38 },
	{ 0x5ae6, 0x30 },
	{ 0x5ae7, 0x28 },
	{ 0x5ae8, 0x3f },
	{ 0x5ae9, 0x34 },
	{ 0x5aea, 0x2c },
	{ 0x5aeb, 0x3f },
	{ 0x5aec, 0x34 },
	{ 0x5aed, 0x2c },
	{ 0x3652, 0x33 },
	{ 0x3654, 0x02 },
	{ 0x3221, 0x00 },
};

static const s64 sc520cs_link_freq_menu[] = {
	SC520CS_LINK_FREQ_456MHZ,
};

static const char * const sc520cs_supply_names[] = {
	"dovdd",
	"dvdd",
	"avdd",
};

struct sc520cs {
	struct device *dev;
	struct i2c_client *client;
	struct v4l2_subdev sd;
	struct media_pad pad;

	struct clk *mclk;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *shutdown_gpio;
	struct regulator_bulk_data supplies[ARRAY_SIZE(sc520cs_supply_names)];

	struct mutex mutex;
	struct v4l2_ctrl_handler ctrl_handler;
	struct v4l2_ctrl *link_freq;
	struct v4l2_ctrl *pixel_rate;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *exposure;
	struct v4l2_ctrl *again;
	struct v4l2_ctrl *hflip;
	struct v4l2_ctrl *vflip;

	bool streaming;
};

static inline struct sc520cs *to_sc520cs(struct v4l2_subdev *sd)
{
	return container_of(sd, struct sc520cs, sd);
}

static int sc520cs_write_reg(struct sc520cs *sc, u16 reg, u8 val)
{
	u8 buf[3] = { reg >> 8, reg & 0xff, val };
	int ret;

	ret = i2c_master_send(sc->client, buf, sizeof(buf));
	if (ret != sizeof(buf)) {
		dev_err(sc->dev, "i2c write 0x%04x=0x%02x failed (%d)\n",
			reg, val, ret);
		return ret < 0 ? ret : -EIO;
	}
	return 0;
}

static int sc520cs_read_reg(struct sc520cs *sc, u16 reg, u8 *val)
{
	u8 reg_buf[2] = { reg >> 8, reg & 0xff };
	struct i2c_msg msgs[2] = {
		{
			.addr = sc->client->addr,
			.flags = 0,
			.len = sizeof(reg_buf),
			.buf = reg_buf,
		},
		{
			.addr = sc->client->addr,
			.flags = I2C_M_RD,
			.len = 1,
			.buf = val,
		},
	};
	int ret;

	ret = i2c_transfer(sc->client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret != ARRAY_SIZE(msgs))
		return ret < 0 ? ret : -EIO;

	return 0;
}

static int sc520cs_write_regs(struct sc520cs *sc,
			      const struct sc520cs_reg *regs, size_t count)
{
	size_t i;
	int ret;

	for (i = 0; i < count; i++) {
		ret = sc520cs_write_reg(sc, regs[i].addr, regs[i].val);
		if (ret)
			return ret;
		if (regs[i].addr == 0x0103)
			usleep_range(5000, 6000);
	}
	return 0;
}

static int sc520cs_set_gain(struct sc520cs *sc, u32 gain)
{
	static const struct {
		u16 gain_min;
		u8 coarse;
	} gain_map[] = {
		{  1024, 0x00 },
		{  2048, 0x08 },
		{  4096, 0x09 },
		{  8192, 0x0b },
		{ 16384, 0x0f },
		{ 32768, 0x1f },
	};
	u32 reg_gain = clamp_t(u32, gain * 16, 1024, 32768);
	int idx, ret;
	u8 fine;

	for (idx = ARRAY_SIZE(gain_map) - 1; idx > 0; idx--) {
		if (reg_gain >= gain_map[idx].gain_min)
			break;
	}

	fine = ((reg_gain * 1024 / gain_map[idx].gain_min) >> 3) & 0xff;
	ret = sc520cs_write_reg(sc, SC520CS_REG_AGAIN_COARSE,
				gain_map[idx].coarse);
	if (ret)
		return ret;
	return sc520cs_write_reg(sc, SC520CS_REG_AGAIN_FINE, fine);
}

static int sc520cs_set_exposure(struct sc520cs *sc, u32 exp)
{
	int ret;

	ret = sc520cs_write_reg(sc, SC520CS_REG_EXPOSURE_H, (exp >> 12) & 0x0f);
	if (ret)
		return ret;
	ret = sc520cs_write_reg(sc, SC520CS_REG_EXPOSURE_M, (exp >> 4) & 0xff);
	if (ret)
		return ret;
	return sc520cs_write_reg(sc, SC520CS_REG_EXPOSURE_L, (exp << 4) & 0xf0);
}

static int sc520cs_set_vts(struct sc520cs *sc, u32 vts)
{
	int ret;

	ret = sc520cs_write_reg(sc, SC520CS_REG_VTS_H, (vts >> 8) & 0xff);
	if (ret)
		return ret;
	return sc520cs_write_reg(sc, SC520CS_REG_VTS_L, vts & 0xff);
}

static int sc520cs_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct sc520cs *sc = container_of(ctrl->handler, struct sc520cs,
					  ctrl_handler);
	int ret = 0;

	if (ctrl->id == V4L2_CID_VBLANK) {
		s64 exp_max = SC520CS_HEIGHT + ctrl->val - SC520CS_EXPOSURE_MARGIN;
		__v4l2_ctrl_modify_range(sc->exposure, SC520CS_EXPOSURE_MIN,
					 exp_max, SC520CS_EXPOSURE_STEP,
					 min_t(s64, sc->exposure->val, exp_max));
	}

	if (!pm_runtime_get_if_in_use(sc->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		ret = sc520cs_set_exposure(sc, ctrl->val);
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		ret = sc520cs_set_gain(sc, ctrl->val);
		break;
	case V4L2_CID_VBLANK:
		ret = sc520cs_set_vts(sc, SC520CS_HEIGHT + ctrl->val);
		break;
	case V4L2_CID_HFLIP:
	case V4L2_CID_VFLIP: {
		u8 val = 0;

		if (sc->hflip->val)
			val |= 0x06;
		if (sc->vflip->val)
			val |= 0x60;
		ret = sc520cs_write_reg(sc, SC520CS_REG_FLIP_MIRROR, val);
		break;
	}
	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put(sc->dev);
	return ret;
}

static const struct v4l2_ctrl_ops sc520cs_ctrl_ops = {
	.s_ctrl = sc520cs_set_ctrl,
};

static int sc520cs_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct sc520cs *sc = to_sc520cs(sd);
	int ret;

	/* Hold reset low during rail ramp (GPIO_ACTIVE_LOW -> value 1 = low) */
	gpiod_set_value_cansleep(sc->reset_gpio, 1);
	/* Keep PDN asserted low first, then deassert high after DOVDD */
	gpiod_set_value_cansleep(sc->shutdown_gpio, 1);
	usleep_range(1000, 1500);

	ret = regulator_bulk_enable(ARRAY_SIZE(sc520cs_supply_names),
				    sc->supplies);
	if (ret) {
		dev_err(dev, "failed to enable regulators: %d\n", ret);
		return ret;
	}
	usleep_range(1000, 1500);

	/* Deassert PDN (GPIO_ACTIVE_LOW -> value 0 = high) */
	gpiod_set_value_cansleep(sc->shutdown_gpio, 0);
	usleep_range(1000, 1500);

	/* Deassert RST (GPIO_ACTIVE_LOW -> value 0 = high) */
	gpiod_set_value_cansleep(sc->reset_gpio, 0);
	usleep_range(1000, 1500);

	ret = clk_prepare_enable(sc->mclk);
	if (ret) {
		dev_err(dev, "failed to enable mclk: %d\n", ret);
		gpiod_set_value_cansleep(sc->reset_gpio, 1);
		gpiod_set_value_cansleep(sc->shutdown_gpio, 1);
		regulator_bulk_disable(ARRAY_SIZE(sc520cs_supply_names),
				       sc->supplies);
		return ret;
	}

	usleep_range(5000, 6000);
	return 0;
}

static int sc520cs_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct sc520cs *sc = to_sc520cs(sd);

	clk_disable_unprepare(sc->mclk);
	gpiod_set_value_cansleep(sc->reset_gpio, 1);
	gpiod_set_value_cansleep(sc->shutdown_gpio, 1);
	regulator_bulk_disable(ARRAY_SIZE(sc520cs_supply_names),
			       sc->supplies);
	return 0;
}

static int sc520cs_identify(struct sc520cs *sc)
{
	u8 id_h = 0, id_l = 0;
	u16 chip_id;
	int ret;

	ret = sc520cs_read_reg(sc, SC520CS_REG_CHIP_ID_H, &id_h);
	if (ret)
		return ret;
	ret = sc520cs_read_reg(sc, SC520CS_REG_CHIP_ID_L, &id_l);
	if (ret)
		return ret;

	chip_id = ((u16)id_h << 8) | id_l;
	if (chip_id != SC520CS_CHIP_ID) {
		dev_err(sc->dev, "chip id mismatch: expected 0x%04x, got 0x%04x\n",
			SC520CS_CHIP_ID, chip_id);
		return -ENXIO;
	}

	dev_info(sc->dev, "identified SmartSens SC520CS sensor (chip id 0x%04x)\n",
		 chip_id);
	return 0;
}

static void sc520cs_fill_fmt(struct v4l2_mbus_framefmt *fmt)
{
	fmt->width = SC520CS_WIDTH;
	fmt->height = SC520CS_HEIGHT;
	fmt->code = MEDIA_BUS_FMT_SBGGR10_1X10;
	fmt->field = V4L2_FIELD_NONE;
	fmt->colorspace = V4L2_COLORSPACE_RAW;
	fmt->ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	fmt->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->xfer_func = V4L2_XFER_FUNC_NONE;
}

static int sc520cs_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *sd_state,
				  struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index > 0)
		return -EINVAL;

	code->code = MEDIA_BUS_FMT_SBGGR10_1X10;
	return 0;
}

static int sc520cs_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *sd_state,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index > 0 || fse->code != MEDIA_BUS_FMT_SBGGR10_1X10)
		return -EINVAL;

	fse->min_width = SC520CS_WIDTH;
	fse->max_width = SC520CS_WIDTH;
	fse->min_height = SC520CS_HEIGHT;
	fse->max_height = SC520CS_HEIGHT;
	return 0;
}

static int sc520cs_get_fmt(struct v4l2_subdev *sd,
			   struct v4l2_subdev_state *sd_state,
			   struct v4l2_subdev_format *fmt)
{
	struct sc520cs *sc = to_sc520cs(sd);

	mutex_lock(&sc->mutex);
	sc520cs_fill_fmt(&fmt->format);
	mutex_unlock(&sc->mutex);
	return 0;
}

static int sc520cs_set_fmt(struct v4l2_subdev *sd,
			   struct v4l2_subdev_state *sd_state,
			   struct v4l2_subdev_format *fmt)
{
	struct sc520cs *sc = to_sc520cs(sd);

	mutex_lock(&sc->mutex);
	sc520cs_fill_fmt(&fmt->format);
	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		struct v4l2_mbus_framefmt *try_fmt =
			v4l2_subdev_state_get_format(sd_state, fmt->pad);
		if (try_fmt)
			*try_fmt = fmt->format;
	}
	mutex_unlock(&sc->mutex);
	return 0;
}

static int sc520cs_open(struct v4l2_subdev *sd, struct v4l2_subdev_fh *fh)
{
	struct v4l2_mbus_framefmt *try_fmt =
		v4l2_subdev_state_get_format(fh->state, 0);

	if (try_fmt)
		sc520cs_fill_fmt(try_fmt);
	return 0;
}

static int sc520cs_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct sc520cs *sc = to_sc520cs(sd);
	int ret = 0;

	mutex_lock(&sc->mutex);
	if (sc->streaming == !!enable) {
		mutex_unlock(&sc->mutex);
		return 0;
	}

	if (enable) {
		ret = pm_runtime_resume_and_get(sc->dev);
		if (ret < 0)
			goto err_unlock;

		ret = sc520cs_write_regs(sc, sc520cs_init_regs,
					 ARRAY_SIZE(sc520cs_init_regs));
		if (ret)
			goto err_pm;

		ret = __v4l2_ctrl_handler_setup(&sc->ctrl_handler);
		if (ret)
			goto err_pm;

		ret = sc520cs_write_reg(sc, SC520CS_REG_MODE_SELECT,
					SC520CS_MODE_STREAMING);
		if (ret)
			goto err_pm;
	} else {
		ret = sc520cs_write_reg(sc, SC520CS_REG_MODE_SELECT,
					SC520CS_MODE_STANDBY);
		pm_runtime_put(sc->dev);
	}

	sc->streaming = !!enable;
	mutex_unlock(&sc->mutex);
	return ret;

err_pm:
	pm_runtime_put(sc->dev);
err_unlock:
	mutex_unlock(&sc->mutex);
	return ret;
}

static const struct v4l2_subdev_video_ops sc520cs_video_ops = {
	.s_stream = sc520cs_set_stream,
};

static const struct v4l2_subdev_pad_ops sc520cs_pad_ops = {
	.enum_mbus_code = sc520cs_enum_mbus_code,
	.enum_frame_size = sc520cs_enum_frame_size,
	.get_fmt = sc520cs_get_fmt,
	.set_fmt = sc520cs_set_fmt,
};

static const struct v4l2_subdev_ops sc520cs_subdev_ops = {
	.video = &sc520cs_video_ops,
	.pad = &sc520cs_pad_ops,
};

static const struct v4l2_subdev_internal_ops sc520cs_internal_ops = {
	.open = sc520cs_open,
};

static const struct media_entity_operations sc520cs_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static int sc520cs_init_controls(struct sc520cs *sc)
{
	struct v4l2_fwnode_device_properties props;
	struct v4l2_ctrl_handler *hdl = &sc->ctrl_handler;
	s64 hblank_val = max_t(s64, 0, SC520CS_HTS_DEF * 2 - SC520CS_WIDTH);
	s64 vblank_def = SC520CS_VTS_DEF - SC520CS_HEIGHT;
	int ret;

	ret = v4l2_ctrl_handler_init(hdl, 10);
	if (ret)
		return ret;

	hdl->lock = &sc->mutex;

	sc->link_freq = v4l2_ctrl_new_int_menu(hdl, &sc520cs_ctrl_ops,
					       V4L2_CID_LINK_FREQ,
					       ARRAY_SIZE(sc520cs_link_freq_menu) - 1,
					       0, sc520cs_link_freq_menu);
	if (sc->link_freq)
		sc->link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	sc->pixel_rate = v4l2_ctrl_new_std(hdl, &sc520cs_ctrl_ops,
					   V4L2_CID_PIXEL_RATE,
					   SC520CS_PIXEL_RATE,
					   SC520CS_PIXEL_RATE,
					   1, SC520CS_PIXEL_RATE);

	sc->hblank = v4l2_ctrl_new_std(hdl, &sc520cs_ctrl_ops,
				       V4L2_CID_HBLANK,
				       hblank_val, hblank_val, 1, hblank_val);
	if (sc->hblank)
		sc->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	sc->vblank = v4l2_ctrl_new_std(hdl, &sc520cs_ctrl_ops,
				       V4L2_CID_VBLANK,
				       vblank_def,
				       SC520CS_VTS_MAX - SC520CS_HEIGHT,
				       1, vblank_def);

	sc->exposure = v4l2_ctrl_new_std(hdl, &sc520cs_ctrl_ops,
					 V4L2_CID_EXPOSURE,
					 SC520CS_EXPOSURE_MIN,
					 SC520CS_VTS_DEF - SC520CS_EXPOSURE_MARGIN,
					 SC520CS_EXPOSURE_STEP,
					 0x03e0);

	sc->again = v4l2_ctrl_new_std(hdl, &sc520cs_ctrl_ops,
				      V4L2_CID_ANALOGUE_GAIN,
				      64, 2048, 1, 64);

	sc->hflip = v4l2_ctrl_new_std(hdl, &sc520cs_ctrl_ops,
				      V4L2_CID_HFLIP, 0, 1, 1, 0);
	sc->vflip = v4l2_ctrl_new_std(hdl, &sc520cs_ctrl_ops,
				      V4L2_CID_VFLIP, 0, 1, 1, 0);

	ret = v4l2_fwnode_device_parse(sc->dev, &props);
	if (!ret)
		v4l2_ctrl_new_fwnode_properties(hdl, &sc520cs_ctrl_ops, &props);

	if (hdl->error) {
		ret = hdl->error;
		v4l2_ctrl_handler_free(hdl);
		return ret;
	}

	sc->sd.ctrl_handler = hdl;
	return 0;
}

static int sc520cs_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct sc520cs *sc;
	unsigned int i;
	int ret;

	sc = devm_kzalloc(dev, sizeof(*sc), GFP_KERNEL);
	if (!sc)
		return -ENOMEM;

	sc->dev = dev;
	sc->client = client;
	mutex_init(&sc->mutex);

	sc->mclk = devm_clk_get(dev, NULL);
	if (IS_ERR(sc->mclk))
		return dev_err_probe(dev, PTR_ERR(sc->mclk),
				     "failed to get mclk\n");

	sc->reset_gpio = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(sc->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(sc->reset_gpio),
				     "failed to get reset gpio\n");

	sc->shutdown_gpio = devm_gpiod_get_optional(dev, "shutdown",
						    GPIOD_OUT_HIGH);
	if (IS_ERR(sc->shutdown_gpio))
		return dev_err_probe(dev, PTR_ERR(sc->shutdown_gpio),
				     "failed to get shutdown gpio\n");

	for (i = 0; i < ARRAY_SIZE(sc520cs_supply_names); i++)
		sc->supplies[i].supply = sc520cs_supply_names[i];

	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(sc520cs_supply_names),
				      sc->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "failed to get supplies\n");

	v4l2_i2c_subdev_init(&sc->sd, client, &sc520cs_subdev_ops);

	ret = sc520cs_power_on(dev);
	if (ret)
		return ret;

	ret = sc520cs_identify(sc);
	if (ret)
		goto err_power_off;

	ret = sc520cs_init_controls(sc);
	if (ret)
		goto err_power_off;

	sc->sd.internal_ops = &sc520cs_internal_ops;
	sc->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	sc->sd.entity.ops = &sc520cs_entity_ops;
	sc->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;

	sc->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&sc->sd.entity, 1, &sc->pad);
	if (ret)
		goto err_ctrl_free;

	pm_runtime_set_active(dev);
	pm_runtime_enable(dev);
	pm_runtime_idle(dev);

	ret = v4l2_async_register_subdev_sensor(&sc->sd);
	if (ret)
		goto err_pm;

	return 0;

err_pm:
	pm_runtime_disable(dev);
	pm_runtime_set_suspended(dev);
	media_entity_cleanup(&sc->sd.entity);
err_ctrl_free:
	v4l2_ctrl_handler_free(&sc->ctrl_handler);
err_power_off:
	sc520cs_power_off(dev);
	mutex_destroy(&sc->mutex);
	return ret;
}

static void sc520cs_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct sc520cs *sc = to_sc520cs(sd);

	v4l2_async_unregister_subdev(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&sc->ctrl_handler);
	pm_runtime_disable(sc->dev);
	if (!pm_runtime_status_suspended(sc->dev))
		sc520cs_power_off(sc->dev);
	pm_runtime_set_suspended(sc->dev);
	mutex_destroy(&sc->mutex);
}

static DEFINE_RUNTIME_DEV_PM_OPS(sc520cs_pm_ops, sc520cs_power_off,
				 sc520cs_power_on, NULL);

static const struct of_device_id sc520cs_of_match[] = {
	{ .compatible = "smartsens,sc520cs" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, sc520cs_of_match);

static struct i2c_driver sc520cs_i2c_driver = {
	.driver = {
		.name = "sc520cs",
		.pm = pm_ptr(&sc520cs_pm_ops),
		.of_match_table = sc520cs_of_match,
	},
	.probe = sc520cs_probe,
	.remove = sc520cs_remove,
};
module_i2c_driver(sc520cs_i2c_driver);

MODULE_DESCRIPTION("SmartSens SC520CS 5MP MIPI-CSI2 image sensor driver");
MODULE_LICENSE("GPL");
