// SPDX-License-Identifier: GPL-2.0-only
/*
 * SGMICRO SGM41513 and Unisemi UPM6910 switching battery charger driver
 * for Samsung Galaxy A04e (SM-A042F).
 */

#include <linux/bitfield.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>

#define SGM_REG_00		0x00
#define SGM_HIZ_MASK		BIT(7)
#define SGM_IINLIM_MASK		GENMASK(4, 0)

#define SGM_REG_01		0x01
#define SGM_WDT_RST		BIT(6)
#define SGM_OTG_EN		BIT(5)
#define SGM_CHG_EN		BIT(4)

#define SGM_REG_02		0x02
#define SGM_ICHG_MASK		GENMASK(5, 0)

#define SGM_REG_03		0x03
#define SGM_IPRECHG_MASK	GENMASK(7, 4)
#define SGM_ITERM_MASK		GENMASK(3, 0)

#define SGM_REG_04		0x04
#define SGM_VREG_MASK		GENMASK(7, 3)

#define SGM_REG_05		0x05
#define SGM_TERM_EN		BIT(7)
#define SGM_WDT_MASK		GENMASK(5, 4)

#define SGM_REG_06		0x06
#define SGM_VINDPM_MASK		GENMASK(3, 0)

#define SGM_REG_07		0x07
#define SGM_REG_08		0x08
#define SGM_VBUS_STAT_MASK	GENMASK(7, 5)
#define SGM_CHG_STAT_MASK	GENMASK(4, 3)
#define SGM_PG_STAT		BIT(2)

#define SGM_REG_0A		0x0A
#define SGM_REG_0B		0x0B
#define SGM_PN_MASK		GENMASK(6, 3)

struct sgm41513_drvdata {
	bool is_upm6910;
	u8 expected_pn;
};

struct sgm41513_chip {
	struct device *dev;
	struct regmap *regmap;
	struct power_supply *psy;
	const struct sgm41513_drvdata *drv;
	struct mutex lock;
	u32 ichg_ma;
	u32 iinlim_ma;
	u32 vreg_mv;
};

static const struct regmap_config sgm41513_regmap_cfg = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0x0f,
};

static u8 sgm41513_encode_ichg(u32 ma)
{
	ma = clamp_t(u32, ma, 0, 3000);
	if (ma < 40)
		return ma / 5;
	if (ma < 130)
		return 8 + (ma - 40) / 10;
	if (ma < 300)
		return 16 + (ma - 110) / 20;
	if (ma < 540)
		return 24 + (ma - 300) / 30;
	if (ma < 1500)
		return 32 + (ma - 540) / 60;
	return 48 + (ma - 1500) / 120;
}

static u8 sgm41513_encode_iinlim(u32 ma)
{
	ma = clamp_t(u32, ma, 100, 3200);
	return (ma - 100) / 100;
}

static u8 sgm41513_encode_vreg(u32 mv)
{
	mv = clamp_t(u32, mv, 3856, 4624);
	return (mv - 3856) / 32;
}

static int sgm41513_set_ichg(struct sgm41513_chip *chip, u32 ma)
{
	u8 reg;

	if (chip->drv->is_upm6910)
		reg = clamp_t(u32, ma / 60, 0, 0x3f);
	else
		reg = sgm41513_encode_ichg(ma);
	chip->ichg_ma = ma;
	return regmap_update_bits(chip->regmap, SGM_REG_02, SGM_ICHG_MASK, reg);
}

static int sgm41513_get_property(struct power_supply *psy,
				 enum power_supply_property psp,
				 union power_supply_propval *val)
{
	struct sgm41513_chip *chip = power_supply_get_drvdata(psy);
	unsigned int st = 0, ctrl = 0;
	int ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		ret = regmap_read(chip->regmap, SGM_REG_08, &st);
		if (ret)
			return ret;
		val->intval = !!(st & SGM_PG_STAT);
		return 0;
	case POWER_SUPPLY_PROP_STATUS:
		ret = regmap_read(chip->regmap, SGM_REG_08, &st);
		if (ret)
			return ret;
		switch (FIELD_GET(SGM_CHG_STAT_MASK, st)) {
		case 1:
		case 2:
			val->intval = POWER_SUPPLY_STATUS_CHARGING;
			break;
		case 3:
			val->intval = POWER_SUPPLY_STATUS_FULL;
			break;
		default:
			val->intval = (st & SGM_PG_STAT) ?
				      POWER_SUPPLY_STATUS_NOT_CHARGING :
				      POWER_SUPPLY_STATUS_DISCHARGING;
			break;
		}
		return 0;
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		ret = regmap_read(chip->regmap, SGM_REG_08, &st);
		if (ret)
			return ret;
		switch (FIELD_GET(SGM_CHG_STAT_MASK, st)) {
		case 1:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_TRICKLE;
			break;
		case 2:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_FAST;
			break;
		default:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_NONE;
			break;
		}
		return 0;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		val->intval = chip->ichg_ma * 1000;
		return 0;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX:
		val->intval = chip->vreg_mv * 1000;
		return 0;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		val->intval = chip->iinlim_ma * 1000;
		return 0;
	case POWER_SUPPLY_PROP_USB_TYPE:
		ret = regmap_read(chip->regmap, SGM_REG_08, &st);
		if (ret)
			return ret;
		switch (FIELD_GET(SGM_VBUS_STAT_MASK, st)) {
		case 1:
			val->intval = POWER_SUPPLY_USB_TYPE_SDP;
			break;
		case 2:
			val->intval = POWER_SUPPLY_USB_TYPE_CDP;
			break;
		case 3:
			val->intval = POWER_SUPPLY_USB_TYPE_DCP;
			break;
		default:
			val->intval = POWER_SUPPLY_USB_TYPE_UNKNOWN;
			break;
		}
		return 0;
	case POWER_SUPPLY_PROP_HEALTH:
		ret = regmap_read(chip->regmap, SGM_REG_01, &ctrl);
		val->intval = ret ? POWER_SUPPLY_HEALTH_UNKNOWN : POWER_SUPPLY_HEALTH_GOOD;
		return 0;
	default:
		return -EINVAL;
	}
}

static int sgm41513_set_property(struct power_supply *psy,
				 enum power_supply_property psp,
				 const union power_supply_propval *val)
{
	struct sgm41513_chip *chip = power_supply_get_drvdata(psy);
	int ret;

	mutex_lock(&chip->lock);
	switch (psp) {
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		chip->iinlim_ma = clamp_t(u32, val->intval / 1000, 100, 3200);
		ret = regmap_update_bits(chip->regmap, SGM_REG_00, SGM_IINLIM_MASK,
					 sgm41513_encode_iinlim(chip->iinlim_ma));
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		ret = sgm41513_set_ichg(chip, val->intval / 1000);
		break;
	default:
		ret = -EINVAL;
		break;
	}
	mutex_unlock(&chip->lock);
	return ret;
}

static int sgm41513_prop_writeable(struct power_supply *psy,
				   enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT ||
	       psp == POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX;
}

static const enum power_supply_property sgm41513_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_USB_TYPE,
	POWER_SUPPLY_PROP_HEALTH,
};

static const struct power_supply_desc sgm41513_psy_desc = {
	.name = "sgm41513-charger",
	.type = POWER_SUPPLY_TYPE_USB,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
		     BIT(POWER_SUPPLY_USB_TYPE_SDP) |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP) |
		     BIT(POWER_SUPPLY_USB_TYPE_CDP),
	.properties = sgm41513_props,
	.num_properties = ARRAY_SIZE(sgm41513_props),
	.get_property = sgm41513_get_property,
	.set_property = sgm41513_set_property,
	.property_is_writeable = sgm41513_prop_writeable,
};

static int sgm41513_otg_enable(struct regulator_dev *rdev)
{
	return regmap_update_bits(rdev_get_regmap(rdev), SGM_REG_01, SGM_OTG_EN, SGM_OTG_EN);
}

static int sgm41513_otg_disable(struct regulator_dev *rdev)
{
	return regmap_update_bits(rdev_get_regmap(rdev), SGM_REG_01, SGM_OTG_EN, 0);
}

static int sgm41513_otg_is_enabled(struct regulator_dev *rdev)
{
	unsigned int val = 0;

	if (regmap_read(rdev_get_regmap(rdev), SGM_REG_01, &val))
		return 0;
	return !!(val & SGM_OTG_EN);
}

static const struct regulator_ops sgm41513_otg_ops = {
	.enable = sgm41513_otg_enable,
	.disable = sgm41513_otg_disable,
	.is_enabled = sgm41513_otg_is_enabled,
};

static const struct regulator_desc sgm41513_otg_desc = {
	.name = "usb-otg-vbus",
	.of_match = of_match_ptr("usb-otg-vbus"),
	.ops = &sgm41513_otg_ops,
	.type = REGULATOR_VOLTAGE,
	.owner = THIS_MODULE,
};

static irqreturn_t sgm41513_irq_thread(int irq, void *data)
{
	struct sgm41513_chip *chip = data;

	power_supply_changed(chip->psy);
	return IRQ_HANDLED;
}

static int sgm41513_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct sgm41513_chip *chip;
	struct power_supply_config psy_cfg = {};
	struct regulator_config rcfg = {};
	unsigned int reg0b = 0;
	int ret;

	chip = devm_kzalloc(dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->dev = dev;
	chip->drv = device_get_match_data(dev);
	mutex_init(&chip->lock);
	chip->regmap = devm_regmap_init_i2c(client, &sgm41513_regmap_cfg);
	if (IS_ERR(chip->regmap))
		return PTR_ERR(chip->regmap);

	ret = regmap_read(chip->regmap, SGM_REG_0B, &reg0b);
	if (ret)
		return -ENODEV;

	/* Disable watchdog during bring-up and apply A04e 4.38V / 2.0A defaults */
	chip->ichg_ma = 2000;
	chip->iinlim_ma = 1550;
	chip->vreg_mv = 4380;
	regmap_update_bits(chip->regmap, SGM_REG_05, SGM_WDT_MASK | SGM_TERM_EN, SGM_TERM_EN);
	regmap_update_bits(chip->regmap, SGM_REG_04, SGM_VREG_MASK,
			   sgm41513_encode_vreg(chip->vreg_mv) << 3);
	regmap_update_bits(chip->regmap, SGM_REG_00, SGM_IINLIM_MASK,
			   sgm41513_encode_iinlim(chip->iinlim_ma));
	sgm41513_set_ichg(chip, chip->ichg_ma);
	regmap_update_bits(chip->regmap, SGM_REG_01, SGM_CHG_EN, SGM_CHG_EN);

	psy_cfg.drv_data = chip;
	psy_cfg.fwnode = dev_fwnode(dev);
	chip->psy = devm_power_supply_register(dev, &sgm41513_psy_desc, &psy_cfg);
	if (IS_ERR(chip->psy))
		return PTR_ERR(chip->psy);

	rcfg.dev = dev;
	rcfg.regmap = chip->regmap;
	rcfg.driver_data = chip;
	devm_regulator_register(dev, &sgm41513_otg_desc, &rcfg);

	if (client->irq) {
		ret = devm_request_threaded_irq(dev, client->irq, NULL,
						sgm41513_irq_thread,
						IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
						"sgm41513-irq", chip);
		if (ret)
			return ret;
	}

	dev_info(dev, "Initialized %s charger (REG_0B=0x%02x)\n",
		 chip->drv->is_upm6910 ? "UPM6910" : "SGM41513", reg0b);
	return 0;
}

static const struct sgm41513_drvdata sgm41513_data = { .is_upm6910 = false };
static const struct sgm41513_drvdata upm6910_data = { .is_upm6910 = true };

static const struct of_device_id sgm41513_of_match[] = {
	{ .compatible = "sgmicro,sgm41513", .data = &sgm41513_data },
	{ .compatible = "upmicro,upm6910", .data = &upm6910_data },
	{ }
};
MODULE_DEVICE_TABLE(of, sgm41513_of_match);

static struct i2c_driver sgm41513_driver = {
	.driver = {
		.name = "sgm41513-charger",
		.of_match_table = sgm41513_of_match,
	},
	.probe = sgm41513_probe,
};
module_i2c_driver(sgm41513_driver);

MODULE_DESCRIPTION("SGM41513 / UPM6910 charger driver");
MODULE_LICENSE("GPL");
