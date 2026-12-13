// SPDX-License-Identifier: GPL-2.0
/*
 * MediaTek MT6357 PMIC ACCDET 3.5mm headset jack detection driver.
 * Uses the PMIC's internal ACCDET_EINT0 comparator and AUXADC channel
 * (no AP GPIO EINT required, matching Samsung Galaxy A04e / SM-A042F).
 */

#include <linux/delay.h>
#include <linux/iio/consumer.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/iopoll.h>
#include <linux/mfd/mt6357/core.h>
#include <linux/mfd/mt6357/registers.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/workqueue.h>
#include <sound/jack.h>
#include <sound/soc.h>

#include "mt6357-accdet.h"

/* MT6357_AUD_TOP_CKPDN_CON0 */
#define RG_ACCDET_CK_PDN			BIT(0)

/* MT6357_AUD_TOP_RST_CON0 */
#define RG_ACCDET_RST				BIT(1)

/* MT6357_AUDENC_ANA_CON6 */
#define RG_AUDSPARE_FSTDSCHRG_ANALOG_DIR_EN	BIT(5)
#define RG_AUDSPARE_FSTDSCHRG_IMPR_EN		BIT(7)

/* MT6357_AUDENC_ANA_CON9 */
#define RG_AUDMICBIAS1VREF_SHIFT		4
#define RG_AUDMICBIAS1VREF_MASK			GENMASK(6, 4)

/* MT6357_AUDENC_ANA_CON10 (HS04 / A04e ACC mode 1) */
#define RG_ACCDET_MODE_ANA11_MODE1		0x1c07

/* MT6357_ACCDET_CON1 */
#define ACCDET_EN				BIT(0)
#define ACCDET_SEQ_INIT				BIT(1)
#define ACCDET_EINT0_EN				BIT(2)
#define ACCDET_EINT0_SEQ_INIT			BIT(3)

/* MT6357_ACCDET_CON2 */
#define ACCDET_CMP_PWM_EN_MASK			GENMASK(2, 0)
#define ACCDET_EINT0_PWM_EN			BIT(3)
#define ACCDET_CMP_PWM_IDLE_MASK		GENMASK(10, 8)
#define ACCDET_EINT0_PWM_IDLE			BIT(11)

/* MT6357_ACCDET_CON12 */
#define ACCDET_IRQ_STATUS			BIT(0)
#define ACCDET_EINT0_IRQ_STATUS			BIT(2)
#define ACCDET_IRQ_CLR				BIT(8)
#define ACCDET_EINT0_IRQ_CLR			BIT(10)
#define ACCDET_EINT0_IRQ_POLARITY		BIT(14)

/* MT6357_ACCDET_CON14 */
#define ACCDET_MEM_IN_SHIFT			6
#define ACCDET_MEM_IN_MASK			GENMASK(7, 6)

/* MT6357_ACCDET_CON15 */
#define ACCDET_EINT0_DEBOUNCE_SHIFT		3
#define ACCDET_EINT0_DEBOUNCE_MASK		GENMASK(6, 3)
#define ACCDET_EINT0_PWM_THRESH_SHIFT		8
#define ACCDET_EINT0_PWM_THRESH_MASK		GENMASK(10, 8)
#define ACCDET_EINT0_PWM_WIDTH_SHIFT		12
#define ACCDET_EINT0_PWM_WIDTH_MASK		GENMASK(13, 12)

#define ACCDET_EINT0_DEB_OUT_012		0x01
#define ACCDET_EINT0_DEB_IN_256			0x0e

/* MT6357_ACCDET_CON18 */
#define ACCDET_EINT0_CUR_IN			BIT(8)
#define ACCDET_EINT0_MEM_IN			BIT(10)

/* MT6357_ACCDET_CON24 */
#define ACCDET_HWMODE_SEL			BIT(2)
#define ACCDET_FAST_DISCHARGE			BIT(4)

struct mt6357_accdet {
	struct device *dev;
	struct regmap *regmap;
	struct iio_channel *auxadc;
	struct snd_soc_jack *jack;
	struct mutex lock;
	struct delayed_work detect_work;
	int eint0_irq;
	u32 mic_vol;
	u32 min_4pole_mv;
	u32 max_4pole_mv;
	bool plugged;
	int jack_status;
};

static void mt6357_accdet_clear_eint0_irq(struct mt6357_accdet *priv)
{
	unsigned int val = 0;

	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON12,
			   ACCDET_EINT0_IRQ_CLR, ACCDET_EINT0_IRQ_CLR);
	regmap_read_poll_timeout(priv->regmap, MT6357_ACCDET_CON12, val,
				 !(val & ACCDET_EINT0_IRQ_STATUS), 50, 2000);
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON12,
			   ACCDET_EINT0_IRQ_CLR, 0);
}

static void mt6357_accdet_set_eint0_debounce(struct mt6357_accdet *priv, u32 deb)
{
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON15,
			   ACCDET_EINT0_DEBOUNCE_MASK,
			   deb << ACCDET_EINT0_DEBOUNCE_SHIFT);
}

static void mt6357_accdet_set_bias(struct mt6357_accdet *priv, bool enable)
{
	if (enable) {
		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON1,
				   ACCDET_SEQ_INIT, ACCDET_SEQ_INIT);
		usleep_range(2000, 3000);
		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON1,
				   ACCDET_SEQ_INIT, 0);
		usleep_range(1000, 1500);

		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON2,
				   ACCDET_CMP_PWM_IDLE_MASK | ACCDET_CMP_PWM_EN_MASK,
				   ACCDET_CMP_PWM_IDLE_MASK | ACCDET_CMP_PWM_EN_MASK);
		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON1,
				   ACCDET_EN, ACCDET_EN);
	} else {
		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON1,
				   ACCDET_EN, 0);
		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON2,
				   ACCDET_CMP_PWM_IDLE_MASK | ACCDET_CMP_PWM_EN_MASK, 0);
	}
}

static void mt6357_accdet_report(struct mt6357_accdet *priv, int status)
{
	priv->jack_status = status;
	if (priv->jack)
		snd_soc_jack_report(priv->jack, status, SND_JACK_HEADSET);
}

static void mt6357_accdet_detect_work(struct work_struct *work)
{
	struct mt6357_accdet *priv =
		container_of(to_delayed_work(work), struct mt6357_accdet, detect_work);
	int status = 0;
	int mv = -1;
	unsigned int ab = 0;

	mutex_lock(&priv->lock);
	if (!priv->plugged) {
		mt6357_accdet_set_bias(priv, false);
		mt6357_accdet_report(priv, 0);
		dev_info(priv->dev, "3.5mm jack PlugOut\n");
		mutex_unlock(&priv->lock);
		return;
	}

	/* Power micbias briefly to classify 3-pole headphone vs 4-pole headset */
	mt6357_accdet_set_bias(priv, true);
	msleep(160);

	if (!IS_ERR_OR_NULL(priv->auxadc) &&
	    !iio_read_channel_processed(priv->auxadc, &mv)) {
		if (mv >= priv->min_4pole_mv && mv <= priv->max_4pole_mv)
			status = SND_JACK_HEADSET;
		else
			status = SND_JACK_HEADPHONE;
	} else {
		regmap_read(priv->regmap, MT6357_ACCDET_CON14, &ab);
		ab = (ab & ACCDET_MEM_IN_MASK) >> ACCDET_MEM_IN_SHIFT;
		status = (ab == 0x1) ? SND_JACK_HEADSET : SND_JACK_HEADPHONE;
	}

	/* Disable micbias PWM when 3-pole headphones are attached */
	if (status == SND_JACK_HEADPHONE)
		mt6357_accdet_set_bias(priv, false);

	mt6357_accdet_report(priv, status);
	dev_info(priv->dev, "3.5mm jack PlugIn: %s (auxadc=%d mV, ab=%u)\n",
		 status == SND_JACK_HEADSET ? "HEADSET (4-pole)" : "HEADPHONE (3-pole)",
		 mv, ab);
	mutex_unlock(&priv->lock);
}

static irqreturn_t mt6357_accdet_eint0_irq(int irq, void *data)
{
	struct mt6357_accdet *priv = data;
	unsigned int con12 = 0, con18 = 0;

	regmap_read(priv->regmap, MT6357_ACCDET_CON12, &con12);
	regmap_read(priv->regmap, MT6357_ACCDET_CON18, &con18);
	if (!(con12 & ACCDET_EINT0_IRQ_STATUS))
		return IRQ_NONE;

	mutex_lock(&priv->lock);
	if (!priv->plugged) {
		/* Transitioned to plugged-in: reverse polarity to detect plug-out */
		priv->plugged = true;
		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON12,
				   ACCDET_EINT0_IRQ_POLARITY,
				   ACCDET_EINT0_IRQ_POLARITY);
		mt6357_accdet_set_eint0_debounce(priv, ACCDET_EINT0_DEB_OUT_012);
	} else {
		/* Transitioned to plugged-out: restore active-low polarity for plug-in */
		priv->plugged = false;
		regmap_update_bits(priv->regmap, MT6357_ACCDET_CON12,
				   ACCDET_EINT0_IRQ_POLARITY, 0);
		mt6357_accdet_set_eint0_debounce(priv, ACCDET_EINT0_DEB_IN_256);
	}
	mt6357_accdet_clear_eint0_irq(priv);
	dev_info(priv->dev, "EINT0 IRQ: con12=0x%04x con18=0x%04x plugged=%d\n",
		 con12, con18, priv->plugged);
	mutex_unlock(&priv->lock);

	mod_delayed_work(system_wq, &priv->detect_work, msecs_to_jiffies(20));
	return IRQ_HANDLED;
}

static void mt6357_accdet_hw_init(struct mt6357_accdet *priv)
{
	/* Ungate ACCDET 32K clock */
	regmap_update_bits(priv->regmap, MT6357_AUD_TOP_CKPDN_CON0,
			   RG_ACCDET_CK_PDN, 0);

	/* Pulse ACCDET reset */
	regmap_update_bits(priv->regmap, MT6357_AUD_TOP_RST_CON0,
			   RG_ACCDET_RST, RG_ACCDET_RST);
	regmap_update_bits(priv->regmap, MT6357_AUD_TOP_RST_CON0,
			   RG_ACCDET_RST, 0);

	/* Sequence init */
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON1,
			   ACCDET_SEQ_INIT, ACCDET_SEQ_INIT);
	usleep_range(2000, 3000);
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON1,
			   ACCDET_SEQ_INIT, 0);
	usleep_range(1000, 1500);

	/* PWM & debounce defaults from stock mt6357.dtsi */
	regmap_write(priv->regmap, MT6357_ACCDET_CON3, 0x4ff);
	regmap_write(priv->regmap, MT6357_ACCDET_CON4, 0x4ff);
	regmap_write(priv->regmap, MT6357_ACCDET_CON5, (1 << 15) | 0x1f0);
	regmap_write(priv->regmap, MT6357_ACCDET_CON6, 0x800);
	regmap_write(priv->regmap, MT6357_ACCDET_CON7, 0x800);
	regmap_write(priv->regmap, MT6357_ACCDET_CON9, 0x20);
	regmap_write(priv->regmap, MT6357_ACCDET_CON10, 0x44);

	/* MICBIAS1 voltage (6 = 2.5V/2.6V) */
	regmap_update_bits(priv->regmap, MT6357_AUDENC_ANA_CON9,
			   RG_AUDMICBIAS1VREF_MASK,
			   (priv->mic_vol & 0x7) << RG_AUDMICBIAS1VREF_SHIFT);

	/* HS04 ACCDET analog mode 1 (0x1c07) */
	regmap_update_bits(priv->regmap, MT6357_AUDENC_ANA_CON10,
			   RG_ACCDET_MODE_ANA11_MODE1,
			   RG_ACCDET_MODE_ANA11_MODE1);

	/* Enable analog fast discharge */
	regmap_update_bits(priv->regmap, MT6357_AUDENC_ANA_CON6,
			   RG_AUDSPARE_FSTDSCHRG_IMPR_EN |
			   RG_AUDSPARE_FSTDSCHRG_ANALOG_DIR_EN,
			   RG_AUDSPARE_FSTDSCHRG_IMPR_EN |
			   RG_AUDSPARE_FSTDSCHRG_ANALOG_DIR_EN);

	/* SW mode + fast discharge */
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON24,
			   ACCDET_HWMODE_SEL | ACCDET_FAST_DISCHARGE,
			   ACCDET_FAST_DISCHARGE);

	/* EINT0 PWM width=2, thresh=6, plug-in debounce=256ms */
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON15,
			   ACCDET_EINT0_PWM_THRESH_MASK |
			   ACCDET_EINT0_PWM_WIDTH_MASK |
			   ACCDET_EINT0_DEBOUNCE_MASK,
			   (6 << ACCDET_EINT0_PWM_THRESH_SHIFT) |
			   (2 << ACCDET_EINT0_PWM_WIDTH_SHIFT) |
			   (ACCDET_EINT0_DEB_IN_256 << ACCDET_EINT0_DEBOUNCE_SHIFT));

	/* Active-low plug-in polarity (headset-eint-level-pol = <8>) */
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON12,
			   ACCDET_EINT0_IRQ_POLARITY, 0);
	mt6357_accdet_clear_eint0_irq(priv);

	/* Enable EINT0 PWM and comparator */
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON2,
			   ACCDET_EINT0_PWM_EN | ACCDET_EINT0_PWM_IDLE,
			   ACCDET_EINT0_PWM_EN | ACCDET_EINT0_PWM_IDLE);
	regmap_update_bits(priv->regmap, MT6357_ACCDET_CON1,
			   ACCDET_EINT0_EN, ACCDET_EINT0_EN);
}

int mt6357_accdet_enable_jack_detect(struct snd_soc_component *comp,
				     struct snd_soc_jack *jack)
{
	struct mt6357_accdet *priv = snd_soc_component_get_drvdata(comp);

	if (!priv || !jack)
		return -EINVAL;

	mutex_lock(&priv->lock);
	priv->jack = jack;
	snd_soc_jack_report(priv->jack, priv->jack_status, SND_JACK_HEADSET);
	mutex_unlock(&priv->lock);

	dev_info(priv->dev, "Bound to ALSA Headset Jack (initial status=0x%x)\n",
		 priv->jack_status);
	return 0;
}
EXPORT_SYMBOL_GPL(mt6357_accdet_enable_jack_detect);

static const struct snd_soc_component_driver mt6357_accdet_soc_driver = {
	.name = "mt6357-accdet",
};

static int mt6357_accdet_probe(struct platform_device *pdev)
{
	struct mt6397_chip *mt6397 = dev_get_drvdata(pdev->dev.parent);
	struct mt6357_accdet *priv;
	int ret;

	priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = &pdev->dev;
	priv->regmap = mt6397->regmap;
	mutex_init(&priv->lock);
	INIT_DELAYED_WORK(&priv->detect_work, mt6357_accdet_detect_work);

	priv->mic_vol = 6;
	priv->min_4pole_mv = 591;
	priv->max_4pole_mv = 1680;
	of_property_read_u32(pdev->dev.of_node, "accdet-mic-vol", &priv->mic_vol);

	priv->auxadc = devm_iio_channel_get(&pdev->dev, "pmic_accdet");
	if (IS_ERR(priv->auxadc)) {
		if (PTR_ERR(priv->auxadc) == -EPROBE_DEFER)
			return -EPROBE_DEFER;
		dev_warn(&pdev->dev, "pmic_accdet AUXADC unavailable (%ld), using comparator fallback\n",
			 PTR_ERR(priv->auxadc));
		priv->auxadc = NULL;
	}

	platform_set_drvdata(pdev, priv);

	ret = devm_snd_soc_register_component(&pdev->dev,
					      &mt6357_accdet_soc_driver,
					      NULL, 0);
	if (ret)
		return ret;

	priv->eint0_irq = platform_get_irq_byname(pdev, "accdet_eint0");
	if (priv->eint0_irq < 0)
		return priv->eint0_irq;

	mt6357_accdet_hw_init(priv);

	ret = devm_request_threaded_irq(&pdev->dev, priv->eint0_irq,
					NULL, mt6357_accdet_eint0_irq,
					IRQF_TRIGGER_HIGH | IRQF_ONESHOT,
					"mt6357-accdet-eint0", priv);
	if (ret) {
		dev_err(&pdev->dev, "Failed to request EINT0 IRQ %d: %d\n",
			priv->eint0_irq, ret);
		return ret;
	}

	dev_info(&pdev->dev, "MT6357 PMIC ACCDET initialized (eint0_irq=%d, auxadc=%s)\n",
		 priv->eint0_irq, priv->auxadc ? "ok" : "fallback");
	return 0;
}

static void mt6357_accdet_remove(struct platform_device *pdev)
{
	struct mt6357_accdet *priv = platform_get_drvdata(pdev);

	cancel_delayed_work_sync(&priv->detect_work);
}

static const struct of_device_id mt6357_accdet_of_match[] = {
	{ .compatible = "mediatek,mt6357-accdet" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6357_accdet_of_match);

static struct platform_driver mt6357_accdet_driver = {
	.probe = mt6357_accdet_probe,
	.remove = mt6357_accdet_remove,
	.driver = {
		.name = "mt6357-accdet",
		.of_match_table = mt6357_accdet_of_match,
	},
};
module_platform_driver(mt6357_accdet_driver);

MODULE_DESCRIPTION("MediaTek MT6357 PMIC ACCDET 3.5mm jack driver");
MODULE_LICENSE("GPL");
