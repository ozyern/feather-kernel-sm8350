// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2019-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022, Linaro Ltd
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */
#include <linux/delay.h>
#include <linux/auxiliary_bus.h>
#include <linux/devm-helpers.h>
#include <linux/module.h>
#include "../../base/base.h"
#include <linux/mutex.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/soc/qcom/pdr.h>
#include <linux/soc/qcom/pmic_glink.h>
#include <linux/math.h>
#include <linux/units.h>

#define BATTMGR_CHEMISTRY_LEN	4
#define BATTMGR_STRING_LEN	128

enum qcom_battmgr_variant {
	QCOM_BATTMGR_SC8280XP,
	QCOM_BATTMGR_SM8350,
	QCOM_BATTMGR_SM8550,
	QCOM_BATTMGR_X1E80100,
};

#define BATTMGR_BAT_STATUS		0x1

#define BATTMGR_REQUEST_NOTIFICATION	0x4

#define BATTMGR_NOTIFICATION		0x7
#define NOTIF_BAT_PROPERTY		0x30
#define NOTIF_USB_PROPERTY		0x32
#define NOTIF_WLS_PROPERTY		0x34
#define NOTIF_BAT_STATUS		0x80
#define NOTIF_BAT_INFO			0x81
#define NOTIF_BAT_CHARGING_STATE	0x83

#define BATTMGR_BAT_INFO		0x9

#define BATTMGR_BAT_DISCHARGE_TIME	0xc

#define BATTMGR_BAT_CHARGE_TIME		0xd

#define BATTMGR_BAT_PROPERTY_GET	0x30
#define BATTMGR_BAT_PROPERTY_SET	0x31
#define BATT_STATUS			0
#define BATT_HEALTH			1
#define BATT_PRESENT			2
#define BATT_CHG_TYPE			3
#define BATT_CAPACITY			4
#define BATT_SOH			5
#define BATT_VOLT_OCV			6
#define BATT_VOLT_NOW			7
#define BATT_VOLT_MAX			8
#define BATT_CURR_NOW			9
#define BATT_CHG_CTRL_LIM		10
#define BATT_CHG_CTRL_LIM_MAX		11
#define BATT_TEMP			12
#define BATT_TECHNOLOGY			13
#define BATT_CHG_COUNTER		14
#define BATT_CYCLE_COUNT		15
#define BATT_CHG_FULL_DESIGN		16
#define BATT_CHG_FULL			17
#define BATT_MODEL_NAME			18
#define BATT_TTF_AVG			19
#define BATT_TTE_AVG			20
#define BATT_RESISTANCE			21
#define BATT_POWER_NOW			22
#define BATT_POWER_AVG			23
#define BATT_CHG_CTRL_EN		24
#define BATT_CHG_CTRL_START_THR		25
#define BATT_CHG_CTRL_END_THR		26
/* Original 9RT Oplus firmware extensions, GET requests only. */
#define MARTINI_BATT_AUTH		30
#define MARTINI_BATT_HMAC		41
#define MARTINI_BATT_CHARGE_ENABLE	24
#define MARTINI_BATT_SEND_CHG_STATUS	39
#define MARTINI_USB_ADAPTER_SUBTYPE	10
#define MARTINI_USB_VOOC_STATUS		12
#define MARTINI_USB_VOOC_ENABLE		13
#define MARTINI_USB_FAST_TYPE		22
#define MARTINI_OEM_READ_BUFFER		0x10000
#define MARTINI_GAUGE_WORDS		64
/* Verified stock Martini DT: two cells, 4500 mAh pack capacity. */
#define MARTINI_BATTERY_CELLS		2
#define MARTINI_DESIGN_CAPACITY_MAH	4500

#define BATTMGR_USB_PROPERTY_GET	0x32
#define BATTMGR_USB_PROPERTY_SET	0x33
/* Stock name BATT_CHG_EN, the same number has another meaning upstream. */
#define OPLUS_BATT_CHG_EN		24
/* Stock name USB_CHG_EN, zero suspends the USB input. */
#define OPLUS_USB_CHG_EN		13

#define USB_ONLINE			0
#define USB_VOLT_NOW			1
#define USB_VOLT_MAX			2
#define USB_CURR_NOW			3
#define USB_CURR_MAX			4
#define USB_INPUT_CURR_LIMIT		5
#define USB_TYPE			6
#define USB_ADAP_TYPE			7
#define USB_MOISTURE_DET_EN		8
#define USB_MOISTURE_DET_STS		9

#define BATTMGR_WLS_PROPERTY_GET	0x34
#define BATTMGR_WLS_PROPERTY_SET	0x35
#define WLS_ONLINE			0
#define WLS_VOLT_NOW			1
#define WLS_VOLT_MAX			2
#define WLS_CURR_NOW			3
#define WLS_CURR_MAX			4
#define WLS_TYPE			5
#define WLS_BOOST_EN			6

#define BATTMGR_CHG_CTRL_LIMIT_EN	0x48
#define CHARGE_CTRL_START_THR_MIN	50
#define CHARGE_CTRL_START_THR_MAX	95
#define CHARGE_CTRL_END_THR_MIN		55
#define CHARGE_CTRL_END_THR_MAX		100
#define CHARGE_CTRL_DELTA_SOC		5

struct martini_gauge_request {
	struct pmic_glink_hdr hdr;
	__le32 data_size;
};

struct martini_gauge_response {
	struct pmic_glink_hdr hdr;
	__le32 data[MARTINI_GAUGE_WORDS];
	__le32 data_size;
};

struct qcom_battmgr_enable_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
	__le32 power_state;
	__le32 low_capacity;
	__le32 high_capacity;
};

struct qcom_battmgr_property_request {
	struct pmic_glink_hdr hdr;
	__le32 battery;
	__le32 property;
	__le32 value;
};

struct qcom_battmgr_update_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
};

struct qcom_battmgr_charge_time_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
	__le32 percent;
	__le32 reserved;
};

struct qcom_battmgr_discharge_time_request {
	struct pmic_glink_hdr hdr;
	__le32 battery_id;
	__le32 rate; /* 0 for current rate */
	__le32 reserved;
};

struct qcom_battmgr_charge_ctrl_request {
	struct pmic_glink_hdr hdr;
	__le32 enable;
	__le32 target_soc;
	__le32 delta_soc;
};

struct qcom_battmgr_message {
	struct pmic_glink_hdr hdr;
	union {
		struct {
			__le32 property;
			__le32 value;
			__le32 result;
		} intval;
		struct {
			__le32 property;
			char model[BATTMGR_STRING_LEN];
		} strval;
		struct {
			/*
			 * 0: mWh
			 * 1: mAh
			 */
			__le32 power_unit;
			__le32 design_capacity;
			__le32 last_full_capacity;
			/*
			 * 0 nonrechargable
			 * 1 rechargable
			 */
			__le32 battery_tech;
			__le32 design_voltage; /* mV */
			__le32 capacity_low;
			__le32 capacity_warning;
			__le32 cycle_count;
			/* thousandth of percent */
			__le32 accuracy;
			__le32 max_sample_time_ms;
			__le32 min_sample_time_ms;
			__le32 max_average_interval_ms;
			__le32 min_average_interval_ms;
			/* granularity between low and warning */
			__le32 capacity_granularity1;
			/* granularity between warning and full */
			__le32 capacity_granularity2;
			/*
			 * 0: no
			 * 1: cold
			 * 2: hot
			 */
			__le32 swappable;
			__le32 capabilities;
			char model_number[BATTMGR_STRING_LEN];
			char serial_number[BATTMGR_STRING_LEN];
			char battery_type[BATTMGR_STRING_LEN];
			char oem_info[BATTMGR_STRING_LEN];
			char battery_chemistry[BATTMGR_CHEMISTRY_LEN];
			char uid[BATTMGR_STRING_LEN];
			__le32 critical_bias;
			u8 day;
			u8 month;
			__le16 year;
			__le32 battery_id;
		} info;
		struct {
			/*
			 * BIT(0) discharging
			 * BIT(1) charging
			 * BIT(2) critical low
			 */
			__le32 battery_state;
			/* mWh or mAh, based on info->power_unit */
			__le32 capacity;
			__le32 rate;
			/* mv */
			__le32 battery_voltage;
			/*
			 * BIT(0) power online
			 * BIT(1) discharging
			 * BIT(2) charging
			 * BIT(3) battery critical
			 */
			__le32 power_state;
			/*
			 * 1: AC
			 * 2: USB
			 * 3: Wireless
			 */
			__le32 charging_source;
			__le32 temperature;
		} status;
		__le32 time;
		__le32 notification;
	};
};

#define BATTMGR_CHARGING_SOURCE_AC	1
#define BATTMGR_CHARGING_SOURCE_USB	2
#define BATTMGR_CHARGING_SOURCE_WIRELESS 3

enum qcom_battmgr_unit {
	QCOM_BATTMGR_UNIT_mWh = 0,
	QCOM_BATTMGR_UNIT_mAh = 1
};

struct qcom_battmgr_info {
	bool valid;

	bool present;
	unsigned int charge_type;
	unsigned int design_capacity;
	unsigned int last_full_capacity;
	unsigned int voltage_max_design;
	unsigned int voltage_max;
	unsigned int capacity_low;
	unsigned int capacity_warning;
	unsigned int cycle_count;
	unsigned int charge_count;
	unsigned int charge_limit_max;
	unsigned int martini_auth;
	unsigned int martini_hmac;
	unsigned int martini_charge_enable;
	bool charge_ctrl_enable;
	unsigned int charge_ctrl_start;
	unsigned int charge_ctrl_end;
	char model_number[BATTMGR_STRING_LEN];
	char serial_number[BATTMGR_STRING_LEN];
	char oem_info[BATTMGR_STRING_LEN];
	unsigned char technology;
	unsigned char day;
	unsigned char month;
	unsigned short year;
};

struct qcom_battmgr_status {
	unsigned int status;
	unsigned int health;
	unsigned int capacity;
	unsigned int percent;
	int current_now;
	int power_now;
	unsigned int voltage_now;
	unsigned int voltage_ocv;
	unsigned int temperature;
	unsigned int resistance;
	unsigned int soh_percent;

	unsigned int discharge_time;
	unsigned int charge_time;
};

struct qcom_battmgr_ac {
	bool online;
};

struct qcom_battmgr_usb {
	bool online;
	unsigned int voltage_now;
	unsigned int voltage_max;
	unsigned int current_now;
	unsigned int current_max;
	unsigned int current_limit;
	unsigned int usb_type;
	unsigned int adapter_type;
	unsigned int adapter_subtype;
	unsigned int vooc_status;
	unsigned int vooc_enable;
	unsigned int fast_type;
};

struct qcom_battmgr_wireless {
	bool online;
	unsigned int voltage_now;
	unsigned int voltage_max;
	unsigned int current_now;
	unsigned int current_max;
};

struct qcom_battmgr {
	struct device *dev;
	struct pmic_glink_client *client;

	enum qcom_battmgr_variant variant;

	struct power_supply *ac_psy;
	struct power_supply *bat_psy;
	struct power_supply *usb_psy;
	struct power_supply *wls_psy;

	enum qcom_battmgr_unit unit;

	int error;
	struct completion ack;

	bool service_up;

	struct qcom_battmgr_info info;
	struct qcom_battmgr_status status;
	struct qcom_battmgr_ac ac;
	struct qcom_battmgr_usb usb;
	struct qcom_battmgr_wireless wireless;

	struct work_struct enable_work;
	struct work_struct martini_vooc_status_work;
	struct delayed_work martini_snapshot;
	bool martini;
	/* The board reads the pack with its own gauge, not through the ADSP. */
	bool ext_gauge;
	struct power_supply *gauge_psy;
	struct delayed_work limit_work;
	int set_fcc;
	int set_vcell;
	int set_icl;
	unsigned int thermal_level;
	struct class_compat *martini_chg_class;
	struct kobject *martini_virtual_charger;
	struct proc_dir_entry *martini_charger_proc;
	u32 martini_gauge[MARTINI_GAUGE_WORDS];
	unsigned long martini_gauge_updated;
	bool martini_gauge_valid;

	/*
	 * @lock is used to prevent concurrent power supply requests to the
	 * firmware, as it then stops responding.
	 */
	struct mutex lock;
};

static int qcom_battmgr_request(struct qcom_battmgr *battmgr, void *data, size_t len)
{
	unsigned long left;
	int ret;

	reinit_completion(&battmgr->ack);

	battmgr->error = 0;

	ret = pmic_glink_send(battmgr->client, data, len);
	if (ret < 0)
		return ret;

	left = wait_for_completion_timeout(&battmgr->ack, HZ);
	if (!left)
		return -ETIMEDOUT;

	return battmgr->error;
}

static int martini_battmgr_update_gauge(struct qcom_battmgr *battmgr)
{
	struct martini_gauge_request req = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(MARTINI_OEM_READ_BUFFER),
		.data_size = cpu_to_le32(sizeof(battmgr->martini_gauge)),
	};

	lockdep_assert_held(&battmgr->lock);
	/* This firmware never answers the request, do not wait for it. */
	if (battmgr->ext_gauge)
		return -ENODATA;
	if (battmgr->martini_gauge_valid &&
	    time_before(jiffies, battmgr->martini_gauge_updated + 5 * HZ))
		return 0;
	return qcom_battmgr_request(battmgr, &req, sizeof(req));
}

static int martini_battmgr_gauge_soh(struct qcom_battmgr *battmgr)
{
	u32 raw_soh = battmgr->martini_gauge[8];
	u32 cell_fcc = battmgr->martini_gauge[6];

	if (raw_soh > 0 && raw_soh <= 100)
		return raw_soh;
	/* Match the stock battery_fcc calculation before its SOH fallback. */
	if (!cell_fcc || cell_fcc > MARTINI_DESIGN_CAPACITY_MAH)
		return -ENODATA;
	return min_t(u32, 100, cell_fcc * MARTINI_BATTERY_CELLS * 100 /
				 MARTINI_DESIGN_CAPACITY_MAH);
}

static int qcom_battmgr_request_property(struct qcom_battmgr *battmgr, int opcode,
					 int property, u32 value)
{
	struct qcom_battmgr_property_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(opcode),
		.battery = cpu_to_le32(0),
		.property = cpu_to_le32(property),
		.value = cpu_to_le32(value),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

/*
 * The firmware cannot check a pack whose gauge is wired to this processor.
 * As in the stock kernel, "authenticate" is set when that gauge answers and
 * "hmac" when it has passed the challenge of the boot loader.
 */
static int martini_battmgr_request_auth(struct qcom_battmgr *battmgr, int property)
{
	union power_supply_propval val;
	int ret;

	lockdep_assert_held(&battmgr->lock);
	if (!battmgr->ext_gauge)
		return qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						     property, 0);
	if (!battmgr->gauge_psy)
		return -EAGAIN;
	ret = power_supply_get_property(battmgr->gauge_psy, POWER_SUPPLY_PROP_AUTHENTIC, &val);
	if (ret)
		return ret;
	battmgr->info.martini_auth = 1;
	battmgr->info.martini_hmac = val.intval;
	return 0;
}

static int qcom_battmgr_update_status(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_update_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_STATUS),
		.battery_id = cpu_to_le32(0),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_update_info(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_update_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_INFO),
		.battery_id = cpu_to_le32(0),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_update_charge_time(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_charge_time_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_CHARGE_TIME),
		.battery_id = cpu_to_le32(0),
		.percent = cpu_to_le32(100),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_update_discharge_time(struct qcom_battmgr *battmgr)
{
	struct qcom_battmgr_discharge_time_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_BAT_DISCHARGE_TIME),
		.battery_id = cpu_to_le32(0),
		.rate = cpu_to_le32(0),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static const u8 sm8350_bat_prop_map[] = {
	[POWER_SUPPLY_PROP_STATUS] = BATT_STATUS,
	[POWER_SUPPLY_PROP_HEALTH] = BATT_HEALTH,
	[POWER_SUPPLY_PROP_PRESENT] = BATT_PRESENT,
	[POWER_SUPPLY_PROP_CHARGE_TYPE] = BATT_CHG_TYPE,
	[POWER_SUPPLY_PROP_CAPACITY] = BATT_CAPACITY,
	[POWER_SUPPLY_PROP_VOLTAGE_OCV] = BATT_VOLT_OCV,
	[POWER_SUPPLY_PROP_VOLTAGE_NOW] = BATT_VOLT_NOW,
	[POWER_SUPPLY_PROP_VOLTAGE_MAX] = BATT_VOLT_MAX,
	[POWER_SUPPLY_PROP_CURRENT_NOW] = BATT_CURR_NOW,
	[POWER_SUPPLY_PROP_TEMP] = BATT_TEMP,
	[POWER_SUPPLY_PROP_TECHNOLOGY] = BATT_TECHNOLOGY,
	[POWER_SUPPLY_PROP_CHARGE_COUNTER] =  BATT_CHG_COUNTER,
	[POWER_SUPPLY_PROP_CYCLE_COUNT] = BATT_CYCLE_COUNT,
	[POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN] =  BATT_CHG_FULL_DESIGN,
	[POWER_SUPPLY_PROP_CHARGE_FULL] = BATT_CHG_FULL,
	[POWER_SUPPLY_PROP_MODEL_NAME] = BATT_MODEL_NAME,
	[POWER_SUPPLY_PROP_TIME_TO_FULL_AVG] = BATT_TTF_AVG,
	[POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG] = BATT_TTE_AVG,
	[POWER_SUPPLY_PROP_INTERNAL_RESISTANCE] = BATT_RESISTANCE,
	[POWER_SUPPLY_PROP_STATE_OF_HEALTH] = BATT_SOH,
	[POWER_SUPPLY_PROP_POWER_NOW] = BATT_POWER_NOW,
	[POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD] = BATT_CHG_CTRL_START_THR,
	[POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD] = BATT_CHG_CTRL_END_THR,
};

/* Stock status describes the charging session, not instantaneous net current. */
static int martini_battmgr_stock_state(bool online, bool present, bool enabled,
				     bool authenticated, bool hmac, unsigned int health,
				     unsigned int raw_status, unsigned int capacity)
{
	if (!online)
		return POWER_SUPPLY_STATUS_DISCHARGING;
	if (!present || !enabled || !authenticated || !hmac)
		return POWER_SUPPLY_STATUS_NOT_CHARGING;
	switch (health) {
	case POWER_SUPPLY_HEALTH_GOOD:
	case POWER_SUPPLY_HEALTH_WARM:
	case POWER_SUPPLY_HEALTH_COOL:
		break;
	default:
		return POWER_SUPPLY_STATUS_NOT_CHARGING;
	}
	if (raw_status == POWER_SUPPLY_STATUS_FULL && capacity == 100)
		return POWER_SUPPLY_STATUS_FULL;
	return POWER_SUPPLY_STATUS_CHARGING;
}

static int martini_battmgr_charging_status(struct qcom_battmgr *battmgr,
					   union power_supply_propval *val)
{
	static const unsigned int properties[] = {
		BATT_PRESENT, MARTINI_BATT_CHARGE_ENABLE, MARTINI_BATT_AUTH,
		MARTINI_BATT_HMAC, BATT_HEALTH, BATT_STATUS, BATT_CAPACITY,
	};
	unsigned int i;
	int ret;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ONLINE, 0);
	if (ret)
		goto unlock;
	if (!battmgr->usb.online) {
		val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
		goto unlock;
	}
	for (i = 0; i < ARRAY_SIZE(properties); i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						    properties[i], 0);
		if (ret)
			goto unlock;
	}
	if (battmgr->info.martini_auth > 1 || battmgr->info.martini_hmac > 1 ||
	    battmgr->info.martini_charge_enable > 1) {
		ret = -ENODATA;
		goto unlock;
	}
	val->intval = martini_battmgr_stock_state(battmgr->usb.online, battmgr->info.present,
			battmgr->info.martini_charge_enable, battmgr->info.martini_auth,
			battmgr->info.martini_hmac, battmgr->status.health,
			battmgr->status.status, battmgr->status.percent);
unlock:
	mutex_unlock(&battmgr->lock);
	return ret;
}

static int martini_battmgr_pack_property(struct qcom_battmgr *battmgr,
				       enum power_supply_property psp,
				       union power_supply_propval *val)
{
	u32 value;
	int ret;

	mutex_lock(&battmgr->lock);
	ret = martini_battmgr_update_gauge(battmgr);
	if (ret)
		goto unlock;
	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
		val->intval = MARTINI_DESIGN_CAPACITY_MAH * 1000;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL:
	case POWER_SUPPLY_PROP_CHARGE_COUNTER:
		value = battmgr->martini_gauge[psp == POWER_SUPPLY_PROP_CHARGE_FULL ? 6 : 4];
		if ((psp == POWER_SUPPLY_PROP_CHARGE_FULL && !value) ||
		    value > MARTINI_DESIGN_CAPACITY_MAH) {
			ret = -ENODATA;
			break;
		}
		val->intval = value * MARTINI_BATTERY_CELLS * 1000;
		break;
	case POWER_SUPPLY_PROP_CYCLE_COUNT:
		val->intval = battmgr->martini_gauge[7];
		break;
	case POWER_SUPPLY_PROP_STATE_OF_HEALTH:
		ret = martini_battmgr_gauge_soh(battmgr);
		if (ret >= 0) {
			val->intval = ret;
			ret = 0;
		}
		break;
	default:
		ret = -EINVAL;
	}
unlock:
	mutex_unlock(&battmgr->lock);
	return ret;
}

static int martini_battmgr_ext_gauge_property(struct qcom_battmgr *battmgr,
					     enum power_supply_property psp,
					     union power_supply_propval *val)
{
	union power_supply_propval cap;
	int ret;

	/* Everything else comes from the ADSP. */
	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
	case POWER_SUPPLY_PROP_PRESENT:
	case POWER_SUPPLY_PROP_CAPACITY:
	case POWER_SUPPLY_PROP_TEMP:
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
	case POWER_SUPPLY_PROP_CURRENT_NOW:
	case POWER_SUPPLY_PROP_CHARGE_COUNTER:
	case POWER_SUPPLY_PROP_CHARGE_FULL:
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
	case POWER_SUPPLY_PROP_CYCLE_COUNT:
	case POWER_SUPPLY_PROP_STATE_OF_HEALTH:
		break;
	default:
		return -EOPNOTSUPP;
	}

	/* The gauge can probe after this driver. */
	scoped_guard(mutex, &battmgr->lock) {
		if (!battmgr->gauge_psy) {
			struct power_supply *psy;

			psy = power_supply_get_by_reference(dev_fwnode(battmgr->dev),
							    "oplus,gauge");
			if (IS_ERR_OR_NULL(psy))
				return -EAGAIN;
			battmgr->gauge_psy = psy;
		}
	}

	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		scoped_guard(mutex, &battmgr->lock)
			ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
							    USB_ONLINE, 0);
		if (ret)
			return ret;
		if (!battmgr->usb.online) {
			val->intval = POWER_SUPPLY_STATUS_DISCHARGING;
			return 0;
		}
		ret = power_supply_get_property(battmgr->gauge_psy, POWER_SUPPLY_PROP_CAPACITY,
						&cap);
		if (ret)
			return ret;
		val->intval = cap.intval == 100 ? POWER_SUPPLY_STATUS_FULL :
						  POWER_SUPPLY_STATUS_CHARGING;
		return 0;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = 1;
		return 0;
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
		val->intval = MARTINI_DESIGN_CAPACITY_MAH * 1000;
		return 0;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		ret = power_supply_get_property(battmgr->gauge_psy, psp, val);
		/* ColorOS expects mA, positive while discharging. */
		if (!ret)
			val->intval = -val->intval / 1000;
		return ret;
	case POWER_SUPPLY_PROP_STATE_OF_HEALTH:
		ret = power_supply_get_property(battmgr->gauge_psy, POWER_SUPPLY_PROP_CHARGE_FULL,
						val);
		if (!ret)
			val->intval = min(val->intval / (MARTINI_DESIGN_CAPACITY_MAH * 10), 100);
		return ret;
	default:
		return power_supply_get_property(battmgr->gauge_psy, psp, val);
	}
}

static int qcom_battmgr_bat_sm8350_update(struct qcom_battmgr *battmgr,
					  enum power_supply_property psp)
{
	unsigned int prop;
	int ret;

	if (psp >= ARRAY_SIZE(sm8350_bat_prop_map))
		return -EINVAL;

	prop = sm8350_bat_prop_map[psp];

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, prop, 0);
	mutex_unlock(&battmgr->lock);

	return ret;
}

static int qcom_battmgr_bat_sc8280xp_update(struct qcom_battmgr *battmgr,
					    enum power_supply_property psp)
{
	int ret;

	mutex_lock(&battmgr->lock);

	if (!battmgr->info.valid) {
		ret = qcom_battmgr_update_info(battmgr);
		if (ret < 0)
			goto out_unlock;
		battmgr->info.valid = true;
	}

	ret = qcom_battmgr_update_status(battmgr);
	if (ret < 0)
		goto out_unlock;

	if (psp == POWER_SUPPLY_PROP_TIME_TO_FULL_AVG) {
		ret = qcom_battmgr_update_charge_time(battmgr);
		if (ret < 0) {
			ret = -ENODATA;
			goto out_unlock;
		}
	}

	if (psp == POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG) {
		ret = qcom_battmgr_update_discharge_time(battmgr);
		if (ret < 0) {
			ret = -ENODATA;
			goto out_unlock;
		}
	}

out_unlock:
	mutex_unlock(&battmgr->lock);
	return ret;
}

/* Stock qcom,thermal-mitigation values, expressed in microamps. */
static const u32 martini_charge_limits[] = { 0, 3000000, 1500000, 1000000, 500000 };

static int martini_battmgr_set_thermal_limit(struct qcom_battmgr *battmgr, int level)
{
	u32 current_limit;
	int ret;

	if (level < 0 || level >= ARRAY_SIZE(martini_charge_limits))
		return -EINVAL;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
					    BATT_CHG_CTRL_LIM_MAX, 0);
	if (ret)
		goto unlock;

	/* Level zero restores the firmware's supported charge current. */
	current_limit = battmgr->info.charge_limit_max;
	if (level)
		current_limit = min(current_limit, martini_charge_limits[level]);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_SET,
					    BATT_CHG_CTRL_LIM, current_limit);
	if (!ret)
		battmgr->thermal_level = level;
unlock:
	mutex_unlock(&battmgr->lock);
	return ret;
}

static enum power_supply_usb_type martini_battmgr_usb_type(unsigned int type)
{
	/* Qualcomm firmware retains the Android 5.4 USB type numbering. */
	switch (type) {
	case 0 ... 8:
		return type;
	case 9:
		return POWER_SUPPLY_USB_TYPE_APPLE_BRICK_ID;
	case 0x80 ... 0x82:
		return POWER_SUPPLY_USB_TYPE_DCP;
	default:
		return POWER_SUPPLY_USB_TYPE_UNKNOWN;
	}
}

static int qcom_battmgr_bat_get_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	enum qcom_battmgr_unit unit = battmgr->unit;
	int ret;

	if (!battmgr->service_up)
		return -EAGAIN;

	if (battmgr->ext_gauge) {
		ret = martini_battmgr_ext_gauge_property(battmgr, psp, val);
		if (ret != -EOPNOTSUPP)
			return ret;
	}

	if (battmgr->martini && psp == POWER_SUPPLY_PROP_STATUS)
		return martini_battmgr_charging_status(battmgr, val);

	if (battmgr->martini &&
	    (psp == POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN ||
	     psp == POWER_SUPPLY_PROP_CHARGE_FULL ||
	     psp == POWER_SUPPLY_PROP_CHARGE_COUNTER ||
	     psp == POWER_SUPPLY_PROP_CYCLE_COUNT ||
	     psp == POWER_SUPPLY_PROP_STATE_OF_HEALTH))
		return martini_battmgr_pack_property(battmgr, psp, val);

	if (battmgr->martini && psp == POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT) {
		val->intval = battmgr->thermal_level;
		return 0;
	}
	if (battmgr->martini && psp == POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX) {
		val->intval = ARRAY_SIZE(martini_charge_limits) - 1;
		return 0;
	}

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100)
		ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
	else
		ret = qcom_battmgr_bat_sm8350_update(battmgr, psp);
	if (ret < 0)
		return ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		val->intval = battmgr->status.status;
		break;
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		val->intval = battmgr->info.charge_type;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		val->intval = battmgr->status.health;
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = battmgr->info.present;
		break;
	case POWER_SUPPLY_PROP_TECHNOLOGY:
		val->intval = battmgr->info.technology;
		break;
	case POWER_SUPPLY_PROP_CYCLE_COUNT:
		val->intval = battmgr->info.cycle_count;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN:
		val->intval = battmgr->info.voltage_max_design;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = battmgr->info.voltage_max;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = battmgr->status.voltage_now;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_OCV:
		val->intval = battmgr->status.voltage_ocv;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		/* The stock ColorOS health/engineering interface consumes mA. */
		val->intval = battmgr->martini ?
			DIV_ROUND_CLOSEST(battmgr->status.current_now, 1000) :
			battmgr->status.current_now;
		break;
	case POWER_SUPPLY_PROP_POWER_NOW:
		val->intval = battmgr->status.power_now;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->info.design_capacity;
		break;
	case POWER_SUPPLY_PROP_CHARGE_FULL:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->info.last_full_capacity;
		break;
	case POWER_SUPPLY_PROP_CHARGE_EMPTY:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->info.capacity_low;
		break;
	case POWER_SUPPLY_PROP_CHARGE_NOW:
		if (unit != QCOM_BATTMGR_UNIT_mAh)
			return -ENODATA;
		val->intval = battmgr->status.capacity;
		break;
	case POWER_SUPPLY_PROP_CHARGE_COUNTER:
		val->intval = battmgr->info.charge_count;
		break;
	case POWER_SUPPLY_PROP_ENERGY_FULL_DESIGN:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->info.design_capacity;
		break;
	case POWER_SUPPLY_PROP_ENERGY_FULL:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->info.last_full_capacity;
		break;
	case POWER_SUPPLY_PROP_ENERGY_EMPTY:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->info.capacity_low;
		break;
	case POWER_SUPPLY_PROP_ENERGY_NOW:
		if (unit != QCOM_BATTMGR_UNIT_mWh)
			return -ENODATA;
		val->intval = battmgr->status.capacity;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		if (battmgr->status.percent == (unsigned int)-1)
			return -ENODATA;
		val->intval = battmgr->status.percent;
		break;
	case POWER_SUPPLY_PROP_TEMP:
		val->intval = battmgr->status.temperature;
		break;
	case POWER_SUPPLY_PROP_INTERNAL_RESISTANCE:
		val->intval = battmgr->status.resistance;
		break;
	case POWER_SUPPLY_PROP_STATE_OF_HEALTH:
		val->intval = battmgr->status.soh_percent;
		break;
	case POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG:
		val->intval = battmgr->status.discharge_time;
		break;
	case POWER_SUPPLY_PROP_TIME_TO_FULL_AVG:
		val->intval = battmgr->status.charge_time;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD:
		val->intval = battmgr->info.charge_ctrl_start;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		val->intval = battmgr->info.charge_ctrl_end;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURE_YEAR:
		val->intval = battmgr->info.year;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURE_MONTH:
		val->intval = battmgr->info.month;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURE_DAY:
		val->intval = battmgr->info.day;
		break;
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = battmgr->info.model_number;
		break;
	case POWER_SUPPLY_PROP_MANUFACTURER:
		val->strval = battmgr->info.oem_info;
		break;
	case POWER_SUPPLY_PROP_SERIAL_NUMBER:
		val->strval = battmgr->info.serial_number;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static int qcom_battmgr_set_charge_control(struct qcom_battmgr *battmgr,
					   bool enable, u32 target_soc, u32 delta_soc)
{
	struct qcom_battmgr_charge_ctrl_request request = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_REQ_RESP),
		.hdr.opcode = cpu_to_le32(BATTMGR_CHG_CTRL_LIMIT_EN),
		.enable = cpu_to_le32(enable),
		.target_soc = cpu_to_le32(target_soc),
		.delta_soc = cpu_to_le32(delta_soc),
	};

	return qcom_battmgr_request(battmgr, &request, sizeof(request));
}

static int qcom_battmgr_set_charge_start_threshold(struct qcom_battmgr *battmgr, int start_soc)
{
	u32 target_soc, delta_soc;
	int ret;
	bool enable = start_soc != 0;

	start_soc = clamp(start_soc, CHARGE_CTRL_START_THR_MIN, CHARGE_CTRL_START_THR_MAX);

	/*
	 * If the new start threshold is larger than the old end threshold,
	 * move the end threshold one step (DELTA_SOC) after the new start
	 * threshold.
	 */
	if (start_soc > battmgr->info.charge_ctrl_end) {
		target_soc = start_soc + CHARGE_CTRL_DELTA_SOC;
		target_soc = min_t(u32, target_soc, CHARGE_CTRL_END_THR_MAX);
		delta_soc = target_soc - start_soc;
		delta_soc = min_t(u32, delta_soc, CHARGE_CTRL_DELTA_SOC);
	} else {
		target_soc =  battmgr->info.charge_ctrl_end;
		delta_soc = battmgr->info.charge_ctrl_end - start_soc;
	}

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_set_charge_control(battmgr, enable, target_soc, delta_soc);
	mutex_unlock(&battmgr->lock);
	if (!ret) {
		battmgr->info.charge_ctrl_enable = enable;
		battmgr->info.charge_ctrl_start = start_soc;
		battmgr->info.charge_ctrl_end = target_soc;
	}

	return 0;
}

static int qcom_battmgr_set_charge_end_threshold(struct qcom_battmgr *battmgr, int end_soc)
{
	u32 delta_soc = CHARGE_CTRL_DELTA_SOC;
	int ret;
	bool enable = battmgr->info.charge_ctrl_enable;

	end_soc = clamp(end_soc, CHARGE_CTRL_END_THR_MIN, CHARGE_CTRL_END_THR_MAX);

	if (battmgr->info.charge_ctrl_start && end_soc > battmgr->info.charge_ctrl_start)
		delta_soc = end_soc - battmgr->info.charge_ctrl_start;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_set_charge_control(battmgr, enable, end_soc, delta_soc);
	mutex_unlock(&battmgr->lock);
	if (!ret) {
		battmgr->info.charge_ctrl_start = end_soc - delta_soc;
		battmgr->info.charge_ctrl_end = end_soc;
	}

	return 0;
}

static int qcom_battmgr_charge_control_thresholds_init(struct qcom_battmgr *battmgr)
{
	int ret;
	u8 en, end_soc, start_soc, delta_soc;

	ret = nvmem_cell_read_u8(battmgr->dev->parent, "charge_limit_en", &en);
	if (ret == -ENOENT || ret == -EINVAL) {
		dev_dbg(battmgr->dev, "charge limit nvmem cells are absent\n");
		return 0;
	}
	if (!ret && en != 0) {
		ret = nvmem_cell_read_u8(battmgr->dev->parent, "charge_limit_end", &end_soc);
		if (ret < 0)
			return ret;

		ret = nvmem_cell_read_u8(battmgr->dev->parent, "charge_limit_delta", &delta_soc);
		if (ret < 0)
			return ret;

		if (delta_soc >= end_soc)
			return -EINVAL;

		start_soc = end_soc - delta_soc;
		end_soc = clamp(end_soc, CHARGE_CTRL_END_THR_MIN, CHARGE_CTRL_END_THR_MAX);
		start_soc = clamp(start_soc, CHARGE_CTRL_START_THR_MIN, CHARGE_CTRL_START_THR_MAX);

		battmgr->info.charge_ctrl_start = start_soc;
		battmgr->info.charge_ctrl_end = end_soc;
	}

	return 0;
}

static int qcom_battmgr_bat_is_writeable(struct power_supply *psy,
					 enum power_supply_property psp)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD:
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		return 1;
	default:
		return 0;
	}

	return 0;
}

static int qcom_battmgr_bat_set_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 const union power_supply_propval *pval)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);

	if (!battmgr->service_up)
		return -EAGAIN;

	if (battmgr->martini && psp == POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT)
		return martini_battmgr_set_thermal_limit(battmgr, pval->intval);

	switch (psp) {
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD:
		return qcom_battmgr_set_charge_start_threshold(battmgr, pval->intval);
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD:
		return qcom_battmgr_set_charge_end_threshold(battmgr, pval->intval);
	default:
		return -EINVAL;
	}

	return 0;
}

static const enum power_supply_property sc8280xp_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_POWER_NOW,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CHARGE_EMPTY,
	POWER_SUPPLY_PROP_CHARGE_NOW,
	POWER_SUPPLY_PROP_ENERGY_FULL_DESIGN,
	POWER_SUPPLY_PROP_ENERGY_FULL,
	POWER_SUPPLY_PROP_ENERGY_EMPTY,
	POWER_SUPPLY_PROP_ENERGY_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_MANUFACTURE_YEAR,
	POWER_SUPPLY_PROP_MANUFACTURE_MONTH,
	POWER_SUPPLY_PROP_MANUFACTURE_DAY,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_MANUFACTURER,
	POWER_SUPPLY_PROP_SERIAL_NUMBER,
};

static const struct power_supply_desc sc8280xp_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = sc8280xp_bat_props,
	.num_properties = ARRAY_SIZE(sc8280xp_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
};

static const enum power_supply_property x1e80100_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_VOLTAGE_MAX_DESIGN,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_POWER_NOW,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CHARGE_EMPTY,
	POWER_SUPPLY_PROP_CHARGE_NOW,
	POWER_SUPPLY_PROP_ENERGY_FULL_DESIGN,
	POWER_SUPPLY_PROP_ENERGY_FULL,
	POWER_SUPPLY_PROP_ENERGY_EMPTY,
	POWER_SUPPLY_PROP_ENERGY_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_MANUFACTURE_YEAR,
	POWER_SUPPLY_PROP_MANUFACTURE_MONTH,
	POWER_SUPPLY_PROP_MANUFACTURE_DAY,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_MANUFACTURER,
	POWER_SUPPLY_PROP_SERIAL_NUMBER,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
};

static const struct power_supply_desc x1e80100_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = x1e80100_bat_props,
	.num_properties = ARRAY_SIZE(x1e80100_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
	.set_property = qcom_battmgr_bat_set_property,
	.property_is_writeable = qcom_battmgr_bat_is_writeable,
};

static const enum power_supply_property martini_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_VOLTAGE_OCV,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_TIME_TO_FULL_AVG,
	POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG,
	POWER_SUPPLY_PROP_POWER_NOW,
};

static int martini_battmgr_bat_is_writeable(struct power_supply *psy,
					 enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT;
}

static const enum power_supply_property sm8350_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_VOLTAGE_OCV,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_TIME_TO_FULL_AVG,
	POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG,
	POWER_SUPPLY_PROP_INTERNAL_RESISTANCE,
	POWER_SUPPLY_PROP_STATE_OF_HEALTH,
	POWER_SUPPLY_PROP_POWER_NOW,
};

static const struct power_supply_desc sm8350_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = sm8350_bat_props,
	.num_properties = ARRAY_SIZE(sm8350_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
};

static const enum power_supply_property sm8550_bat_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_VOLTAGE_OCV,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_TIME_TO_FULL_AVG,
	POWER_SUPPLY_PROP_TIME_TO_EMPTY_AVG,
	POWER_SUPPLY_PROP_INTERNAL_RESISTANCE,
	POWER_SUPPLY_PROP_STATE_OF_HEALTH,
	POWER_SUPPLY_PROP_POWER_NOW,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_START_THRESHOLD,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_END_THRESHOLD,
};

static const struct power_supply_desc sm8550_bat_psy_desc = {
	.name = "qcom-battmgr-bat",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = sm8550_bat_props,
	.num_properties = ARRAY_SIZE(sm8550_bat_props),
	.get_property = qcom_battmgr_bat_get_property,
	.set_property = qcom_battmgr_bat_set_property,
	.property_is_writeable = qcom_battmgr_bat_is_writeable,
};

static int qcom_battmgr_ac_get_property(struct power_supply *psy,
					enum power_supply_property psp,
					union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	int ret;

	if (!battmgr->service_up)
		return -EAGAIN;

	ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
	if (ret)
		return ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = battmgr->ac.online;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static const enum power_supply_property sc8280xp_ac_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static const struct power_supply_desc sc8280xp_ac_psy_desc = {
	.name = "qcom-battmgr-ac",
	.type = POWER_SUPPLY_TYPE_MAINS,
	.properties = sc8280xp_ac_props,
	.num_properties = ARRAY_SIZE(sc8280xp_ac_props),
	.get_property = qcom_battmgr_ac_get_property,
};

static const u8 sm8350_usb_prop_map[] = {
	[POWER_SUPPLY_PROP_ONLINE] = USB_ONLINE,
	[POWER_SUPPLY_PROP_VOLTAGE_NOW] = USB_VOLT_NOW,
	[POWER_SUPPLY_PROP_VOLTAGE_MAX] = USB_VOLT_MAX,
	[POWER_SUPPLY_PROP_CURRENT_NOW] = USB_CURR_NOW,
	[POWER_SUPPLY_PROP_CURRENT_MAX] = USB_CURR_MAX,
	[POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT] = USB_INPUT_CURR_LIMIT,
	[POWER_SUPPLY_PROP_USB_TYPE] = USB_ADAP_TYPE,
};

static int qcom_battmgr_usb_sm8350_update(struct qcom_battmgr *battmgr,
					  enum power_supply_property psp)
{
	unsigned int prop;
	int ret;

	if (psp >= ARRAY_SIZE(sm8350_usb_prop_map))
		return -EINVAL;

	prop = sm8350_usb_prop_map[psp];
	if (battmgr->martini && psp == POWER_SUPPLY_PROP_USB_TYPE)
		prop = USB_ADAP_TYPE;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, prop, 0);
	mutex_unlock(&battmgr->lock);

	return ret;
}

static int qcom_battmgr_usb_get_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	int ret;

	if (!battmgr->service_up)
		return -EAGAIN;

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100)
		ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
	else
		ret = qcom_battmgr_usb_sm8350_update(battmgr, psp);
	if (ret)
		return ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = battmgr->usb.online;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = battmgr->usb.voltage_now;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = battmgr->usb.voltage_max;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		val->intval = battmgr->usb.current_now;
		break;
	case POWER_SUPPLY_PROP_CURRENT_MAX:
		val->intval = battmgr->usb.current_max;
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		val->intval = battmgr->usb.current_limit;
		break;
	case POWER_SUPPLY_PROP_USB_TYPE:
		val->intval = battmgr->martini ?
			martini_battmgr_usb_type(battmgr->usb.adapter_type) :
			battmgr->usb.usb_type;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static const enum power_supply_property sc8280xp_usb_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static const struct power_supply_desc sc8280xp_usb_psy_desc = {
	.name = "qcom-battmgr-usb",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = sc8280xp_usb_props,
	.num_properties = ARRAY_SIZE(sc8280xp_usb_props),
	.get_property = qcom_battmgr_usb_get_property,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
		     BIT(POWER_SUPPLY_USB_TYPE_SDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_CDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_ACA)     |
		     BIT(POWER_SUPPLY_USB_TYPE_C)       |
		     BIT(POWER_SUPPLY_USB_TYPE_PD)      |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_DRP)  |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_PPS)  |
		     BIT(POWER_SUPPLY_USB_TYPE_APPLE_BRICK_ID),
};

static int martini_battmgr_usb_is_writeable(struct power_supply *psy,
					 enum power_supply_property psp)
{
	return psp == POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT;
}

static int martini_battmgr_usb_set_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 const union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	u32 limit = val->intval < 0 ? U32_MAX : val->intval;
	int ret;

	if (!READ_ONCE(battmgr->service_up))
		return -EAGAIN;
	if (psp != POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT)
		return -EINVAL;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					    USB_ADAP_TYPE, 0);
	if (ret)
		goto unlock;
	/* Match the stock driver's SDP/PD-only input limit policy. */
	if (battmgr->usb.adapter_type != 1 && battmgr->usb.adapter_type != 6) {
		ret = -EINVAL;
		goto unlock;
	}
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_SET,
					    USB_INPUT_CURR_LIMIT, limit);
unlock:
	mutex_unlock(&battmgr->lock);
	return ret;
}

static const enum power_supply_property martini_usb_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_USB_TYPE,
};

static const enum power_supply_property sm8350_usb_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_USB_TYPE,
};

static const struct power_supply_desc sm8350_usb_psy_desc = {
	.name = "qcom-battmgr-usb",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = sm8350_usb_props,
	.num_properties = ARRAY_SIZE(sm8350_usb_props),
	.get_property = qcom_battmgr_usb_get_property,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
		     BIT(POWER_SUPPLY_USB_TYPE_SDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_CDP)     |
		     BIT(POWER_SUPPLY_USB_TYPE_ACA)     |
		     BIT(POWER_SUPPLY_USB_TYPE_C)       |
		     BIT(POWER_SUPPLY_USB_TYPE_PD)      |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_DRP)  |
		     BIT(POWER_SUPPLY_USB_TYPE_PD_PPS)  |
		     BIT(POWER_SUPPLY_USB_TYPE_APPLE_BRICK_ID),
};

static const u8 sm8350_wls_prop_map[] = {
	[POWER_SUPPLY_PROP_ONLINE] = WLS_ONLINE,
	[POWER_SUPPLY_PROP_VOLTAGE_NOW] = WLS_VOLT_NOW,
	[POWER_SUPPLY_PROP_VOLTAGE_MAX] = WLS_VOLT_MAX,
	[POWER_SUPPLY_PROP_CURRENT_NOW] = WLS_CURR_NOW,
	[POWER_SUPPLY_PROP_CURRENT_MAX] = WLS_CURR_MAX,
};

static int qcom_battmgr_wls_sm8350_update(struct qcom_battmgr *battmgr,
					  enum power_supply_property psp)
{
	unsigned int prop;
	int ret;

	if (psp >= ARRAY_SIZE(sm8350_wls_prop_map))
		return -EINVAL;

	prop = sm8350_wls_prop_map[psp];

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_WLS_PROPERTY_GET, prop, 0);
	mutex_unlock(&battmgr->lock);

	return ret;
}

static int qcom_battmgr_wls_get_property(struct power_supply *psy,
					 enum power_supply_property psp,
					 union power_supply_propval *val)
{
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	int ret;

	if (!battmgr->service_up)
		return -EAGAIN;

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100)
		ret = qcom_battmgr_bat_sc8280xp_update(battmgr, psp);
	else
		ret = qcom_battmgr_wls_sm8350_update(battmgr, psp);
	if (ret < 0)
		return ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = battmgr->wireless.online;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		val->intval = battmgr->wireless.voltage_now;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		val->intval = battmgr->wireless.voltage_max;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		val->intval = battmgr->wireless.current_now;
		break;
	case POWER_SUPPLY_PROP_CURRENT_MAX:
		val->intval = battmgr->wireless.current_max;
		break;
	default:
		return -EINVAL;
	}

	return 0;
}

static const enum power_supply_property sc8280xp_wls_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
};

static const struct power_supply_desc sc8280xp_wls_psy_desc = {
	.name = "qcom-battmgr-wls",
	.type = POWER_SUPPLY_TYPE_WIRELESS,
	.properties = sc8280xp_wls_props,
	.num_properties = ARRAY_SIZE(sc8280xp_wls_props),
	.get_property = qcom_battmgr_wls_get_property,
};

static const enum power_supply_property sm8350_wls_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
};

static const struct power_supply_desc sm8350_wls_psy_desc = {
	.name = "qcom-battmgr-wls",
	.type = POWER_SUPPLY_TYPE_WIRELESS,
	.properties = sm8350_wls_props,
	.num_properties = ARRAY_SIZE(sm8350_wls_props),
	.get_property = qcom_battmgr_wls_get_property,
};

static void qcom_battmgr_notification(struct qcom_battmgr *battmgr,
				      const struct qcom_battmgr_message *msg,
				      int len)
{
	size_t payload_len = len - sizeof(struct pmic_glink_hdr);
	unsigned int notification;

	if (payload_len != sizeof(msg->notification)) {
		dev_warn(battmgr->dev, "ignoring notification with invalid length\n");
		return;
	}

	notification = le32_to_cpu(msg->notification);
	notification &= 0xff;
	if (battmgr->martini) {
		switch (notification) {
		case 0x59: /* BC_CHG_STATUS_GET requests an AP response. */
			schedule_work(&battmgr->martini_vooc_status_work);
			return;
		case 0x47: /* ADSP VOOC state changed. */
		case 0x55: /* PD SuperVOOC adapter detected. */
		case 0x56: /* Charger inserted. */
		case 0x57: /* Charger removed. */
		case 0x67: /* Abnormal PD SuperVOOC adapter. */
			dev_info(battmgr->dev, "martini_vooc_notify: event=%#x\n",
				 notification);
			mod_delayed_work(system_freezable_wq, &battmgr->martini_snapshot, 0);
			power_supply_changed(battmgr->bat_psy);
			power_supply_changed(battmgr->usb_psy);
			return;
		}
	}
	switch (notification) {
	case NOTIF_BAT_INFO:
		battmgr->info.valid = false;
		fallthrough;
	case NOTIF_BAT_STATUS:
	case NOTIF_BAT_PROPERTY:
	case NOTIF_BAT_CHARGING_STATE:
		power_supply_changed(battmgr->bat_psy);
		break;
	case 0x39: /* Original Oplus USB online/offline and APSD notifications. */
	case 0x3a:
	case 0x3d:
	case 0x3e:
	case 0x3f:
	case NOTIF_USB_PROPERTY:
		power_supply_changed(battmgr->bat_psy);
		power_supply_changed(battmgr->usb_psy);
		if (battmgr->martini)
			queue_delayed_work(system_freezable_wq, &battmgr->martini_snapshot, 3 * HZ);
		break;
	case NOTIF_WLS_PROPERTY:
		power_supply_changed(battmgr->wls_psy);
		break;
	default:
		dev_err(battmgr->dev, "unknown notification: %#x\n", notification);
		break;
	}
}

static void qcom_battmgr_sc8280xp_strcpy(char *dest, const char *src)
{
	size_t len = src[0];

	/* Some firmware versions return Pascal-style strings */
	if (len < BATTMGR_STRING_LEN && len == strnlen(src + 1, BATTMGR_STRING_LEN - 1)) {
		memcpy(dest, src + 1, len);
		dest[len] = '\0';
	} else {
		strscpy(dest, src, BATTMGR_STRING_LEN);
	}
}

static unsigned int qcom_battmgr_sc8280xp_parse_technology(const char *chemistry)
{
	if ((!strncmp(chemistry, "LIO", BATTMGR_CHEMISTRY_LEN)) ||
	    (!strncmp(chemistry, "OOI", BATTMGR_CHEMISTRY_LEN)))
		return POWER_SUPPLY_TECHNOLOGY_LION;
	if (!strncmp(chemistry, "LIP", BATTMGR_CHEMISTRY_LEN) ||
	    !strncmp(chemistry, "LiP", BATTMGR_CHEMISTRY_LEN))
		return POWER_SUPPLY_TECHNOLOGY_LIPO;

	pr_err("Unknown battery technology '%s'\n", chemistry);
	return POWER_SUPPLY_TECHNOLOGY_UNKNOWN;
}

static unsigned int qcom_battmgr_sc8280xp_convert_temp(unsigned int temperature)
{
	return DIV_ROUND_CLOSEST(temperature, 10);
}

/*
 * The charger supplies' online state comes from the battery status response,
 * and the firmware sends no notification of its own when it changes, so
 * announce the change here. A supply that is not registered yet announces its
 * state when it is.
 */
static void qcom_battmgr_sc8280xp_set_online(struct power_supply *psy,
					     bool *online, bool value)
{
	if (*online == value)
		return;

	*online = value;
	if (psy)
		power_supply_changed(psy);
}

static void qcom_battmgr_sc8280xp_callback(struct qcom_battmgr *battmgr,
					   const struct qcom_battmgr_message *resp,
					   size_t len)
{
	unsigned int opcode = le32_to_cpu(resp->hdr.opcode);
	unsigned int power_state;
	unsigned int source;
	unsigned int state;
	size_t payload_len = len - sizeof(struct pmic_glink_hdr);

	if (payload_len < sizeof(__le32)) {
		dev_warn(battmgr->dev, "invalid payload length for %#x: %zd\n",
			 opcode, len);
		return;
	}

	switch (opcode) {
	case BATTMGR_REQUEST_NOTIFICATION:
		battmgr->error = 0;
		break;
	case BATTMGR_BAT_INFO:
		/* some firmware versions report an extra __le32 at the end of the payload */
		if (payload_len != sizeof(resp->info) &&
		    payload_len != (sizeof(resp->info) + sizeof(__le32))) {
			dev_warn(battmgr->dev,
				 "invalid payload length for battery information request: %zd\n",
				 payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->unit = le32_to_cpu(resp->info.power_unit);

		battmgr->info.present = true;
		battmgr->info.design_capacity = le32_to_cpu(resp->info.design_capacity) * 1000;
		battmgr->info.last_full_capacity = le32_to_cpu(resp->info.last_full_capacity) * 1000;
		battmgr->info.voltage_max_design = le32_to_cpu(resp->info.design_voltage) * 1000;
		battmgr->info.capacity_low = le32_to_cpu(resp->info.capacity_low) * 1000;
		battmgr->info.cycle_count = le32_to_cpu(resp->info.cycle_count);
		qcom_battmgr_sc8280xp_strcpy(battmgr->info.model_number, resp->info.model_number);
		qcom_battmgr_sc8280xp_strcpy(battmgr->info.serial_number, resp->info.serial_number);
		battmgr->info.technology = qcom_battmgr_sc8280xp_parse_technology(resp->info.battery_chemistry);
		qcom_battmgr_sc8280xp_strcpy(battmgr->info.oem_info, resp->info.oem_info);
		battmgr->info.day = resp->info.day;
		battmgr->info.month = resp->info.month;
		battmgr->info.year = le16_to_cpu(resp->info.year);
		break;
	case BATTMGR_BAT_STATUS:
		if (payload_len != sizeof(resp->status)) {
			dev_warn(battmgr->dev,
				 "invalid payload length for battery status request: %zd\n",
				 payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->status.capacity = le32_to_cpu(resp->status.capacity) * 1000;
		battmgr->status.power_now = le32_to_cpu(resp->status.rate) * 1000;
		battmgr->status.voltage_now = le32_to_cpu(resp->status.battery_voltage) * 1000;
		battmgr->status.temperature = qcom_battmgr_sc8280xp_convert_temp(le32_to_cpu(resp->status.temperature));

		state = le32_to_cpu(resp->status.battery_state);
		power_state = le32_to_cpu(resp->status.power_state);
		if (state & BIT(0))
			battmgr->status.status = POWER_SUPPLY_STATUS_DISCHARGING;
		else if (state & BIT(1))
			battmgr->status.status = POWER_SUPPLY_STATUS_CHARGING;
		else if ((power_state & BIT(0)) &&
			 battmgr->info.last_full_capacity &&
			 battmgr->status.capacity >= battmgr->info.last_full_capacity)
			battmgr->status.status = POWER_SUPPLY_STATUS_FULL;
		else
			battmgr->status.status = POWER_SUPPLY_STATUS_NOT_CHARGING;

		source = le32_to_cpu(resp->status.charging_source);
		qcom_battmgr_sc8280xp_set_online(battmgr->ac_psy, &battmgr->ac.online,
						 source == BATTMGR_CHARGING_SOURCE_AC);
		qcom_battmgr_sc8280xp_set_online(battmgr->usb_psy, &battmgr->usb.online,
						 source == BATTMGR_CHARGING_SOURCE_USB);
		qcom_battmgr_sc8280xp_set_online(battmgr->wls_psy, &battmgr->wireless.online,
						 source == BATTMGR_CHARGING_SOURCE_WIRELESS);
		if (battmgr->info.last_full_capacity != 0) {
			/*
			 * 100 * battmgr->status.capacity can overflow a 32bit
			 * unsigned integer. FW readings are in m{W/A}h, which
			 * are multiplied by 1000 converting them to u{W/A}h,
			 * the format the power_supply API expects.
			 * To avoid overflow use the original value for dividend
			 * and convert the divider back to m{W/A}h, which can be
			 * done without any loss of precision.
			 */
			battmgr->status.percent =
				(100 * le32_to_cpu(resp->status.capacity)) /
				(battmgr->info.last_full_capacity / 1000);
		} else {
			/*
			 * Let the sysfs handler know no data is available at
			 * this time.
			 */
			battmgr->status.percent = (unsigned int)-1;
		}
		break;
	case BATTMGR_BAT_DISCHARGE_TIME:
		battmgr->status.discharge_time = le32_to_cpu(resp->time);
		break;
	case BATTMGR_BAT_CHARGE_TIME:
		battmgr->status.charge_time = le32_to_cpu(resp->time);
		break;
	case BATTMGR_CHG_CTRL_LIMIT_EN:
		battmgr->error = 0;
		break;
	default:
		dev_warn(battmgr->dev, "unknown message %#x\n", opcode);
		break;
	}

	complete(&battmgr->ack);
}

static void qcom_battmgr_sm8350_callback(struct qcom_battmgr *battmgr,
					 const struct qcom_battmgr_message *resp,
					 size_t len)
{
	unsigned int property;
	unsigned int opcode = le32_to_cpu(resp->hdr.opcode);
	size_t payload_len = len - sizeof(struct pmic_glink_hdr);
	unsigned int val;

	if (payload_len < sizeof(__le32)) {
		dev_warn(battmgr->dev, "invalid payload length for %#x: %zd\n",
			 opcode, len);
		return;
	}

	switch (opcode) {
	case BATTMGR_BAT_PROPERTY_GET:
		property = le32_to_cpu(resp->intval.property);
		if (property == BATT_MODEL_NAME) {
			if (payload_len != sizeof(resp->strval)) {
				dev_warn(battmgr->dev,
					 "invalid payload length for BATT_MODEL_NAME request: %zd\n",
					 payload_len);
				battmgr->error = -ENODATA;
				return;
			}
		} else {
			if (payload_len != sizeof(resp->intval)) {
				dev_warn(battmgr->dev,
					 "invalid payload length for %#x request: %zd\n",
					 property, payload_len);
				battmgr->error = -ENODATA;
				return;
			}

			battmgr->error = le32_to_cpu(resp->intval.result);
			if (battmgr->error)
				goto out_complete;
		}

		switch (property) {
		case MARTINI_BATT_CHARGE_ENABLE:
			battmgr->info.martini_charge_enable = le32_to_cpu(resp->intval.value);
			break;
		case MARTINI_BATT_AUTH:
			battmgr->info.martini_auth = le32_to_cpu(resp->intval.value);
			break;
		case MARTINI_BATT_HMAC:
			battmgr->info.martini_hmac = le32_to_cpu(resp->intval.value);
			break;
		case BATT_STATUS:
			battmgr->status.status = le32_to_cpu(resp->intval.value);
			break;
		case BATT_HEALTH:
			val = le32_to_cpu(resp->intval.value);
			if (battmgr->martini) {
				if (val > 14)
					val = POWER_SUPPLY_HEALTH_UNKNOWN;
				else if (val >= 5)
					val++;
			}
			battmgr->status.health = val;
			break;
		case BATT_PRESENT:
			battmgr->info.present = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_TYPE:
			battmgr->info.charge_type = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CAPACITY:
			battmgr->status.percent = le32_to_cpu(resp->intval.value) / 100;
			break;
		case BATT_SOH:
			battmgr->status.soh_percent = le32_to_cpu(resp->intval.value);
			break;
		case BATT_VOLT_OCV:
			battmgr->status.voltage_ocv = le32_to_cpu(resp->intval.value);
			break;
		case BATT_VOLT_NOW:
			battmgr->status.voltage_now = le32_to_cpu(resp->intval.value);
			break;
		case BATT_VOLT_MAX:
			battmgr->info.voltage_max = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_CTRL_LIM_MAX:
			battmgr->info.charge_limit_max = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CURR_NOW:
			battmgr->status.current_now = le32_to_cpu(resp->intval.value);
			break;
		case BATT_TEMP:
			val = le32_to_cpu(resp->intval.value);
			battmgr->status.temperature = DIV_ROUND_CLOSEST(val, 10);
			break;
		case BATT_TECHNOLOGY:
			battmgr->info.technology = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_COUNTER:
			battmgr->info.charge_count = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CYCLE_COUNT:
			battmgr->info.cycle_count = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_FULL_DESIGN:
			battmgr->info.design_capacity = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_FULL:
			battmgr->info.last_full_capacity = le32_to_cpu(resp->intval.value);
			break;
		case BATT_MODEL_NAME:
			strscpy(battmgr->info.model_number, resp->strval.model, BATTMGR_STRING_LEN);
			break;
		case BATT_TTF_AVG:
			battmgr->status.charge_time = le32_to_cpu(resp->intval.value);
			break;
		case BATT_TTE_AVG:
			battmgr->status.discharge_time = le32_to_cpu(resp->intval.value);
			break;
		case BATT_RESISTANCE:
			battmgr->status.resistance = le32_to_cpu(resp->intval.value);
			break;
		case BATT_POWER_NOW:
			battmgr->status.power_now = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_CTRL_START_THR:
			battmgr->info.charge_ctrl_start = le32_to_cpu(resp->intval.value);
			break;
		case BATT_CHG_CTRL_END_THR:
			battmgr->info.charge_ctrl_end = le32_to_cpu(resp->intval.value);
			break;
		default:
			dev_warn(battmgr->dev, "unknown property %#x\n", property);
			break;
		}
		break;
	case BATTMGR_USB_PROPERTY_GET:
		property = le32_to_cpu(resp->intval.property);
		if (payload_len != sizeof(resp->intval)) {
			dev_warn(battmgr->dev,
				 "invalid payload length for %#x request: %zd\n",
				 property, payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->error = le32_to_cpu(resp->intval.result);
		if (battmgr->error)
			goto out_complete;

		switch (property) {
		case MARTINI_USB_ADAPTER_SUBTYPE:
			battmgr->usb.adapter_subtype = le32_to_cpu(resp->intval.value);
			break;
		case MARTINI_USB_VOOC_STATUS:
			battmgr->usb.vooc_status = le32_to_cpu(resp->intval.value);
			break;
		case MARTINI_USB_VOOC_ENABLE:
			battmgr->usb.vooc_enable = le32_to_cpu(resp->intval.value);
			break;
		case MARTINI_USB_FAST_TYPE:
			battmgr->usb.fast_type = le32_to_cpu(resp->intval.value);
			break;
		case USB_ONLINE:
			battmgr->usb.online = le32_to_cpu(resp->intval.value);
			break;
		case USB_VOLT_NOW:
			battmgr->usb.voltage_now = le32_to_cpu(resp->intval.value);
			break;
		case USB_VOLT_MAX:
			battmgr->usb.voltage_max = le32_to_cpu(resp->intval.value);
			break;
		case USB_CURR_NOW:
			battmgr->usb.current_now = le32_to_cpu(resp->intval.value);
			break;
		case USB_CURR_MAX:
			battmgr->usb.current_max = le32_to_cpu(resp->intval.value);
			break;
		case USB_INPUT_CURR_LIMIT:
			battmgr->usb.current_limit = le32_to_cpu(resp->intval.value);
			break;
		case USB_ADAP_TYPE:
			battmgr->usb.adapter_type = le32_to_cpu(resp->intval.value);
			break;
		case USB_TYPE:
			battmgr->usb.usb_type = le32_to_cpu(resp->intval.value);
			break;
		default:
			dev_warn(battmgr->dev, "unknown property %#x\n", property);
			break;
		}
		break;
	case BATTMGR_WLS_PROPERTY_GET:
		property = le32_to_cpu(resp->intval.property);
		if (payload_len != sizeof(resp->intval)) {
			dev_warn(battmgr->dev,
				 "invalid payload length for %#x request: %zd\n",
				 property, payload_len);
			battmgr->error = -ENODATA;
			return;
		}

		battmgr->error = le32_to_cpu(resp->intval.result);
		if (battmgr->error)
			goto out_complete;

		switch (property) {
		case WLS_ONLINE:
			battmgr->wireless.online = le32_to_cpu(resp->intval.value);
			break;
		case WLS_VOLT_NOW:
			battmgr->wireless.voltage_now = le32_to_cpu(resp->intval.value);
			break;
		case WLS_VOLT_MAX:
			battmgr->wireless.voltage_max = le32_to_cpu(resp->intval.value);
			break;
		case WLS_CURR_NOW:
			battmgr->wireless.current_now = le32_to_cpu(resp->intval.value);
			break;
		case WLS_CURR_MAX:
			battmgr->wireless.current_max = le32_to_cpu(resp->intval.value);
			break;
		default:
			dev_warn(battmgr->dev, "unknown property %#x\n", property);
			break;
		}
		break;
	case BATTMGR_BAT_PROPERTY_SET:
	case BATTMGR_USB_PROPERTY_SET:
		if (payload_len != sizeof(resp->intval)) {
			battmgr->error = -ENODATA;
			break;
		}
		battmgr->error = le32_to_cpu(resp->intval.result) ? -EIO : 0;
		break;
	case BATTMGR_REQUEST_NOTIFICATION:
	case BATTMGR_CHG_CTRL_LIMIT_EN:
		battmgr->error = 0;
		break;
	default:
		dev_warn(battmgr->dev, "unknown message %#x\n", opcode);
		break;
	}

out_complete:
	complete(&battmgr->ack);
}

static void qcom_battmgr_callback(const void *data, size_t len, void *priv)
{
	const struct pmic_glink_hdr *hdr = data;
	struct qcom_battmgr *battmgr = priv;
	unsigned int opcode = le32_to_cpu(hdr->opcode);

	if (battmgr->martini && opcode == MARTINI_OEM_READ_BUFFER) {
		const struct martini_gauge_response *resp = data;
		u32 bytes;
		unsigned int i;

		if (len != sizeof(*resp)) {
			battmgr->error = -ENODATA;
			complete(&battmgr->ack);
			return;
		}
		bytes = le32_to_cpu(resp->data_size);
		if (bytes < 9 * sizeof(__le32) || bytes > sizeof(resp->data) ||
		    bytes % sizeof(__le32)) {
			battmgr->error = -ENODATA;
			complete(&battmgr->ack);
			return;
		}
		for (i = 0; i < bytes / sizeof(__le32); i++)
			battmgr->martini_gauge[i] = le32_to_cpu(resp->data[i]);
		battmgr->martini_gauge_updated = jiffies;
		battmgr->martini_gauge_valid = true;
		battmgr->error = 0;
		complete(&battmgr->ack);
		return;
	}

	if (opcode == BATTMGR_NOTIFICATION)
		qcom_battmgr_notification(battmgr, data, len);
	else if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
		 battmgr->variant == QCOM_BATTMGR_X1E80100)
		qcom_battmgr_sc8280xp_callback(battmgr, data, len);
	else
		qcom_battmgr_sm8350_callback(battmgr, data, len);
}

/*
 * The ADSP runs the charger, the limits come from the application processor.
 * Temperature zones follow the stock LE2123 device tree, in 0.1 C, mA into the
 * pack and mV per cell, the pack has two in series. Charging is stopped without
 * a gauge reading.
 */
static const struct {
	int temp;
	int fcc;
	int vcell;
} oplus_charge_zones[] = {
	{   0,    0,    0 },
	{  50,  400, 4400 },
	{ 120,  900, 4400 },
	{ 430, 1500, 4400 },
	{ 450, 1000, 4400 },
	{ 500,  500, 4100 },
};

static const int oplus_icl_steps[] = { 500, 900, 1200, 1500, 1750, 2000 };

#define OPLUS_VBUS_MIN_UV	4500000

/* Raise the input limit in steps while the adapter holds its voltage. */
static int oplus_battmgr_raise_input(struct qcom_battmgr *battmgr, int max)
{
	int i, ret, done = 0;

	for (i = 0; i < ARRAY_SIZE(oplus_icl_steps) && oplus_icl_steps[i] <= max; i++) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_SET,
						    USB_INPUT_CURR_LIMIT,
						    oplus_icl_steps[i] * 1000);
		if (ret)
			return ret;
		msleep(90);
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						    USB_VOLT_NOW, 0);
		if (ret)
			return ret;
		if (battmgr->usb.voltage_now < OPLUS_VBUS_MIN_UV && i) {
			ret = qcom_battmgr_request_property(battmgr,
							    BATTMGR_USB_PROPERTY_SET,
							    USB_INPUT_CURR_LIMIT, done * 1000);
			return ret ?: done;
		}
		done = oplus_icl_steps[i];
	}

	return done;
}

static int oplus_battmgr_update_limits(struct qcom_battmgr *battmgr)
{
	union power_supply_propval temp = {};
	int i, ret, fcc = 0, vcell = 0, icl = 0;
	unsigned int type;

	if (!martini_battmgr_ext_gauge_property(battmgr, POWER_SUPPLY_PROP_TEMP, &temp)) {
		for (i = 0; i < ARRAY_SIZE(oplus_charge_zones); i++) {
			if (temp.intval < oplus_charge_zones[i].temp) {
				fcc = oplus_charge_zones[i].fcc;
				vcell = oplus_charge_zones[i].vcell;
				break;
			}
		}
	}

	guard(mutex)(&battmgr->lock);
	if (!READ_ONCE(battmgr->service_up))
		return 0;
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					    USB_ONLINE, 0);
	if (ret)
		return ret;
	if (!battmgr->usb.online) {
		battmgr->set_fcc = -1;
		battmgr->set_icl = -1;
		return 0;
	}

	if (fcc != battmgr->set_fcc || vcell != battmgr->set_vcell) {
		if (fcc) {
			ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_SET,
							    BATT_VOLT_MAX,
							    MARTINI_BATTERY_CELLS * vcell * 1000);
			ret = ret ?: qcom_battmgr_request_property(battmgr,
								   BATTMGR_BAT_PROPERTY_SET,
								   BATT_CHG_CTRL_LIM, fcc * 1000);
		}
		ret = ret ?: qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_SET,
							   OPLUS_BATT_CHG_EN, !!fcc);
		/* The input stays on without charging, it still runs the phone. */
		ret = ret ?: qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_SET,
							   OPLUS_USB_CHG_EN, 1);
		if (ret)
			return ret;
		battmgr->set_fcc = fcc;
		battmgr->set_vcell = vcell;
		dev_info(battmgr->dev, "charging limits: %d mA, %d mV per cell at %d\n",
			 fcc, vcell, temp.intval);
	}

	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					    USB_ADAP_TYPE, 0);
	if (ret)
		return ret;
	/* A plain USB port keeps the limit negotiated by the firmware. */
	type = martini_battmgr_usb_type(battmgr->usb.adapter_type);
	if (type == POWER_SUPPLY_USB_TYPE_DCP || type == POWER_SUPPLY_USB_TYPE_PD)
		icl = 2000;
	else if (type == POWER_SUPPLY_USB_TYPE_CDP)
		icl = 1500;
	if (icl && icl != battmgr->set_icl) {
		ret = oplus_battmgr_raise_input(battmgr, icl);
		if (ret < 0)
			return ret;
		battmgr->set_icl = icl;
		dev_info(battmgr->dev, "adapter type %u, input limit %d mA\n",
			 battmgr->usb.adapter_type, ret);
	}

	return 0;
}

static void oplus_battmgr_limit_worker(struct work_struct *work)
{
	struct qcom_battmgr *battmgr = container_of(to_delayed_work(work),
						    struct qcom_battmgr, limit_work);
	int ret = oplus_battmgr_update_limits(battmgr);

	if (ret)
		dev_warn_ratelimited(battmgr->dev, "charging limits: %d\n", ret);
	queue_delayed_work(system_freezable_power_efficient_wq, &battmgr->limit_work,
			   10 * HZ);
}

static void martini_battmgr_snapshot_worker(struct work_struct *work)
{
	struct qcom_battmgr *battmgr = container_of(to_delayed_work(work),
						  struct qcom_battmgr, martini_snapshot);
	int online, type, voltage, input, limit, max, status, current_ua, temperature, charge;
	bool connected;

	mutex_lock(&battmgr->lock);
	if (!READ_ONCE(battmgr->service_up)) {
		mutex_unlock(&battmgr->lock);
		return;
	}

	online = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ONLINE, 0);
	if (online) {
		mutex_unlock(&battmgr->lock);
		dev_warn(battmgr->dev, "martini_charge: USB_ONLINE error %d\n", online);
		return;
	}
	connected = battmgr->usb.online;
	if (!connected) {
		mutex_unlock(&battmgr->lock);
		dev_info(battmgr->dev, "martini_charge: online=0\n");
		return;
	}

	type = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_ADAP_TYPE, 0);
	voltage = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_VOLT_NOW, 0);
	input = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_CURR_NOW, 0);
	limit = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_INPUT_CURR_LIMIT, 0);
	max = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET, USB_CURR_MAX, 0);
	dev_info(battmgr->dev,
		 "martini_charge: online=1 type=%u(%d) vbus_uv=%u(%d) input_ua=%u(%d) icl_ua=%u(%d) max_ua=%u(%d)\n",
		 battmgr->usb.adapter_type, type, battmgr->usb.voltage_now, voltage,
		 battmgr->usb.current_now, input, battmgr->usb.current_limit, limit,
		 battmgr->usb.current_max, max);

	status = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_STATUS, 0);
	current_ua = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_CURR_NOW, 0);
	temperature = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_TEMP, 0);
	charge = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_CHG_COUNTER, 0);
	dev_info(battmgr->dev,
		 "martini_charge: status=%u(%d) battery_ua=%d(%d) temp_decic=%u(%d) counter_uah=%u(%d)\n",
		 battmgr->status.status, status, battmgr->status.current_now, current_ua,
		 battmgr->status.temperature, temperature, battmgr->info.charge_count, charge);
	{
		int auth_ret, hmac_ret, soh_ret, fcc_ret, design_ret, gauge_ret;

		auth_ret = martini_battmgr_request_auth(battmgr, MARTINI_BATT_AUTH);
		hmac_ret = martini_battmgr_request_auth(battmgr, MARTINI_BATT_HMAC);
		soh_ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_SOH, 0);
		fcc_ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_CHG_FULL, 0);
		design_ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET, BATT_CHG_FULL_DESIGN, 0);
		gauge_ret = martini_battmgr_update_gauge(battmgr);
		{
			int phase_ret;

			phase_ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
							 BATT_CHG_TYPE, 0);
			dev_info(battmgr->dev, "martini_charge_phase: raw_status=%u phase=%u ret=%d\n",
				 battmgr->status.status, battmgr->info.charge_type, phase_ret);
		}
		{
			int en, phy, phy_en, subtype, fast;

			en = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
						    MARTINI_BATT_CHARGE_ENABLE, 0);
			phy = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						     MARTINI_USB_VOOC_STATUS, 0);
			phy_en = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
							MARTINI_USB_VOOC_ENABLE, 0);
			subtype = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
							 MARTINI_USB_ADAPTER_SUBTYPE, 0);
			fast = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						      MARTINI_USB_FAST_TYPE, 0);
			dev_info(battmgr->dev,
				 "martini_vooc: charge_en=%u(%d) phy=%#x(%d) phy_en=%u(%d) subtype=%u(%d) fast_type=%#x(%d)\n",
				 battmgr->info.martini_charge_enable, en, battmgr->usb.vooc_status, phy,
				 battmgr->usb.vooc_enable, phy_en, battmgr->usb.adapter_subtype, subtype,
				 battmgr->usb.fast_type, fast);
		}
		dev_info(battmgr->dev,
			 "martini_oem_gauge: ret=%d cell_fcc_mah=%u cycles=%u raw_soh=%u pack_design_mah=%u cells=%u\n",
			 gauge_ret, battmgr->martini_gauge[6], battmgr->martini_gauge[7],
			 battmgr->martini_gauge[8], MARTINI_DESIGN_CAPACITY_MAH, MARTINI_BATTERY_CELLS);
		dev_info(battmgr->dev,
			 "martini_battery_health: auth=%u(%d) hmac=%u(%d) soh=%u(%d) fcc_uah=%u(%d) design_uah=%u(%d)\n",
			 battmgr->info.martini_auth, auth_ret, battmgr->info.martini_hmac, hmac_ret,
			 battmgr->status.soh_percent, soh_ret, battmgr->info.last_full_capacity, fcc_ret,
			 battmgr->info.design_capacity, design_ret);
	}
	mutex_unlock(&battmgr->lock);

	/* Stock firmware status can remain unchanged while actual current changes. */
	power_supply_changed(battmgr->bat_psy);
	power_supply_changed(battmgr->usb_psy);

	/* Keep sampling while external power is present. */
	queue_delayed_work(system_freezable_wq, &battmgr->martini_snapshot, 30 * HZ);
}

static void martini_battmgr_stop_snapshot(void *data)
{
	disable_delayed_work_sync(data);
}

/* PMIC GLINK callbacks must return before a synchronous request can complete. */
static void martini_vooc_status_worker(struct work_struct *work)
{
	struct qcom_battmgr *battmgr = container_of(work, struct qcom_battmgr,
						 martini_vooc_status_work);
	int ret;

	mutex_lock(&battmgr->lock);
	if (!READ_ONCE(battmgr->service_up)) {
		mutex_unlock(&battmgr->lock);
		return;
	}

	/* Match stock BATT_SEND_CHG_STATUS using the firmware's actual enable. */
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_GET,
					   MARTINI_BATT_CHARGE_ENABLE, 0);
	if (!ret)
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_BAT_PROPERTY_SET,
						   MARTINI_BATT_SEND_CHG_STATUS,
						   battmgr->info.martini_charge_enable);
	mutex_unlock(&battmgr->lock);
	dev_info(battmgr->dev, "martini_vooc_reply: charge-state response ret=%d\n", ret);
}

static void martini_battmgr_stop_vooc_status(void *data)
{
	cancel_work_sync(data);
}

static void qcom_battmgr_enable_worker(struct work_struct *work)
{
	struct qcom_battmgr *battmgr = container_of(work, struct qcom_battmgr, enable_work);
	struct qcom_battmgr_enable_request req = {
		.hdr.owner = cpu_to_le32(PMIC_GLINK_OWNER_BATTMGR),
		.hdr.type = cpu_to_le32(PMIC_GLINK_NOTIFY),
		.hdr.opcode = cpu_to_le32(BATTMGR_REQUEST_NOTIFICATION),
	};
	int ret;

	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request(battmgr, &req, sizeof(req));
	if (!ret && battmgr->martini) {
		int phy_ret;

		phy_ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						    MARTINI_USB_VOOC_ENABLE, 0);
		if (!phy_ret && !battmgr->usb.vooc_enable)
			phy_ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_SET,
							    MARTINI_USB_VOOC_ENABLE, 1);
		dev_info(battmgr->dev, "martini_vooc_init: stock PHY initialization ret=%d\n", phy_ret);
	}
	mutex_unlock(&battmgr->lock);
	if (ret)
		dev_err(battmgr->dev, "failed to request power notifications\n");
	if (battmgr->martini)
		queue_delayed_work(system_freezable_wq, &battmgr->martini_snapshot, 3 * HZ);
	if (battmgr->ext_gauge) {
		battmgr->set_fcc = -1;
		battmgr->set_icl = -1;
		mod_delayed_work(system_freezable_power_efficient_wq, &battmgr->limit_work,
				 3 * HZ);
	}
}

static void qcom_battmgr_pdr_notify(void *priv, int state)
{
	struct qcom_battmgr *battmgr = priv;

	if (state == SERVREG_SERVICE_STATE_UP) {
		battmgr->service_up = true;
		schedule_work(&battmgr->enable_work);
	} else {
		battmgr->service_up = false;
		battmgr->martini_gauge_valid = false;
	}
}

/* The original Oplus battery/charge_now ABI contains charger mV. */
static ssize_t martini_charge_now_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	unsigned int voltage;
	int ret;

	if (!READ_ONCE(battmgr->service_up))
		return -EAGAIN;
	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					    USB_VOLT_NOW, 0);
	voltage = battmgr->usb.voltage_now;
	mutex_unlock(&battmgr->lock);
	if (ret)
		return ret;
	return sysfs_emit(buf, "%u\n", voltage / 1000);
}

static struct device_attribute martini_charge_now_attr =
	__ATTR(charge_now, 0444, martini_charge_now_show, NULL);

static ssize_t martini_battery_health_show(struct device *dev,
					  struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	u32 property;
	int value = 0, ret;

	if (!READ_ONCE(battmgr->service_up))
		return -EAGAIN;
	mutex_lock(&battmgr->lock);
	if (!strcmp(attr->attr.name, "authenticate") || !strcmp(attr->attr.name, "hmac")) {
		property = !strcmp(attr->attr.name, "authenticate") ?
			MARTINI_BATT_AUTH : MARTINI_BATT_HMAC;
		ret = martini_battmgr_request_auth(battmgr, property);
		if (ret)
			goto unlock;
		value = property == MARTINI_BATT_AUTH ?
			battmgr->info.martini_auth : battmgr->info.martini_hmac;
		if (value < 0 || value > 1)
			ret = -ENODATA;
	} else {
		ret = martini_battmgr_update_gauge(battmgr);
		if (ret)
			goto unlock;
		if (!strcmp(attr->attr.name, "battery_fcc")) {
			if (!battmgr->martini_gauge[6] ||
			    battmgr->martini_gauge[6] > MARTINI_DESIGN_CAPACITY_MAH) {
				ret = -ENODATA;
				goto unlock;
			}
			value = battmgr->martini_gauge[6] * MARTINI_BATTERY_CELLS;
		} else if (!strcmp(attr->attr.name, "design_capacity")) {
			value = MARTINI_DESIGN_CAPACITY_MAH;
		} else if (!strcmp(attr->attr.name, "battery_cc")) {
			value = battmgr->martini_gauge[7];
		} else {
			value = martini_battmgr_gauge_soh(battmgr);
			if (value < 0) {
				ret = value;
				goto unlock;
			}
			if (!strcmp(attr->attr.name, "smartchg_soh_support"))
				value = 1;
		}
	}
unlock:
	mutex_unlock(&battmgr->lock);
	if (ret)
		return ret;
	return sysfs_emit(buf, "%d\n", value);
}

static struct device_attribute martini_auth_attr =
	__ATTR(authenticate, 0444, martini_battery_health_show, NULL);
static struct device_attribute martini_hmac_attr =
	__ATTR(hmac, 0444, martini_battery_health_show, NULL);
static struct device_attribute martini_soh_attr =
	__ATTR(battery_soh, 0444, martini_battery_health_show, NULL);
static struct device_attribute martini_ui_soh_attr =
	__ATTR(battery_ui_soh, 0444, martini_battery_health_show, NULL);
static struct device_attribute martini_soh_support_attr =
	__ATTR(smartchg_soh_support, 0444, martini_battery_health_show, NULL);
static struct device_attribute martini_fcc_attr =
	__ATTR(battery_fcc, 0444, martini_battery_health_show, NULL);
static struct device_attribute martini_design_attr =
	__ATTR(design_capacity, 0444, martini_battery_health_show, NULL);

static struct device_attribute martini_cc_attr =
	__ATTR(battery_cc, 0444, martini_battery_health_show, NULL);

static ssize_t martini_fast_charge_show(struct device *dev,
				       struct device_attribute *attr, char *buf)
{
	struct power_supply *psy = dev_get_drvdata(dev);
	struct qcom_battmgr *battmgr = power_supply_get_drvdata(psy);
	u32 value, status;
	int ret;

	if (!READ_ONCE(battmgr->service_up))
		return -EAGAIN;
	mutex_lock(&battmgr->lock);
	ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
					    MARTINI_USB_VOOC_STATUS, 0);
	if (ret)
		goto unlock;
	status = battmgr->usb.vooc_status & 0xff;
	if (!strcmp(attr->attr.name, "fast_chg_type")) {
		ret = qcom_battmgr_request_property(battmgr, BATTMGR_USB_PROPERTY_GET,
						    MARTINI_USB_ADAPTER_SUBTYPE, 0);
		if (ret)
			goto unlock;
		value = battmgr->usb.adapter_subtype;
		/* Stock uses the adapter ID from VOOC status before USB subtype. */
		if (status == 1 || status == 2 || status == 8) {
			u32 adapter = (battmgr->usb.vooc_status >> 8) & 0x7f;

			if (!adapter) {
				ret = qcom_battmgr_request_property(battmgr,
					BATTMGR_USB_PROPERTY_GET, MARTINI_USB_FAST_TYPE, 0);
				if (ret)
					goto unlock;
				adapter = battmgr->usb.fast_type;
			}
			if (adapter)
				value = adapter;
		}
	} else if (!strcmp(attr->attr.name, "voocchg_ing")) {
		value = status == 2; /* Original ADSP_VPHY_FAST_NOTIFY_ONGOING. */
	} else if (!strcmp(attr->attr.name, "voocphy_status")) {
		value = battmgr->usb.vooc_status;
	} else {
		value = status == 1 || status == 2; /* PRESENT or ONGOING. */
	}
unlock:
	mutex_unlock(&battmgr->lock);
	if (ret)
		return ret;
	return sysfs_emit(buf, "%u\n", value);
}

static ssize_t martini_charge_technology_show(struct device *dev,
					    struct device_attribute *attr, char *buf)
{
	/* Stock 9RT DT qcom,vooc_project, a capability rather than active state. */
	return sysfs_emit(buf, "3\n");
}

static struct device_attribute martini_fast_charge_attr =
	__ATTR(fast_charge, 0444, martini_fast_charge_show, NULL);
static struct device_attribute martini_vooc_ing_attr =
	__ATTR(voocchg_ing, 0444, martini_fast_charge_show, NULL);
static struct device_attribute martini_fast_type_attr =
	__ATTR(fast_chg_type, 0444, martini_fast_charge_show, NULL);
static struct device_attribute martini_vooc_status_attr =
	__ATTR(voocphy_status, 0444, martini_fast_charge_show, NULL);
static struct device_attribute martini_charge_technology_attr =
	__ATTR(charge_technology, 0444, martini_charge_technology_show, NULL);

static struct attribute *martini_usb_attrs[] = {
	&martini_fast_type_attr.attr,
	&martini_vooc_status_attr.attr,
	NULL,
};

static const struct attribute_group martini_usb_group = {
	.attrs = martini_usb_attrs,
};

static const struct attribute_group *martini_usb_groups[] = {
	&martini_usb_group,
	NULL,
};

static struct attribute *martini_battery_attrs[] = {
	&martini_fast_charge_attr.attr,
	&martini_vooc_ing_attr.attr,
	&martini_charge_technology_attr.attr,
	&martini_cc_attr.attr,
	&martini_auth_attr.attr,
	&martini_hmac_attr.attr,
	&martini_soh_attr.attr,
	&martini_ui_soh_attr.attr,
	&martini_soh_support_attr.attr,
	&martini_fcc_attr.attr,
	&martini_design_attr.attr,
	&martini_charge_now_attr.attr,
	NULL,
};

static const struct attribute_group martini_battery_group = {
	.attrs = martini_battery_attrs,
};

static const struct attribute_group *martini_battery_groups[] = {
	&martini_battery_group,
	NULL,
};

static int martini_battmgr_hmac_proc_show(struct seq_file *file, void *unused)
{
	struct qcom_battmgr *battmgr = file->private;
	u32 hmac;
	int ret;

	if (!READ_ONCE(battmgr->service_up))
		return -EAGAIN;
	mutex_lock(&battmgr->lock);
	ret = martini_battmgr_request_auth(battmgr, MARTINI_BATT_HMAC);
	hmac = battmgr->info.martini_hmac;
	mutex_unlock(&battmgr->lock);
	if (ret)
		return ret;
	if (hmac > 1)
		return -ENODATA;
	seq_printf(file, "%u", hmac);
	return 0;
}

static int martini_battmgr_hmac_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, martini_battmgr_hmac_proc_show, pde_data(inode));
}

static const struct proc_ops martini_hmac_proc_ops = {
	.proc_open = martini_battmgr_hmac_proc_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static void martini_battmgr_remove_proc(void *data)
{
	struct qcom_battmgr *battmgr = data;

	proc_remove(battmgr->martini_charger_proc);
}

static void martini_battmgr_remove_virtual_charger(void *data)
{
	struct kobject *charger = data;

	sysfs_remove_link(charger, "usb");
	sysfs_remove_link(charger, "battery");
	kobject_put(charger);
}

static void martini_battmgr_remove_class(void *data)
{
	struct qcom_battmgr *battmgr = data;

	class_compat_remove_link(battmgr->martini_chg_class, &battmgr->usb_psy->dev);
	class_compat_remove_link(battmgr->martini_chg_class, &battmgr->bat_psy->dev);
	class_compat_unregister(battmgr->martini_chg_class);
}

static const struct of_device_id qcom_battmgr_of_variants[] = {
	{ .compatible = "qcom,sc8180x-pmic-glink", .data = (void *)QCOM_BATTMGR_SC8280XP },
	{ .compatible = "qcom,sc8280xp-pmic-glink", .data = (void *)QCOM_BATTMGR_SC8280XP },
	{ .compatible = "qcom,sm8550-pmic-glink", .data = (void *)QCOM_BATTMGR_SM8550 },
	{ .compatible = "qcom,x1e80100-pmic-glink", .data = (void *)QCOM_BATTMGR_X1E80100 },
	/* Unmatched devices falls back to QCOM_BATTMGR_SM8350 */
	{}
};

static char *qcom_battmgr_battery[] = { "battery" };

static void martini_battmgr_put_gauge(void *data)
{
	struct qcom_battmgr *battmgr = data;

	if (battmgr->gauge_psy)
		power_supply_put(battmgr->gauge_psy);
}

static int qcom_battmgr_probe(struct auxiliary_device *adev,
			      const struct auxiliary_device_id *id)
{
	const struct power_supply_desc *psy_desc;
	const struct power_supply_desc *usb_desc = &sm8350_usb_psy_desc;
	const struct power_supply_desc *wls_desc = &sm8350_wls_psy_desc;
	struct power_supply_desc *stock_descs;
	struct power_supply_config psy_cfg_supply = {};
	struct power_supply_config psy_cfg = {};
	const struct of_device_id *match;
	struct qcom_battmgr *battmgr;
	struct device *dev = &adev->dev;
	int ret;

	battmgr = devm_kzalloc(dev, sizeof(*battmgr), GFP_KERNEL);
	if (!battmgr)
		return -ENOMEM;

	battmgr->dev = dev;

	psy_cfg.drv_data = battmgr;
	psy_cfg.fwnode = dev_fwnode(&adev->dev);

	psy_cfg_supply.drv_data = battmgr;
	psy_cfg_supply.fwnode = dev_fwnode(&adev->dev);
	psy_cfg_supply.supplied_to = qcom_battmgr_battery;
	psy_cfg_supply.num_supplicants = 1;

	mutex_init(&battmgr->lock);
	init_completion(&battmgr->ack);

	match = of_match_device(qcom_battmgr_of_variants, dev->parent);
	if (match)
		battmgr->variant = (unsigned long)match->data;
	else
		battmgr->variant = QCOM_BATTMGR_SM8350;

	ret = qcom_battmgr_charge_control_thresholds_init(battmgr);
	if (ret < 0) {
		dev_warn(dev, "charge limit nvmem unavailable: %d\n", ret);
		ret = 0;
	}

	if (battmgr->variant == QCOM_BATTMGR_SC8280XP ||
	    battmgr->variant == QCOM_BATTMGR_X1E80100) {
		if (battmgr->variant == QCOM_BATTMGR_X1E80100)
			psy_desc = &x1e80100_bat_psy_desc;
		else
			psy_desc = &sc8280xp_bat_psy_desc;

		battmgr->bat_psy = devm_power_supply_register(dev, psy_desc, &psy_cfg);
		if (IS_ERR(battmgr->bat_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->bat_psy),
					     "failed to register battery power supply\n");

		battmgr->ac_psy = devm_power_supply_register(dev, &sc8280xp_ac_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->ac_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->ac_psy),
					     "failed to register AC power supply\n");

		battmgr->usb_psy = devm_power_supply_register(dev, &sc8280xp_usb_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->usb_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->usb_psy),
					     "failed to register USB power supply\n");

		battmgr->wls_psy = devm_power_supply_register(dev, &sc8280xp_wls_psy_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->wls_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->wls_psy),
					     "failed to register wireless charing power supply\n");
	} else {
		if (battmgr->variant == QCOM_BATTMGR_SM8550)
			psy_desc = &sm8550_bat_psy_desc;
		else
			psy_desc = &sm8350_bat_psy_desc;

		/* ColorOS expects the original SM8350 charger class names. */
		battmgr->martini = battmgr->variant == QCOM_BATTMGR_SM8350 &&
				    of_machine_is_compatible("oplus,sm8350");
		battmgr->ext_gauge = battmgr->martini &&
				     fwnode_property_present(dev_fwnode(dev), "oplus,gauge");
		if (battmgr->ext_gauge) {
			ret = devm_add_action_or_reset(dev, martini_battmgr_put_gauge, battmgr);
			if (ret)
				return ret;
		}
		if (battmgr->martini) {
			stock_descs = devm_kmalloc_array(dev, 3, sizeof(*stock_descs),
							GFP_KERNEL);
			if (!stock_descs)
				return -ENOMEM;

			stock_descs[0] = *psy_desc;
			stock_descs[1] = *usb_desc;
			stock_descs[2] = *wls_desc;
			psy_cfg.attr_grp = martini_battery_groups;
			psy_cfg_supply.attr_grp = martini_usb_groups;
			stock_descs[0].name = "battery";
			stock_descs[0].properties = martini_bat_props;
			stock_descs[0].num_properties = ARRAY_SIZE(martini_bat_props);
			stock_descs[0].set_property = qcom_battmgr_bat_set_property;
			stock_descs[0].property_is_writeable = martini_battmgr_bat_is_writeable;
			stock_descs[1].properties = martini_usb_props;
			stock_descs[1].num_properties = ARRAY_SIZE(martini_usb_props);
			stock_descs[1].set_property = martini_battmgr_usb_set_property;
			stock_descs[1].property_is_writeable = martini_battmgr_usb_is_writeable;
			stock_descs[1].name = "usb";
			stock_descs[2].name = "wireless";
			psy_desc = &stock_descs[0];
			usb_desc = &stock_descs[1];
			wls_desc = &stock_descs[2];
		}

		battmgr->bat_psy = devm_power_supply_register(dev, psy_desc, &psy_cfg);
		if (IS_ERR(battmgr->bat_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->bat_psy),
					     "failed to register battery power supply\n");

		battmgr->usb_psy = devm_power_supply_register(dev, usb_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->usb_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->usb_psy),
					     "failed to register USB power supply\n");

		psy_cfg_supply.attr_grp = NULL;
		battmgr->wls_psy = devm_power_supply_register(dev, wls_desc, &psy_cfg_supply);
		if (IS_ERR(battmgr->wls_psy))
			return dev_err_probe(dev, PTR_ERR(battmgr->wls_psy),
					     "failed to register wireless charing power supply\n");
	}

	dev_info(dev, "SM8350 battery manager registered\n");
	if (battmgr->martini)
		dev_info(dev, "Martini charger: stock thermal, mA current and charger mV contracts enabled\n");
	ret = devm_work_autocancel(dev, &battmgr->enable_work,
				   qcom_battmgr_enable_worker);
	if (ret)
		return ret;

	battmgr->client = devm_pmic_glink_client_alloc(dev, PMIC_GLINK_OWNER_BATTMGR,
						       qcom_battmgr_callback,
						       qcom_battmgr_pdr_notify,
						       battmgr);
	if (IS_ERR(battmgr->client))
		return PTR_ERR(battmgr->client);

	if (battmgr->martini) {
		INIT_WORK(&battmgr->martini_vooc_status_work, martini_vooc_status_worker);
		ret = devm_add_action_or_reset(dev, martini_battmgr_stop_vooc_status,
					       &battmgr->martini_vooc_status_work);
		if (ret)
			return ret;
		INIT_DELAYED_WORK(&battmgr->limit_work, oplus_battmgr_limit_worker);
		ret = devm_add_action_or_reset(dev, martini_battmgr_stop_snapshot,
					       &battmgr->limit_work);
		if (ret)
			return ret;
		INIT_DELAYED_WORK(&battmgr->martini_snapshot, martini_battmgr_snapshot_worker);
		ret = devm_add_action_or_reset(dev, martini_battmgr_stop_snapshot,
					       &battmgr->martini_snapshot);
		if (ret)
			return ret;
	}

	if (battmgr->martini) {
		battmgr->martini_chg_class = class_compat_register("oplus_chg");
		if (!battmgr->martini_chg_class)
			return -ENOMEM;
		ret = class_compat_create_link(battmgr->martini_chg_class,
					       &battmgr->bat_psy->dev);
		if (ret) {
			class_compat_unregister(battmgr->martini_chg_class);
			return ret;
		}
		ret = class_compat_create_link(battmgr->martini_chg_class,
					       &battmgr->usb_psy->dev);
		if (ret) {
			class_compat_remove_link(battmgr->martini_chg_class, &battmgr->bat_psy->dev);
			class_compat_unregister(battmgr->martini_chg_class);
			return ret;
		}
		ret = devm_add_action_or_reset(dev, martini_battmgr_remove_class, battmgr);
		if (ret)
			return ret;

		/* ColorOS also opens the fixed /devices/virtual/oplus_chg path. */
		battmgr->martini_virtual_charger = kobject_create_and_add(
			"oplus_chg", virtual_device_parent());
		if (!battmgr->martini_virtual_charger)
			return -ENOMEM;
		ret = devm_add_action_or_reset(dev, martini_battmgr_remove_virtual_charger,
					       battmgr->martini_virtual_charger);
		if (ret)
			return ret;
		ret = sysfs_create_link(battmgr->martini_virtual_charger,
					&battmgr->bat_psy->dev.kobj, "battery");
		if (ret)
			return ret;
		ret = sysfs_create_link(battmgr->martini_virtual_charger,
					&battmgr->usb_psy->dev.kobj, "usb");
		if (ret)
			return ret;

		battmgr->martini_charger_proc = proc_mkdir("charger", NULL);
		if (!battmgr->martini_charger_proc)
			return -ENOMEM;
		ret = devm_add_action_or_reset(dev, martini_battmgr_remove_proc, battmgr);
		if (ret)
			return ret;
		if (!proc_create_data("hmac", 0444, battmgr->martini_charger_proc,
				      &martini_hmac_proc_ops, battmgr))
			return -ENOMEM;
	}

	pmic_glink_client_register(battmgr->client);

	return 0;
}

static const struct auxiliary_device_id qcom_battmgr_id_table[] = {
	{ .name = "pmic_glink.power-supply", },
	{},
};
MODULE_DEVICE_TABLE(auxiliary, qcom_battmgr_id_table);

static struct auxiliary_driver qcom_battmgr_driver = {
	.name = "pmic_glink_power_supply",
	.probe = qcom_battmgr_probe,
	.id_table = qcom_battmgr_id_table,
};

module_auxiliary_driver(qcom_battmgr_driver);

MODULE_DESCRIPTION("Qualcomm PMIC GLINK battery manager driver");
MODULE_LICENSE("GPL");
