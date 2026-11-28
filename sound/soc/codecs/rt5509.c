// SPDX-License-Identifier: GPL-2.0
/*
 * Richtek RT5509 Class-D Smart Amplifier ALSA SoC Codec driver (Linux 7.3.6).
 */

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include <sound/tlv.h>

#include "rt5509.h"

struct rt5509_reg_cfg {
	u8 reg;
	u32 val;
};

struct rt5509_priv {
	struct i2c_client *i2c;
	struct device *dev;
	struct mutex io_lock;
	u8 chip_rev;
	u8 mode_store;
	bool tdm_mode;
};

static const struct rt5509_reg_cfg general_config[] = {
	{ 0x1e, 0x0b }, { 0x8a, 0x02 }, { 0x94, 0x12 }, { 0x15, 0x00 },
	{ 0x81, 0x99 }, { 0x50, 0x00 }, { 0x2c, 0x00 }, { 0x5b, 0x00 },
	{ 0x82, 0x42 }, { 0x83, 0xc0 }, { 0x84, 0xb5 }, { 0x85, 0xd5 },
	{ 0xb3, 0x00 }, { 0x88, 0x90 }, { 0x96, 0xfd }, { 0x93, 0x55 },
	{ 0x26, 0x00 }, { 0x8d, 0xe0 }, { 0x14, 0x7fff }, { 0xea, 0x81 },
	{ 0xeb, 0xa1 }, { 0xc3, 0x10 }, { 0xfd, 0xf0 }, { 0xee, 0x06 },
	{ 0x86, 0x18 }, { 0x13, 0x3bbb }, { 0x14, 0x6c00 }, { 0x16, 0x4c },
	{ 0x18, 0x4a }, { 0x19, 0x016a }, { 0x1a, 0x0200 }, { 0x1b, 0x77 },
	{ 0x1c, 0x70 }, { 0x1d, 0x80 }, { 0x1f, 0x05d3 }, { 0x20, 0x03cd },
	{ 0x21, 0x0209 }, { 0x22, 0x07 }, { 0x23, 0x47 }, { 0x24, 0xc1 },
	{ 0x25, 0x4f }, { 0x43, 0x44 }, { 0x44, 0xb3 }, { 0x45, 0x1a },
	{ 0x46, 0x800000 }, { 0x81, 0xb9 }, { 0x84, 0x35 }, { 0x86, 0x14 },
	{ 0x87, 0x04 }, { 0x92, 0x57 }, { 0x93, 0x54 }, { 0xc0, 0x20 },
	{ 0xc2, 0x000097 }, { 0xeb, 0xa2 }, { 0xec, 0x7474 }, { 0xef, 0x001201 },
	{ 0xf8, 0x55 }, { 0xf9, 0x01 }, { 0xfa, 0x0711 },
};

static const struct rt5509_reg_cfg revc_general_config[] = {
	{ 0x14, 0x6000 }, { 0x15, 0xb8 }, { 0x16, 0x5d }, { 0x18, 0x0a },
	{ 0x19, 0x016a }, { 0x1a, 0x0000 }, { 0x1c, 0x70 }, { 0x1d, 0x80 },
	{ 0x1e, 0x0b }, { 0x1f, 0x085b }, { 0x20, 0x05cf }, { 0x21, 0x02c7 },
	{ 0x22, 0x0d }, { 0x23, 0x6f }, { 0x24, 0xb1 }, { 0x25, 0x08 },
	{ 0x2c, 0x00 }, { 0x2d, 0x0100 }, { 0x2f, 0x0559 }, { 0x45, 0x0b },
	{ 0x5a, 0x07dc }, { 0x81, 0xbb }, { 0x82, 0x43 }, { 0x83, 0x54 },
	{ 0x86, 0x3f }, { 0x87, 0x1f }, { 0x8a, 0x02 }, { 0x8d, 0xc0 },
	{ 0x93, 0xd4 }, { 0x94, 0x12 }, { 0x96, 0x0d }, { 0x97, 0xa5 },
	{ 0xb8, 0x80 }, { 0xea, 0x91 }, { 0xeb, 0xa4 }, { 0xec, 0x7474 },
	{ 0xee, 0x06 }, { 0xf8, 0xd7 }, { 0xfd, 0xd0 }, { 0xef, 0x001201 },
	{ 0xb4, 0x81 },
};

static const struct rt5509_reg_cfg revd_general_config[] = {
	{ 0x14, 0x6800 }, { 0x16, 0x95 }, { 0x18, 0xaa }, { 0x19, 0x016a },
	{ 0x1a, 0x0000 }, { 0x1c, 0x50 }, { 0x1d, 0x00 }, { 0x1e, 0x0b },
	{ 0x1f, 0x085b }, { 0x20, 0x05cf }, { 0x21, 0x02c7 }, { 0x22, 0x05 },
	{ 0x24, 0xb1 }, { 0x25, 0x04 }, { 0x2c, 0x00 }, { 0x2f, 0x0559 },
	{ 0x45, 0x08 }, { 0x5b, 0x00 }, { 0x81, 0xbb }, { 0x82, 0x43 },
	{ 0x83, 0x54 }, { 0x86, 0x38 }, { 0x87, 0x1f }, { 0x92, 0x54 },
	{ 0x93, 0xd4 }, { 0x94, 0x12 }, { 0x9a, 0xdc }, { 0xb3, 0x00 },
	{ 0xea, 0x80 }, { 0xf9, 0x01 }, { 0xfd, 0xd0 }, { 0xef, 0x001201 },
	{ 0xee, 0x05 }, { 0xb4, 0x81 }, { 0xba, 0x80 }, { 0x2b, 0x67 },
};

static int rt5509_reg_width(unsigned int reg)
{
	switch (reg) {
	case 0x12 ... 0x14:
	case 0x19 ... 0x1a:
	case 0x1f ... 0x21:
	case 0x2d ... 0x2f:
	case 0x34 ... 0x35:
	case 0x49 ... 0x4a:
	case 0x4f:
	case 0x51 ... 0x52:
	case 0x59 ... 0x5a:
	case 0x8b ... 0x8c:
	case 0x8f:
	case 0xc4 ... 0xc5:
	case 0xc9:
	case 0xcb:
	case 0xdf:
	case 0xec:
	case 0xfa:
	case 0xfc:
		return 2;
	case 0x46 ... 0x47:
	case 0x4e:
	case 0xa3 ... 0xb0:
	case 0xc2:
	case 0xc7:
	case 0xca:
	case 0xef:
		return 3;
	case 0x53 ... 0x54:
	case 0x5d ... 0x5e:
	case 0x74 ... 0x7d:
	case 0x9c:
		return 4;
	default:
		return 1;
	}
}

static int rt5509_i2c_read_reg(struct rt5509_priv *rt, unsigned int reg, u32 *val)
{
	int width = rt5509_reg_width(reg);
	u8 buf[4] = { 0 };
	u32 tmp = 0;
	int i, ret;

	mutex_lock(&rt->io_lock);
	ret = i2c_smbus_read_i2c_block_data(rt->i2c, reg, width, buf);
	mutex_unlock(&rt->io_lock);
	if (ret < 0)
		return ret;
	if (ret != width)
		return -EIO;

	for (i = 0; i < width; i++)
		tmp = (tmp << 8) | buf[i];
	*val = tmp;
	return 0;
}

static int rt5509_i2c_write_reg(struct rt5509_priv *rt, unsigned int reg, u32 val)
{
	int width = rt5509_reg_width(reg);
	u8 buf[4];
	int i, ret;

	for (i = 0; i < width; i++)
		buf[i] = (val >> (8 * (width - 1 - i))) & 0xff;

	mutex_lock(&rt->io_lock);
	ret = i2c_smbus_write_i2c_block_data(rt->i2c, reg, width, buf);
	mutex_unlock(&rt->io_lock);
	return ret < 0 ? ret : 0;
}

static unsigned int rt5509_io_read(struct snd_soc_component *component,
				   unsigned int reg)
{
	struct rt5509_priv *rt = snd_soc_component_get_drvdata(component);
	u32 val = 0;
	int ret;

	ret = rt5509_i2c_read_reg(rt, reg, &val);
	return ret < 0 ? 0 : val;
}

static int rt5509_io_write(struct snd_soc_component *component,
			   unsigned int reg, unsigned int val)
{
	struct rt5509_priv *rt = snd_soc_component_get_drvdata(component);

	return rt5509_i2c_write_reg(rt, reg, val);
}

static int rt5509_power_on(struct rt5509_priv *rt, bool en)
{
	u32 val = 0;
	int ret;

	ret = rt5509_i2c_read_reg(rt, RT5509_REG_CHIPEN, &val);
	if (ret < 0)
		return ret;

	if (en)
		val &= ~RT5509_CHIPPD_ENMASK;
	else
		val |= RT5509_CHIPPD_ENMASK;

	ret = rt5509_i2c_write_reg(rt, RT5509_REG_CHIPEN, val);
	msleep(1);
	return ret;
}

static int rt5509_set_bias_level(struct snd_soc_component *component,
				 enum snd_soc_bias_level level)
{
	struct rt5509_priv *rt = snd_soc_component_get_drvdata(component);
	struct snd_soc_dapm_context *dapm = snd_soc_component_get_dapm(component);
	enum snd_soc_bias_level cur = snd_soc_dapm_get_bias_level(dapm);
	int ret = 0;

	switch (level) {
	case SND_SOC_BIAS_ON:
	case SND_SOC_BIAS_PREPARE:
		break;
	case SND_SOC_BIAS_STANDBY:
		if (cur != SND_SOC_BIAS_OFF)
			break;
		ret = rt5509_power_on(rt, true);
		if (ret < 0)
			return ret;
		snd_soc_component_update_bits(component, RT5509_REG_DSPKCONF5,
					      RT5509_VBG_ENMASK, RT5509_VBG_ENMASK);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKEN1,
					      RT5509_BIAS_ENMASK, RT5509_BIAS_ENMASK);
		snd_soc_component_write(component, RT5509_REG_BST_MODE, rt->mode_store);
		break;
	case SND_SOC_BIAS_OFF:
		if (cur == SND_SOC_BIAS_OFF)
			break;
		rt->mode_store = snd_soc_component_read(component, RT5509_REG_BST_MODE);
		snd_soc_component_update_bits(component, RT5509_REG_BST_MODE, 0x03, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKEN1,
					      RT5509_BIAS_ENMASK, 0);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKCONF5,
					      RT5509_VBG_ENMASK, 0);
		snd_soc_component_read(component, RT5509_REG_INTERRUPT);
		ret = rt5509_power_on(rt, false);
		break;
	default:
		return -EINVAL;
	}

	return ret;
}

static int rt5509_clk_event(struct snd_soc_dapm_widget *w,
			    struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *component = snd_soc_dapm_to_component(w->dapm);
	unsigned int val;

	if (event != SND_SOC_DAPM_PRE_PMU)
		return 0;

	val = snd_soc_component_read(component, RT5509_REG_OTPCONF);
	if (val & 0x60) {
		dev_err(component->dev, "MTP check fail: 0x%x\n", val & 0x60);
		return -EINVAL;
	}

	return snd_soc_component_update_bits(component, RT5509_REG_CLKEN1, 0x40, 0x00);
}

static int rt5509_boost_event(struct snd_soc_dapm_widget *w,
			      struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *component = snd_soc_dapm_to_component(w->dapm);
	struct rt5509_priv *rt = snd_soc_component_get_drvdata(component);

	switch (event) {
	case SND_SOC_DAPM_PRE_PMU:
		snd_soc_component_update_bits(component, RT5509_REG_DSPKVMID,
					      RT5509_VMID_ENMASK, RT5509_VMID_ENMASK);
		snd_soc_component_update_bits(component, RT5509_REG_CHIPEN,
					      RT5509_TRIWAVE_ENMASK, RT5509_TRIWAVE_ENMASK);
		msleep(1);
		snd_soc_component_update_bits(component, RT5509_REG_MSKFLAG, 0x3f, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_BSTTM, 0x40, 0x40);
		snd_soc_component_update_bits(component, RT5509_REG_OCPOTPEN, 0x03, 0x03);
		snd_soc_component_write(component, RT5509_REG_OCPMAX, 0x7f);
		if (rt->chip_rev >= RT5509_CHIP_REVD)
			snd_soc_component_update_bits(component, RT5509_REG_OVPUVPCTRL,
						      0xe0, 0xe0);
		else
			snd_soc_component_update_bits(component, RT5509_REG_OVPUVPCTRL,
						      0x60, 0x60);
		snd_soc_component_update_bits(component, RT5509_REG_CLKEN1, 0x40, 0x40);
		snd_soc_component_write(component, RT5509_REG_DSPKCONF4, 0xd9);
		snd_soc_component_update_bits(component, RT5509_REG_MSKFLAG, 0x3f, 0x3f);
		snd_soc_component_update_bits(component, RT5509_REG_BLOCKREF1, 0x0300, 0x0100);
		snd_soc_component_update_bits(component, RT5509_REG_MTPFLOWA, 0x10, 0x10);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKEN1,
					      RT5509_BUF_ENMASK, RT5509_BUF_ENMASK);
		snd_soc_component_update_bits(component, RT5509_REG_AMPCONF, 0x80, 0x80);
		snd_soc_component_update_bits(component, RT5509_REG_VBATSENSE, 0x20, 0x20);
		if (rt->chip_rev >= RT5509_CHIP_REVD)
			snd_soc_component_update_bits(component, RT5509_REG_BIASRESISTOR,
						      0x0001, 0x0000);
		msleep(6);
		snd_soc_component_update_bits(component, RT5509_REG_AMPCONF, 0x38, 0x38);
		rt->mode_store = snd_soc_component_read(component, RT5509_REG_BST_MODE);
		snd_soc_component_update_bits(component, RT5509_REG_BST_MODE, 0x03, 0x01);
		snd_soc_component_write(component, RT5509_REG_ISENSE_CTRL, 0x97);
		snd_soc_component_update_bits(component, RT5509_REG_MTPFLOWA, 0x04, 0x04);
		msleep(1);
		break;
	case SND_SOC_DAPM_POST_PMU:
		msleep(11);
		snd_soc_component_update_bits(component, RT5509_REG_PILOTNISENSE, 0x07, 0x03);
		if (rt->chip_rev >= RT5509_CHIP_REVD)
			snd_soc_component_update_bits(component, RT5509_REG_MTPFLOWA, 0x01, 0x01);
		snd_soc_component_update_bits(component, RT5509_REG_BST_MODE,
					      0x03, rt->mode_store);
		snd_soc_component_update_bits(component, RT5509_REG_PILOTEN, 0x01, 0x01);
		break;
	case SND_SOC_DAPM_PRE_PMD:
		if (snd_soc_component_read(component, RT5509_REG_CHIPEN) & RT5509_SPKPROT_ENMASK) {
			snd_soc_component_update_bits(component, RT5509_REG_CHIPEN,
						      RT5509_SPKPROT_ENMASK, 0);
			snd_soc_component_update_bits(component, RT5509_REG_CHIPEN,
						      RT5509_SPKPROT_ENMASK, RT5509_SPKPROT_ENMASK);
		}
		snd_soc_component_update_bits(component, RT5509_REG_PILOTEN, 0x01, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_PILOTNISENSE, 0x07, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKCONF1, 0x20, 0x20);
		msleep(1);
		break;
	case SND_SOC_DAPM_POST_PMD:
		msleep(1);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKCONF1, 0x20, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_CHIPEN,
					      RT5509_SPKAMP_ENMASK, RT5509_SPKAMP_ENMASK);
		msleep(11);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKCONF1, 0x20, 0x20);
		msleep(1);
		snd_soc_component_update_bits(component, RT5509_REG_CHIPEN,
					      RT5509_SPKAMP_ENMASK, 0);
		msleep(1);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKCONF1, 0x20, 0x00);
		msleep(1);
		snd_soc_component_update_bits(component, RT5509_REG_MTPFLOWA, 0x05, 0x00);
		snd_soc_component_write(component, RT5509_REG_ISENSE_CTRL, 0x03);
		snd_soc_component_update_bits(component, RT5509_REG_AMPCONF, 0x38, 0x00);
		if (rt->chip_rev >= RT5509_CHIP_REVD)
			snd_soc_component_update_bits(component, RT5509_REG_BIASRESISTOR,
						      0x0001, 0x0001);
		snd_soc_component_update_bits(component, RT5509_REG_VBATSENSE, 0x20, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_AMPCONF, 0x80, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKEN1,
					      RT5509_BUF_ENMASK, 0);
		snd_soc_component_update_bits(component, RT5509_REG_MTPFLOWA, 0x10, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_BLOCKREF1, 0x0300, 0x0000);
		snd_soc_component_write(component, RT5509_REG_DSPKCONF4, 0x15);
		snd_soc_component_update_bits(component, RT5509_REG_OVPUVPCTRL, 0xe0, 0x00);
		snd_soc_component_write(component, RT5509_REG_OCPMAX, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_OCPOTPEN, 0x03, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_BSTTM, 0x40, 0x00);
		snd_soc_component_update_bits(component, RT5509_REG_CHIPEN,
					      RT5509_TRIWAVE_ENMASK, 0);
		snd_soc_component_update_bits(component, RT5509_REG_DSPKVMID,
					      RT5509_VMID_ENMASK, 0);
		break;
	default:
		break;
	}

	return 0;
}

static const DECLARE_TLV_DB_SCALE(dac_tlv, -12000, 50, 0);
static const struct snd_kcontrol_new rt5509_controls[] = {
	SOC_SINGLE_TLV("Speaker Digital Volume", RT5509_REG_DAGAIN, 0, 511, 0, dac_tlv),
};

static const struct snd_soc_dapm_widget rt5509_dapm_widgets[] = {
	SND_SOC_DAPM_DAC("DAC", NULL, SND_SOC_NOPM, 0, 0),
	SND_SOC_DAPM_PGA("PGA", SND_SOC_NOPM, 0, 0, NULL, 0),
	SND_SOC_DAPM_OUT_DRV_E("BOOST", RT5509_REG_CHIPEN, RT5509_SPKAMP_ENSHFT, 0,
			       NULL, 0, rt5509_boost_event,
			       SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			       SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),
	SND_SOC_DAPM_SUPPLY("CLK", RT5509_REG_PLLCONF1, 0, 1,
			    rt5509_clk_event, SND_SOC_DAPM_PRE_PMU),
	SND_SOC_DAPM_OUTPUT("OUT"),
};

static const struct snd_soc_dapm_route rt5509_dapm_routes[] = {
	{ "DAC", NULL, "AIF1 Playback" },
	{ "DAC", NULL, "CLK" },
	{ "PGA", NULL, "DAC" },
	{ "BOOST", NULL, "PGA" },
	{ "OUT", NULL, "BOOST" },
};

static int rt5509_component_probe(struct snd_soc_component *component)
{
	struct rt5509_priv *rt = snd_soc_component_get_drvdata(component);
	const struct rt5509_reg_cfg *cfg;
	size_t cfg_len, i;
	u32 vtemp, tc_sense;
	int ret;

	ret = rt5509_power_on(rt, true);
	if (ret < 0)
		return ret;

	if (rt->chip_rev >= RT5509_CHIP_REVD) {
		cfg = revd_general_config;
		cfg_len = ARRAY_SIZE(revd_general_config);
	} else if (rt->chip_rev >= RT5509_CHIP_REVC) {
		cfg = revc_general_config;
		cfg_len = ARRAY_SIZE(revc_general_config);
	} else {
		cfg = general_config;
		cfg_len = ARRAY_SIZE(general_config);
	}

	for (i = 0; i < cfg_len; i++) {
		ret = snd_soc_component_write(component, cfg[i].reg, cfg[i].val);
		if (ret < 0)
			return ret;
	}

	/* Perform internal temperature-sense OTP fixup */
	snd_soc_component_update_bits(component, RT5509_REG_MTPFLOWB, 0x40, 0x40);
	snd_soc_component_write(component, RT5509_REG_OTPCONF, 0x82);
	snd_soc_component_write(component, RT5509_REG_OTPCONF, 0x00);
	snd_soc_component_update_bits(component, RT5509_REG_MTPFLOWB, 0x40, 0x00);
	vtemp = snd_soc_component_read(component, RT5509_REG_VTEMP_TRIM) & 0xffff;
	if (vtemp < 0x4250) {
		tc_sense = 0xffff;
	} else {
		tc_sense = (1073741824U / vtemp * (273 - 40) / (265 - 40)) << 1;
		if (tc_sense & 0x10000)
			tc_sense = (tc_sense & 0xffff) + 1;
		tc_sense &= 0xffff;
	}
	snd_soc_component_write(component, RT5509_REG_TCOEFF, tc_sense);

	/* Ensure AIF1/I2S1 path selected and enter low-power standby */
	snd_soc_component_update_bits(component, RT5509_REG_I2SSEL, 0x03, 0x00);
	rt5509_set_bias_level(component, SND_SOC_BIAS_OFF);
	return 0;
}

static const struct snd_soc_component_driver rt5509_component_driver = {
	.probe = rt5509_component_probe,
	.controls = rt5509_controls,
	.num_controls = ARRAY_SIZE(rt5509_controls),
	.dapm_widgets = rt5509_dapm_widgets,
	.num_dapm_widgets = ARRAY_SIZE(rt5509_dapm_widgets),
	.dapm_routes = rt5509_dapm_routes,
	.num_dapm_routes = ARRAY_SIZE(rt5509_dapm_routes),
	.set_bias_level = rt5509_set_bias_level,
	.idle_bias_on = false,
	.read = rt5509_io_read,
	.write = rt5509_io_write,
};

static int rt5509_aif_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	u8 regval = 0;

	switch (fmt & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAIFMT_I2S:
		regval = RT5509_AUDFMT_I2S << RT5509_AUDFMT_SHFT;
		break;
	case SND_SOC_DAIFMT_LEFT_J:
		regval = RT5509_AUDFMT_LEFTJ << RT5509_AUDFMT_SHFT;
		break;
	case SND_SOC_DAIFMT_RIGHT_J:
		regval = RT5509_AUDFMT_RIGHTJ << RT5509_AUDFMT_SHFT;
		break;
	case SND_SOC_DAIFMT_DSP_A:
		regval = RT5509_DSP_MODEA << RT5509_DSPMODE_SHFT;
		break;
	case SND_SOC_DAIFMT_DSP_B:
		regval = RT5509_DSP_MODEB << RT5509_DSPMODE_SHFT;
		break;
	default:
		return -EINVAL;
	}

	return snd_soc_component_update_bits(dai->component, RT5509_REG_AUDFMT,
					     RT5509_DSPMODE_MASK | RT5509_AUDFMT_MASK,
					     regval);
}

static int rt5509_aif_hw_params(struct snd_pcm_substream *substream,
				struct snd_pcm_hw_params *params,
				struct snd_soc_dai *dai)
{
	struct rt5509_priv *rt = snd_soc_component_get_drvdata(dai->component);
	unsigned int rate = params_rate(params);
	snd_pcm_format_t format = params_format(params);
	u8 sr_reg = 0, fmt_reg = 0, word_len = 0;
	u32 pll_div = 0;
	int ret;

	switch (format) {
	case SNDRV_PCM_FORMAT_S16_LE:
		sr_reg |= RT5509_BCKMODE_32FS << RT5509_BCKMODE_SHFT;
		fmt_reg |= RT5509_AUDBIT_16 << RT5509_AUDBIT_SHFT;
		pll_div = 0x00100000;
		word_len = 64;
		break;
	case SNDRV_PCM_FORMAT_S24_LE:
	case SNDRV_PCM_FORMAT_S32_LE:
		sr_reg |= RT5509_BCKMODE_64FS << RT5509_BCKMODE_SHFT;
		fmt_reg |= RT5509_AUDBIT_24 << RT5509_AUDBIT_SHFT;
		pll_div = 0x00080000;
		word_len = 96;
		break;
	default:
		return -EINVAL;
	}

	switch (rate) {
	case 8000:
		sr_reg |= RT5509_SRMODE_8K << RT5509_SRMODE_SHFT;
		pll_div *= 6;
		break;
	case 16000:
		sr_reg |= RT5509_SRMODE_16K << RT5509_SRMODE_SHFT;
		pll_div *= 3;
		break;
	case 32000:
		sr_reg |= RT5509_SRMODE_32K << RT5509_SRMODE_SHFT;
		pll_div = (pll_div * 3) >> 1;
		break;
	case 44100:
	case 48000:
		sr_reg |= RT5509_SRMODE_48K << RT5509_SRMODE_SHFT;
		break;
	case 96000:
		sr_reg |= RT5509_SRMODE_96K << RT5509_SRMODE_SHFT;
		pll_div >>= 1;
		break;
	default:
		return -EINVAL;
	}

	if (rt->tdm_mode)
		pll_div >>= 1;

	ret = snd_soc_component_update_bits(dai->component, RT5509_REG_AUDSR,
					    RT5509_BCKMODE_MASK | RT5509_SRMODE_MASK,
					    sr_reg);
	if (ret < 0)
		return ret;

	ret = snd_soc_component_update_bits(dai->component, RT5509_REG_AUDFMT,
					    RT5509_AUDBIT_MASK, fmt_reg);
	if (ret < 0)
		return ret;

	ret = snd_soc_component_write(dai->component, RT5509_REG_PLLDIVISOR, pll_div);
	if (ret < 0)
		return ret;

	return snd_soc_component_write(dai->component, RT5509_REG_DMGFLAG, word_len);
}

static const struct snd_soc_dai_ops rt5509_dai_ops = {
	.set_fmt = rt5509_aif_set_fmt,
	.hw_params = rt5509_aif_hw_params,
};

#define RT5509_RATES	SNDRV_PCM_RATE_8000_96000
#define RT5509_FORMATS	(SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE | \
			 SNDRV_PCM_FMTBIT_S32_LE)

static struct snd_soc_dai_driver rt5509_dai[] = {
	{
		.name = "rt5509-aif1",
		.playback = {
			.stream_name = "AIF1 Playback",
			.channels_min = 1,
			.channels_max = 2,
			.rates = RT5509_RATES,
			.formats = RT5509_FORMATS,
		},
		.ops = &rt5509_dai_ops,
	},
};

static int rt5509_i2c_probe(struct i2c_client *client)
{
	struct rt5509_priv *rt;
	u32 val = 0;
	int ret;

	rt = devm_kzalloc(&client->dev, sizeof(*rt), GFP_KERNEL);
	if (!rt)
		return -ENOMEM;

	rt->i2c = client;
	rt->dev = &client->dev;
	mutex_init(&rt->io_lock);
	i2c_set_clientdata(client, rt);

	ret = rt5509_power_on(rt, true);
	if (ret < 0)
		return ret;

	ret = rt5509_i2c_read_reg(rt, RT5509_REG_SWRESET, &val);
	if (ret < 0)
		return ret;
	rt5509_i2c_write_reg(rt, RT5509_REG_SWRESET, val | RT5509_SWRST_MASK);
	msleep(30);

	ret = rt5509_power_on(rt, true);
	if (ret < 0)
		return ret;

	ret = rt5509_i2c_read_reg(rt, RT5509_REG_CHIPREV, &val);
	if (ret < 0)
		return ret;
	if ((val & RT5509_CHIPID_MASK) != RT5509_CHIP_ID)
		return -ENODEV;

	rt->chip_rev = val & RT5509_CHIPREV_MASK;
	rt5509_i2c_read_reg(rt, RT5509_REG_CHIPEN, &val);
	rt5509_i2c_write_reg(rt, RT5509_REG_CHIPEN, val & ~RT5509_TRIWAVE_ENMASK);
	rt5509_power_on(rt, false);

	return devm_snd_soc_register_component(&client->dev,
					       &rt5509_component_driver,
					       rt5509_dai, ARRAY_SIZE(rt5509_dai));
}

static const struct i2c_device_id rt5509_id[] = {
	{ "rt5509", 0 },
	{ }
};
MODULE_DEVICE_TABLE(i2c, rt5509_id);

static const struct of_device_id rt5509_of_match[] = {
	{ .compatible = "richtek,rt5509" },
	{ }
};
MODULE_DEVICE_TABLE(of, rt5509_of_match);

static struct i2c_driver rt5509_i2c_driver = {
	.driver = {
		.name = "rt5509",
		.of_match_table = rt5509_of_match,
	},
	.probe = rt5509_i2c_probe,
	.id_table = rt5509_id,
};
module_i2c_driver(rt5509_i2c_driver);

MODULE_DESCRIPTION("Richtek RT5509 Smart Amplifier ASoC Codec Driver");
MODULE_LICENSE("GPL");
