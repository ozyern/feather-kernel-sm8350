// SPDX-License-Identifier: GPL-2.0-only
/*
 * Driver for the BQ28Z610 gauge of a two cell series OPLUS pack.
 *
 * The supply is registered with an unknown type on purpose. It is the data
 * source of the main battery supply and not a second battery for userspace.
 */
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/power_supply.h>
#include <linux/soc/qcom/smem.h>
#include <linux/string.h>

#define BQ_REG_TEMP	0x06
#define BQ_REG_VOLT	0x08
#define BQ_REG_RM	0x10
#define BQ_REG_FCC	0x12
#define BQ_REG_AI	0x14
#define BQ_REG_CC	0x2a
#define BQ_REG_SOC	0x2c

#define BQ_REG_BLOCK	0x3f
#define BQ_REG_AUTH	0x40
#define BQ_REG_AUTH_SUM	0x54

#define BQ_CACHE_MS	1000
#define BQ_CELLS	2

/* The boot loader leaves one challenge for each of the two pack keys. */
#define SMEM_BOOT_INFO_FOR_APPS	418
#define BQ_AUTH_LEN	20
#define BQ_AUTH_KEYS	2
#define BQ_AUTH_TRIES	3

struct bq_challenge {
	__le32 result;
	u8 message[BQ_AUTH_LEN];
	u8 digest[BQ_AUTH_LEN];
};

struct bq28z610 {
	struct i2c_client *client;
	struct mutex lock; /* serializes gauge reads and protects the cache */
	unsigned long updated;
	bool valid;
	bool suspended;
	int temp, cell_mv, rm, fcc, ma, cycles, soc;
	bool authentic;
	int auth_tries;
};

/* The first transfers only wake a sleeping gauge up and are not answered. */
static int bq28z610_read(struct bq28z610 *bq, u8 reg)
{
	int ret, i;

	for (i = 0; i < 5; i++) {
		ret = i2c_smbus_read_word_data(bq->client, reg);
		if (ret >= 0)
			break;
		usleep_range(2000, 4000);
	}
	return ret;
}

static int bq28z610_update(struct bq28z610 *bq)
{
	static const u8 regs[] = {
		BQ_REG_TEMP, BQ_REG_VOLT, BQ_REG_RM, BQ_REG_FCC,
		BQ_REG_AI, BQ_REG_CC, BQ_REG_SOC,
	};
	int val[ARRAY_SIZE(regs)], i;

	lockdep_assert_held(&bq->lock);
	/* The bus sleeps, the last values have to do. */
	if (bq->suspended)
		return bq->valid ? 0 : -ENODATA;
	if (bq->valid && time_before(jiffies, bq->updated + msecs_to_jiffies(BQ_CACHE_MS)))
		return 0;

	for (i = 0; i < ARRAY_SIZE(regs); i++) {
		val[i] = bq28z610_read(bq, regs[i]);
		if (val[i] < 0)
			return val[i];
	}

	/* 0.1 K, pack mV and percent. Reject a gauge that is not ready. */
	if (val[0] < 2231 || val[0] > 3731 || val[1] < 5000 || val[1] > 9500 || val[6] > 100)
		return -ENODATA;

	bq->temp = val[0] - 2731;
	bq->cell_mv = val[1] / BQ_CELLS;
	bq->rm = val[2];
	bq->fcc = val[3];
	bq->ma = (s16)val[4];
	bq->cycles = val[5];
	bq->soc = val[6];
	bq->updated = jiffies;
	bq->valid = true;
	return 0;
}

/* Let the gauge sign the message with the key inside the pack. */
static int bq28z610_check(struct bq28z610 *bq, const struct bq_challenge *ch)
{
	u8 buf[BQ_AUTH_LEN], sum = 0;
	int ret, i;

	for (i = 0; i < BQ_AUTH_LEN; i++)
		sum += ch->message[i];

	ret = i2c_smbus_write_byte_data(bq->client, BQ_REG_BLOCK, 0);
	if (ret < 0)
		return ret;
	ret = i2c_smbus_write_i2c_block_data(bq->client, BQ_REG_AUTH, BQ_AUTH_LEN, ch->message);
	if (ret < 0)
		return ret;
	usleep_range(1000, 2000);
	/* The checksum starts the calculation. */
	ret = i2c_smbus_write_byte_data(bq->client, BQ_REG_AUTH_SUM, 0xff - sum);
	if (ret < 0)
		return ret;
	msleep(20);
	ret = i2c_smbus_read_i2c_block_data(bq->client, BQ_REG_AUTH, BQ_AUTH_LEN, buf);
	if (ret < 0)
		return ret;
	if (ret != BQ_AUTH_LEN)
		return -EIO;

	/* The digest is returned with its last byte first. */
	for (i = 0; i < BQ_AUTH_LEN; i++)
		if (buf[BQ_AUTH_LEN - 1 - i] != ch->digest[i])
			return -EKEYREJECTED;
	return 0;
}

static void bq28z610_authenticate(struct bq28z610 *bq)
{
	const struct bq_challenge *smem;
	struct bq_challenge ch;
	size_t size;
	int key, ret = 0;

	lockdep_assert_held(&bq->lock);
	if (bq->authentic || bq->auth_tries >= BQ_AUTH_TRIES)
		return;

	smem = qcom_smem_get(QCOM_SMEM_HOST_ANY, SMEM_BOOT_INFO_FOR_APPS, &size);
	if (PTR_ERR_OR_ZERO(smem) == -EPROBE_DEFER)
		return;
	bq->auth_tries++;
	if (IS_ERR(smem) || size < BQ_AUTH_KEYS * sizeof(ch)) {
		dev_warn(&bq->client->dev, "no challenge from the boot loader\n");
		return;
	}

	for (key = BQ_AUTH_KEYS - 1; key >= 0; key--) {
		memcpy(&ch, &smem[key], sizeof(ch));
		/* An empty slot proves nothing. */
		if (!memchr_inv(ch.digest, 0, BQ_AUTH_LEN))
			continue;
		ret = bq28z610_check(bq, &ch);
		if (!ret) {
			bq->authentic = true;
			dev_info(&bq->client->dev, "pack authenticated with key %d\n", key);
			return;
		}
	}
	dev_warn(&bq->client->dev, "pack not authenticated: %d\n", ret);
}

static int bq28z610_get_property(struct power_supply *psy, enum power_supply_property psp,
				 union power_supply_propval *val)
{
	struct bq28z610 *bq = power_supply_get_drvdata(psy);
	int ret;

	guard(mutex)(&bq->lock);
	ret = bq28z610_update(bq);
	if (ret)
		return ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_TEMP:
		val->intval = bq->temp;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = bq->cell_mv * 1000;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		/* Positive while the battery is being charged. */
		val->intval = bq->ma * 1000;
		break;
	case POWER_SUPPLY_PROP_CHARGE_COUNTER:
		val->intval = bq->rm * BQ_CELLS * 1000;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL:
		val->intval = bq->fcc * BQ_CELLS * 1000;
		break;
	case POWER_SUPPLY_PROP_CYCLE_COUNT:
		val->intval = bq->cycles;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		val->intval = bq->soc;
		break;
	case POWER_SUPPLY_PROP_AUTHENTIC:
		if (!bq->suspended)
			bq28z610_authenticate(bq);
		val->intval = bq->authentic;
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

static const enum power_supply_property bq28z610_props[] = {
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_AUTHENTIC,
};

static const struct power_supply_desc bq28z610_desc = {
	.name = "bq28z610",
	.type = POWER_SUPPLY_TYPE_UNKNOWN,
	.properties = bq28z610_props,
	.num_properties = ARRAY_SIZE(bq28z610_props),
	.get_property = bq28z610_get_property,
	.no_thermal = true,
};

static int bq28z610_suspend(struct device *dev)
{
	struct bq28z610 *bq = dev_get_drvdata(dev);

	mutex_lock(&bq->lock);
	bq->suspended = true;
	mutex_unlock(&bq->lock);
	return 0;
}

static int bq28z610_resume(struct device *dev)
{
	struct bq28z610 *bq = dev_get_drvdata(dev);

	mutex_lock(&bq->lock);
	bq->suspended = false;
	/* Read again, jiffies stood still. */
	bq->updated = jiffies - msecs_to_jiffies(BQ_CACHE_MS);
	mutex_unlock(&bq->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(bq28z610_pm_ops, bq28z610_suspend, bq28z610_resume);

static int bq28z610_probe(struct i2c_client *client)
{
	struct power_supply_config cfg = {};
	struct device *dev = &client->dev;
	struct power_supply *psy;
	struct bq28z610 *bq;
	int ret;

	bq = devm_kzalloc(dev, sizeof(*bq), GFP_KERNEL);
	if (!bq)
		return -ENOMEM;
	bq->client = client;
	i2c_set_clientdata(client, bq);
	ret = devm_mutex_init(dev, &bq->lock);
	if (ret)
		return ret;

	scoped_guard(mutex, &bq->lock) {
		ret = bq28z610_update(bq);
		if (!ret)
			bq28z610_authenticate(bq);
	}
	if (ret)
		dev_warn(dev, "gauge does not answer yet: %d\n", ret);

	cfg.drv_data = bq;
	cfg.fwnode = dev_fwnode(dev);
	psy = devm_power_supply_register(dev, &bq28z610_desc, &cfg);
	if (IS_ERR(psy))
		return dev_err_probe(dev, PTR_ERR(psy), "failed to register the supply\n");

	if (ret)
		return 0;
	dev_info(dev, "%d%%, %d mV per cell, %d mA, %d.%d C, %d of %d mAh, %d cycles\n",
		 bq->soc, bq->cell_mv, bq->ma, bq->temp / 10, abs(bq->temp % 10),
		 bq->rm, bq->fcc, bq->cycles);
	return 0;
}

static const struct of_device_id bq28z610_of_match[] = {
	{ .compatible = "oplus,bq28z610" },
	{}
};
MODULE_DEVICE_TABLE(of, bq28z610_of_match);

static struct i2c_driver bq28z610_driver = {
	.driver = {
		.pm = pm_sleep_ptr(&bq28z610_pm_ops),
		.name = "oplus-bq28z610",
		.of_match_table = bq28z610_of_match,
	},
	.probe = bq28z610_probe,
};
module_i2c_driver(bq28z610_driver);

MODULE_DESCRIPTION("OPLUS BQ28Z610 battery gauge driver");
MODULE_LICENSE("GPL");
