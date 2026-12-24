// SPDX-License-Identifier: GPL-2.0-only
/*
 * Samsung AMB670YF01 6.7" AMOLED DSI command-mode panel with DSC, behind a
 * Pixelworks Iris 5 bridge.
 *
 * Found on the OnePlus 9 Pro (oneplus,lemonadep). The vendor kernel runs the
 * bridge in analog bypass, where the DSI lanes are wired straight through to
 * the panel. This driver only powers and resets the bridge and makes sure it
 * is in bypass; its video processing is not used.
 *
 * Timings and tables are the fhd_sdc and wqhd_sdc entries, 60 and 120 Hz, of
 * the stock qcom,mdss_dsi_samsung_amb670yf01_dsc_cmd node.
 */

#include <linux/backlight.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>
#include <linux/spinlock.h>

#include <drm/display/drm_dsc.h>
#include <drm/display/drm_dsc_helper.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>
#include <drm/oplus_panel.h>

#include <video/mipi_display.h>
#include "martini-ssc-lcd.h"

#define AMB670YF01_DCS_WRITE_PPS	0x9e

/* Levels above this need the high brightness bits in the control register. */
#define AMB670YF01_NORMAL_MAX		2047
#define AMB670YF01_CTRL_NORMAL		0x20
#define AMB670YF01_CTRL_HBM		0xe0

/* The bridge counts pulses on its wakeup pin: 142 us high, 142 us low. */
#define IRIS_PULSE_US			142
#define IRIS_PULSE_GAP_US		10
#define IRIS_PULSE_SETTLE_US		227
#define IRIS_PULSES_ENTER_BYPASS	2
#define IRIS_PULSES_FORCE_BYPASS	6

struct amb670yf01_cmd {
	u8 type;
	u8 wait_ms;
	u8 len;
	u8 data[23];
};

static const struct amb670yf01_cmd amb670yf01_on_cmds[] = {
	{ 0x15,   0,  2, { 0x9d, 0x01 } },
	{ 0x05,   6,  1, { 0x11 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x22, 0xb9 } },
	{ 0x39,   0,  3, { 0xb9, 0xa1, 0xb1 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x3a, 0xb9 } },
	{ 0x15,   0,  2, { 0xb9, 0x05 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x26, 0xb9 } },
	{ 0x39,   0,  3, { 0xb9, 0x00, 0x00 } },
	{ 0x15,   0,  2, { 0xf7, 0x0f } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x24, 0xb9 } },
	{ 0x15,   0,  2, { 0xb9, 0x21 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x38, 0xb9 } },
	{ 0x15,   0,  2, { 0xb9, 0x05 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x2a, 0xb9 } },
	{ 0x39,   0,  3, { 0xb9, 0x00, 0x00 } },
	{ 0x15,   0,  2, { 0xf7, 0x0f } },
	{ 0x39, 121,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x16, 0xf2 } },
	{ 0x39,   0,  3, { 0xf2, 0x1b, 0x50 } },
	{ 0x39,   0,  3, { 0xbd, 0x21, 0x02 } },
	{ 0x15,   0,  2, { 0x60, 0x01 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x10, 0xbd } },
	{ 0x15,   0,  2, { 0xbd, 0x00 } },
	{ 0x15,   0,  2, { 0xf7, 0x0f } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  3, { 0xf2, 0x00, 0x01 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x15,   0,  2, { 0x35, 0x00 } },
	{ 0x15,   0,  2, { 0xb9, 0x00 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
};

/* The rest of the power-on table, after the resolution. */
static const struct amb670yf01_cmd amb670yf01_on_tail_cmds[] = {
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x2b, 0xf6 } },
	{ 0x39,   0,  4, { 0xf6, 0x60, 0x63, 0x69 } },
	{ 0x15,   0,  2, { 0xf7, 0x0f } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x46, 0xf4 } },
	{ 0x15,   0,  2, { 0xf4, 0x08 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x18, 0xb1 } },
	{ 0x39,   0,  2, { 0xb1, 0x05 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x0d, 0x63 } },
	{ 0x15,   0,  2, { 0x63, 0x01 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x0c, 0x63 } },
	{ 0x15,   0,  2, { 0x63, 0x00 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x15,   0,  2, { 0x53, 0x28 } },
	{ 0x15,   0,  2, { 0xf7, 0x0f } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x15,   0,  2, { 0x55, 0x00 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x52, 0x1f } },
	{ 0x15,   0,  2, { 0x1f, 0x02 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x54, 0x1f } },
	{ 0x15,   0,  2, { 0x1f, 0x00 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
};

/* Window and scaler of the panel, which has 1440x3216 pixels. */
static const struct amb670yf01_cmd amb670yf01_fhd_cmds[] = {
	{ 0x39,   0,  5, { 0x2a, 0x00, 0x00, 0x04, 0x37 } },
	{ 0x39,   0,  5, { 0x2b, 0x00, 0x00, 0x09, 0x6b } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  2, { 0xc3, 0x89 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x24, 0xc3 } },
	{ 0x39,   0, 18, { 0xc3, 0xfd, 0x00, 0xfd, 0x00, 0xfd, 0x00, 0xfd, 0x00, 0xfd, 0x00,
		0xfd, 0x00, 0xfd, 0x00, 0xfd, 0x00, 0xfd } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x3a, 0xc3 } },
	{ 0x39,   0, 18, { 0xc3, 0xb0, 0x00, 0xb0, 0x00, 0xb0, 0x00, 0xb0, 0x00, 0xb0, 0x00,
		0xb0, 0x00, 0xb0, 0x00, 0xb0, 0x00, 0xb0 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x50, 0xc3 } },
	{ 0x39,   0, 18, { 0xc3, 0x43, 0x00, 0x43, 0x00, 0x43, 0x00, 0x43, 0x00, 0x43, 0x00,
		0x43, 0x00, 0x43, 0x00, 0x43, 0x00, 0x43 } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x61, 0xc3 } },
	{ 0x39,   0, 23, { 0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xc0, 0xfe, 0x00, 0xfe, 0x00, 0xfe,
		0x00, 0xfe, 0x00, 0xfe, 0x00, 0xfe, 0x00, 0xfe, 0x00, 0xfe, 0x00, 0xfe } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
};

static const struct amb670yf01_cmd amb670yf01_wqhd_cmds[] = {
	{ 0x39,   0,  5, { 0x2a, 0x00, 0x00, 0x05, 0x9f } },
	{ 0x39,   0,  5, { 0x2b, 0x00, 0x00, 0x0c, 0x8f } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x15,   0,  2, { 0xc3, 0x00 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
};

/* The parts of the stock timing switch that depend on the refresh rate. */
#define AMB670YF01_REFRESH_CMDS(freq, sync, te) \
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x22, 0xb9 } }, \
	{ 0x39,   0,  3, { 0xb9, 0xa1, 0xb1 } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x3a, 0xb9 } }, \
	{ 0x15,   0,  2, { 0xb9, freq } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x26, 0xb9 } }, \
	{ 0x39,   0,  3, { 0xb9, 0x00, 0x00 } }, \
	{ 0x15,   0,  2, { 0xf7, 0x0f } }, \
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } }, \
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x24, 0xb9 } }, \
	{ 0x15,   0,  2, { 0xb9, 0x21 } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x38, 0xb9 } }, \
	{ 0x15,   0,  2, { 0xb9, freq } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x2a, 0xb9 } }, \
	{ 0x39,   0,  3, { 0xb9, 0x00, 0x00 } }, \
	{ 0x15,   0,  2, { 0xf7, 0x0f } }, \
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } }, \
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x16, 0xf2 } }, \
	{ 0x39,   0,  3, { 0xf2, 0x1b, 0x50 } }, \
	{ 0x39,   0,  3, { 0xbd, 0x21, 0x02 } }, \
	{ 0x15,   0,  2, { 0x60, sync } }, \
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x10, 0xbd } }, \
	{ 0x15,   0,  2, { 0xbd, te } }, \
	{ 0x15,   0,  2, { 0xf7, 0x0f } }, \
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } }

static const struct amb670yf01_cmd amb670yf01_60hz_cmds[] = {
	AMB670YF01_REFRESH_CMDS(0x05, 0x01, 0x00),
};

static const struct amb670yf01_cmd amb670yf01_120hz_cmds[] = {
	AMB670YF01_REFRESH_CMDS(0x02, 0x00, 0x10),
};

/* qcom,mdss-dsi-hbm-on-command */
static const struct amb670yf01_cmd amb670yf01_fod_on_cmds[] = {
	{ 0x15,   0,  2, { 0x53, 0xe0 } },
	{ 0x39,   8,  3, { 0x51, 0x0e, 0xff } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x01, 0xbd } },
	{ 0x15,   0,  2, { 0xbd, 0x02 } },
	{ 0x39,   0,  4, { 0xb0, 0x02, 0xb9, 0x65 } },
	{ 0x39,   0,  7, { 0x65, 0x00, 0xac, 0x00, 0xac, 0x00, 0xac } },
	{ 0x15,   0,  2, { 0xf7, 0x0f } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x0c, 0x63 } },
	{ 0x15,   0,  2, { 0x63, 0x20 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
};

/* qcom,mdss-dsi-hbm-off-command without its fixed brightness */
static const struct amb670yf01_cmd amb670yf01_fod_off_cmds[] = {
	{ 0x39,   0,  2, { 0x53, 0x28 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x0c, 0x63 } },
	{ 0x15,   0,  2, { 0x63, 0x00 } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x39,   0,  4, { 0xb0, 0x00, 0x01, 0xbd } },
	{ 0x15,   0,  2, { 0xbd, 0x02 } },
	{ 0x39,   0,  4, { 0xb0, 0x02, 0xb9, 0x65 } },
	{ 0x39,   0,  7, { 0x65, 0x01, 0x5e, 0x01, 0x5e, 0x01, 0x5e } },
	{ 0x15,   0,  2, { 0xf7, 0x0f } },
	{ 0x39,   0,  3, { 0xf0, 0xa5, 0xa5 } },
};

static const struct amb670yf01_cmd amb670yf01_lp1_cmds[] = {
	{ 0x05,   9,  1, { 0x28 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x15,   0,  2, { 0x53, 0x24 } },
	{ 0x15,   0,  2, { 0x49, 0x01 } },
	{ 0x39,   9,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x05,   0,  1, { 0x29 } },
};

static const struct amb670yf01_cmd amb670yf01_nolp_cmds[] = {
	{ 0x05,   9,  1, { 0x28 } },
	{ 0x39,   0,  3, { 0xf0, 0x5a, 0x5a } },
	{ 0x15,   0,  2, { 0x53, 0x28 } },
	{ 0x15,   0,  2, { 0x49, 0x02 } },
	{ 0x39,   9,  3, { 0xf0, 0xa5, 0xa5 } },
	{ 0x05,   0,  1, { 0x29 } },
};

static const struct regulator_bulk_data amb670yf01_supplies[] = {
	{ .supply = "vddio" },
	{ .supply = "vdd" },
	{ .supply = "bridge" },
};

struct amb670yf01 {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	struct drm_dsc_config dsc;
	struct regulator_bulk_data *supplies;
	struct clk *bridge_clk;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *vout_gpio;
	struct gpio_desc *bridge_reset_gpio;
	struct gpio_desc *bridge_wake_gpio;
	struct gpio_desc *bridge_bypass_gpio;
	spinlock_t pulse_lock;
	/* Serialises brightness writes against power transitions. */
	struct mutex lock;
	bool ready;
	bool display_on;
	bool hbm;
	bool fod_hbm;
	bool in_aod;
	bool refresh_120hz;
	bool wqhd;
};

static inline struct amb670yf01 *to_amb670yf01(struct drm_panel *panel)
{
	return container_of(panel, struct amb670yf01, panel);
}

static void amb670yf01_bridge_pulses(struct amb670yf01 *ctx, unsigned int count)
{
	unsigned long flags;

	spin_lock_irqsave(&ctx->pulse_lock, flags);
	while (count--) {
		gpiod_set_value(ctx->bridge_wake_gpio, 1);
		udelay(IRIS_PULSE_US);
		gpiod_set_value(ctx->bridge_wake_gpio, 0);
		udelay(IRIS_PULSE_US);
	}
	udelay(IRIS_PULSE_GAP_US);
	spin_unlock_irqrestore(&ctx->pulse_lock, flags);
	usleep_range(IRIS_PULSE_SETTLE_US, IRIS_PULSE_SETTLE_US + 100);
}

static bool amb670yf01_bridge_bypassed(struct amb670yf01 *ctx)
{
	int i;

	for (i = 0; i < 5; i++) {
		if (gpiod_get_value_cansleep(ctx->bridge_bypass_gpio) == 1)
			return true;
		usleep_range(3000, 3500);
	}

	return false;
}

/* The bridge normally leaves reset in bypass. Ask for it if it does not. */
static int amb670yf01_bridge_reset(struct amb670yf01 *ctx)
{
	static const u8 pulses[] = {
		0, IRIS_PULSES_ENTER_BYPASS, IRIS_PULSES_FORCE_BYPASS,
	};
	int i;

	for (i = 0; i < ARRAY_SIZE(pulses); i++) {
		gpiod_set_value_cansleep(ctx->bridge_reset_gpio, 1);
		usleep_range(1000, 1100);
		gpiod_set_value_cansleep(ctx->bridge_reset_gpio, 0);
		usleep_range(2000, 2100);
		if (pulses[i])
			amb670yf01_bridge_pulses(ctx, pulses[i]);
		if (amb670yf01_bridge_bypassed(ctx)) {
			dev_info(&ctx->dsi->dev, "bridge in bypass, pulses=%u\n",
				 pulses[i]);
			return 0;
		}
	}

	dev_err(&ctx->dsi->dev, "bridge did not enter bypass\n");
	return -EIO;
}

static int amb670yf01_power_on(struct amb670yf01 *ctx)
{
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(amb670yf01_supplies), ctx->supplies);
	if (ret)
		return ret;
	usleep_range(5000, 6000);
	gpiod_set_value_cansleep(ctx->vout_gpio, 1);

	ret = clk_prepare_enable(ctx->bridge_clk);
	if (ret) {
		gpiod_set_value_cansleep(ctx->vout_gpio, 0);
		regulator_bulk_disable(ARRAY_SIZE(amb670yf01_supplies), ctx->supplies);
		return ret;
	}
	usleep_range(5000, 6000);

	return 0;
}

static void amb670yf01_power_off(struct amb670yf01 *ctx)
{
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	gpiod_set_value_cansleep(ctx->bridge_reset_gpio, 1);
	clk_disable_unprepare(ctx->bridge_clk);
	gpiod_set_value_cansleep(ctx->vout_gpio, 0);
	regulator_bulk_disable(ARRAY_SIZE(amb670yf01_supplies), ctx->supplies);
}

static int amb670yf01_send(struct mipi_dsi_device *dsi, u8 type,
			   const void *data, size_t len)
{
	const struct mipi_dsi_msg msg = {
		.channel = dsi->channel,
		.type = type,
		.flags = MIPI_DSI_MSG_USE_LPM,
		.tx_buf = data,
		.tx_len = len,
	};
	ssize_t ret = dsi->host->ops->transfer(dsi->host, &msg);

	if (ret < 0) {
		dev_err(&dsi->dev, "write %#x (type %#x) failed: %zd\n",
			*(const u8 *)data, type, ret);
		return ret;
	}

	return 0;
}

static int amb670yf01_send_table(struct mipi_dsi_device *dsi,
				 const struct amb670yf01_cmd *cmds, int count)
{
	int i, ret;

	for (i = 0; i < count; i++) {
		ret = amb670yf01_send(dsi, cmds[i].type, cmds[i].data, cmds[i].len);
		if (ret)
			return ret;
		if (cmds[i].wait_ms)
			msleep(cmds[i].wait_ms);
	}

	return 0;
}

static int amb670yf01_apply_refresh(struct amb670yf01 *ctx)
{
	if (ctx->refresh_120hz)
		return amb670yf01_send_table(ctx->dsi, amb670yf01_120hz_cmds,
					     ARRAY_SIZE(amb670yf01_120hz_cmds));

	return amb670yf01_send_table(ctx->dsi, amb670yf01_60hz_cmds,
				     ARRAY_SIZE(amb670yf01_60hz_cmds));
}

static int amb670yf01_init_panel(struct amb670yf01 *ctx)
{
	struct mipi_dsi_device *dsi = ctx->dsi;
	struct drm_dsc_picture_parameter_set pps;
	u8 buf[1 + 89];
	int ret;

	/* The DSI host has computed ctx->dsc by now, see prepare_prev_first. */
	drm_dsc_pps_payload_pack(&pps, &ctx->dsc);
	buf[0] = AMB670YF01_DCS_WRITE_PPS;
	memcpy(&buf[1], &pps, sizeof(buf) - 1);
	ret = amb670yf01_send(dsi, MIPI_DSI_DCS_LONG_WRITE, buf, sizeof(buf));
	if (ret)
		return ret;

	ret = amb670yf01_send_table(dsi, amb670yf01_on_cmds,
				    ARRAY_SIZE(amb670yf01_on_cmds));
	if (ret)
		return ret;

	if (ctx->wqhd)
		ret = amb670yf01_send_table(dsi, amb670yf01_wqhd_cmds,
					    ARRAY_SIZE(amb670yf01_wqhd_cmds));
	else
		ret = amb670yf01_send_table(dsi, amb670yf01_fhd_cmds,
					    ARRAY_SIZE(amb670yf01_fhd_cmds));
	if (ret)
		return ret;

	ret = amb670yf01_send_table(dsi, amb670yf01_on_tail_cmds,
				    ARRAY_SIZE(amb670yf01_on_tail_cmds));
	if (ret)
		return ret;

	/* The initial sequence selects 60 Hz. */
	return READ_ONCE(ctx->refresh_120hz) ? amb670yf01_apply_refresh(ctx) : 0;
}

static int amb670yf01_prepare(struct drm_panel *panel)
{
	struct amb670yf01 *ctx = to_amb670yf01(panel);
	int ret;

	ret = amb670yf01_power_on(ctx);
	if (ret)
		return ret;

	ret = amb670yf01_bridge_reset(ctx);
	if (ret)
		goto err_power_off;

	/* qcom,mdss-dsi-reset-sequence = <1 10>, <0 10>, <1 10> */
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(10000, 11000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(10000, 11000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(10000, 11000);

	ret = amb670yf01_init_panel(ctx);
	if (ret)
		goto err_power_off;

	dev_info(&ctx->dsi->dev, "panel initialised, bypass=%d\n",
		 gpiod_get_value_cansleep(ctx->bridge_bypass_gpio));
	return 0;

err_power_off:
	amb670yf01_power_off(ctx);
	return ret;
}

static int amb670yf01_unprepare(struct drm_panel *panel)
{
	amb670yf01_power_off(to_amb670yf01(panel));
	return 0;
}

static int amb670yf01_enable(struct drm_panel *panel)
{
	struct amb670yf01 *ctx = to_amb670yf01(panel);
	struct drm_dsc_picture_parameter_set pps;
	int ret;

	/* The vendor kernel repeats the PPS as a standard packet here. */
	drm_dsc_pps_payload_pack(&pps, &ctx->dsc);
	ret = amb670yf01_send(ctx->dsi, MIPI_DSI_PICTURE_PARAMETER_SET,
			      &pps, sizeof(pps));
	if (ret)
		return ret;

	mutex_lock(&ctx->lock);
	ctx->ready = true;
	ctx->display_on = false;
	ctx->hbm = false;
	ctx->fod_hbm = false;
	ctx->in_aod = false;
	mutex_unlock(&ctx->lock);

	return 0;
}

static int amb670yf01_disable(struct drm_panel *panel)
{
	struct amb670yf01 *ctx = to_amb670yf01(panel);
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	mutex_lock(&ctx->lock);
	ctx->ready = false;
	martini_lcd_power_status(0);
	mutex_unlock(&ctx->lock);

	mipi_dsi_dcs_set_display_off_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 21);
	mipi_dsi_dcs_enter_sleep_mode_multi(&dsi_ctx);
	mipi_dsi_msleep(&dsi_ctx, 101);

	return dsi_ctx.accum_err;
}

/* The names are unique for the stock HAL, see the mode_properties blob. */
static const struct drm_display_mode amb670yf01_modes[] = {
	{
		.name = "1440x3216x120",
		.clock = (1440 + 88 + 8 + 57) * (3216 + 8 + 8 + 8) * 120 / 1000,
		.hdisplay = 1440,
		.hsync_start = 1440 + 88,
		.hsync_end = 1440 + 88 + 8,
		.htotal = 1440 + 88 + 8 + 57,
		.vdisplay = 3216,
		.vsync_start = 3216 + 8,
		.vsync_end = 3216 + 8 + 8,
		.vtotal = 3216 + 8 + 8 + 8,
		.width_mm = 70,
		.height_mm = 156,
		.type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED,
	},
	{
		.name = "1440x3216x60",
		.clock = (1440 + 88 + 8 + 56) * (3216 + 8 + 8 + 8) * 60 / 1000,
		.hdisplay = 1440,
		.hsync_start = 1440 + 88,
		.hsync_end = 1440 + 88 + 8,
		.htotal = 1440 + 88 + 8 + 56,
		.vdisplay = 3216,
		.vsync_start = 3216 + 8,
		.vsync_end = 3216 + 8 + 8,
		.vtotal = 3216 + 8 + 8 + 8,
		.width_mm = 70,
		.height_mm = 156,
		.type = DRM_MODE_TYPE_DRIVER,
	},
	{
		.name = "1080x2412x120",
		.clock = (1080 + 64 + 8 + 50) * (2412 + 2 + 2 + 8) * 120 / 1000,
		.hdisplay = 1080,
		.hsync_start = 1080 + 64,
		.hsync_end = 1080 + 64 + 8,
		.htotal = 1080 + 64 + 8 + 50,
		.vdisplay = 2412,
		.vsync_start = 2412 + 2,
		.vsync_end = 2412 + 2 + 2,
		.vtotal = 2412 + 2 + 2 + 8,
		.width_mm = 70,
		.height_mm = 156,
		.type = DRM_MODE_TYPE_DRIVER,
	},
	{
		.name = "1080x2412x60",
		.clock = (1080 + 64 + 8 + 48) * (2412 + 2 + 2 + 8) * 60 / 1000,
		.hdisplay = 1080,
		.hsync_start = 1080 + 64,
		.hsync_end = 1080 + 64 + 8,
		.htotal = 1080 + 64 + 8 + 48,
		.vdisplay = 2412,
		.vsync_start = 2412 + 2,
		.vsync_end = 2412 + 2 + 2,
		.vtotal = 2412 + 2 + 2 + 8,
		.width_mm = 70,
		.height_mm = 156,
		.type = DRM_MODE_TYPE_DRIVER,
	},
};

static int amb670yf01_get_modes(struct drm_panel *panel,
				struct drm_connector *connector)
{
	int i, count = 0;

	for (i = 0; i < ARRAY_SIZE(amb670yf01_modes); i++)
		count += drm_connector_helper_get_modes_fixed(connector,
							      &amb670yf01_modes[i]);

	return count;
}

static const struct drm_panel_funcs amb670yf01_panel_funcs = {
	.prepare = amb670yf01_prepare,
	.enable = amb670yf01_enable,
	.disable = amb670yf01_disable,
	.unprepare = amb670yf01_unprepare,
	.get_modes = amb670yf01_get_modes,
};

static int amb670yf01_write_brightness(struct amb670yf01 *ctx, u16 level)
{
	bool hbm = level > AMB670YF01_NORMAL_MAX;
	int ret;

	if (hbm != ctx->hbm) {
		u8 ctrl = hbm ? AMB670YF01_CTRL_HBM : AMB670YF01_CTRL_NORMAL;

		ret = mipi_dsi_dcs_write(ctx->dsi, MIPI_DCS_WRITE_CONTROL_DISPLAY,
					 &ctrl, sizeof(ctrl));
		if (ret < 0)
			return ret;
		ctx->hbm = hbm;
	}

	ret = mipi_dsi_dcs_set_display_brightness_large(ctx->dsi, level);
	if (ret)
		return ret;
	martini_lcd_brightness_changed(level);
	return 0;
}

static int amb670yf01_bl_update_status(struct backlight_device *bl)
{
	struct mipi_dsi_device *dsi = bl_get_data(bl);
	struct amb670yf01 *ctx = mipi_dsi_get_drvdata(dsi);
	u16 level = backlight_get_brightness(bl);
	int ret = 0;

	mutex_lock(&ctx->lock);
	if (!ctx->ready || (!level && !ctx->display_on))
		goto out;

	/* Fingerprint light and always-on mode own the control register. */
	if (ctx->display_on && (ctx->fod_hbm || ctx->in_aod))
		goto out;

	ret = amb670yf01_write_brightness(ctx, level);
	if (ret)
		goto out;

	/* The vendor kernel turns the panel on after the first brightness. */
	if (!ctx->display_on) {
		ret = mipi_dsi_dcs_set_display_on(dsi);
		if (ret)
			goto out;
		ctx->display_on = true;
		martini_lcd_power_status(2);
		dev_info(&dsi->dev, "display on, brightness %u\n", level);
	}
out:
	mutex_unlock(&ctx->lock);
	return ret;
}

static const struct backlight_ops amb670yf01_bl_ops = {
	.update_status = amb670yf01_bl_update_status,
};

/* Returns the panel with a reference held on its device. */
static struct amb670yf01 *amb670yf01_get(void)
{
	struct mipi_dsi_device *dsi;
	struct device_node *np;
	struct amb670yf01 *ctx;

	np = of_find_compatible_node(NULL, NULL, "samsung,amb670yf01");
	if (!np)
		return NULL;
	dsi = of_find_mipi_dsi_device_by_node(np);
	of_node_put(np);
	if (!dsi)
		return NULL;
	ctx = mipi_dsi_get_drvdata(dsi);
	if (!ctx)
		put_device(&dsi->dev);
	return ctx;
}

static int amb670yf01_restore_brightness(struct amb670yf01 *ctx)
{
	/* The tables leave the control register at its normal value. */
	ctx->hbm = false;
	return amb670yf01_write_brightness(ctx,
			backlight_get_brightness(ctx->panel.backlight));
}

int amb670yf01_set_refresh_120(bool enabled)
{
	struct amb670yf01 *ctx = amb670yf01_get();
	int ret = 0;

	if (!ctx)
		return -ENODEV;

	mutex_lock(&ctx->lock);
	if (ctx->refresh_120hz != enabled) {
		ctx->refresh_120hz = enabled;
		if (ctx->ready && !ctx->in_aod)
			ret = amb670yf01_apply_refresh(ctx);
	}
	mutex_unlock(&ctx->lock);
	put_device(&ctx->dsi->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(amb670yf01_set_refresh_120);

/* Slices and lane rate, the resolution only changes while the panel is off. */
static void amb670yf01_set_resolution(struct amb670yf01 *ctx, bool wqhd)
{
	ctx->wqhd = wqhd;
	ctx->dsc.slice_width = wqhd ? 720 : 540;
	ctx->dsc.slice_height = wqhd ? 24 : 36;
	ctx->dsc.first_line_bpg_offset = wqhd ? 13 : 14;
	ctx->dsi->hs_rate = wqhd ? 1372000000 : 825600000;
}

/* Prepares the panel for a mode set, returns the lane rate or an error. */
long amb670yf01_set_mode(const struct drm_display_mode *mode)
{
	struct amb670yf01 *ctx = amb670yf01_get();
	long ret;

	if (!ctx)
		return -ENODEV;

	mutex_lock(&ctx->lock);
	if (ctx->ready) {
		ret = -EBUSY;
	} else {
		amb670yf01_set_resolution(ctx, mode->hdisplay == 1440);
		ctx->refresh_120hz = drm_mode_vrefresh(mode) > 60;
		ret = ctx->dsi->hs_rate;
	}
	mutex_unlock(&ctx->lock);
	put_device(&ctx->dsi->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(amb670yf01_set_mode);

int amb670yf01_set_hbm(bool on)
{
	struct amb670yf01 *ctx = amb670yf01_get();
	int ret = 0;

	if (!ctx)
		return -ENODEV;

	mutex_lock(&ctx->lock);
	if (!ctx->ready || !ctx->display_on || ctx->fod_hbm == on)
		goto out;

	if (on) {
		if (ctx->in_aod)
			ret = amb670yf01_send_table(ctx->dsi, amb670yf01_nolp_cmds,
						    ARRAY_SIZE(amb670yf01_nolp_cmds));
		if (!ret)
			ret = amb670yf01_send_table(ctx->dsi, amb670yf01_fod_on_cmds,
						    ARRAY_SIZE(amb670yf01_fod_on_cmds));
	} else {
		ret = amb670yf01_send_table(ctx->dsi, amb670yf01_fod_off_cmds,
					    ARRAY_SIZE(amb670yf01_fod_off_cmds));
		if (!ret)
			ret = amb670yf01_restore_brightness(ctx);
		if (!ret && ctx->in_aod)
			ret = amb670yf01_send_table(ctx->dsi, amb670yf01_lp1_cmds,
						    ARRAY_SIZE(amb670yf01_lp1_cmds));
	}
	if (!ret)
		ctx->fod_hbm = on;
out:
	mutex_unlock(&ctx->lock);
	put_device(&ctx->dsi->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(amb670yf01_set_hbm);

int amb670yf01_set_power_status(int status)
{
	struct amb670yf01 *ctx = amb670yf01_get();
	bool aod = status == 1 || status == 3;
	int ret = 0;

	if (!ctx)
		return -ENODEV;

	mutex_lock(&ctx->lock);
	if (ctx->ready && ctx->display_on && status && aod != ctx->in_aod) {
		if (ctx->fod_hbm) {
			/* Applied when the fingerprint light goes out. */
			ctx->in_aod = aod;
		} else if (aod) {
			ret = amb670yf01_send_table(ctx->dsi, amb670yf01_lp1_cmds,
						    ARRAY_SIZE(amb670yf01_lp1_cmds));
			if (!ret)
				ctx->in_aod = true;
		} else {
			ret = amb670yf01_send_table(ctx->dsi, amb670yf01_nolp_cmds,
						    ARRAY_SIZE(amb670yf01_nolp_cmds));
			if (!ret) {
				ctx->in_aod = false;
				ret = amb670yf01_apply_refresh(ctx);
			}
			if (!ret)
				ret = amb670yf01_restore_brightness(ctx);
		}
	}
	if (!ret)
		martini_lcd_power_status(status);
	mutex_unlock(&ctx->lock);
	put_device(&ctx->dsi->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(amb670yf01_set_power_status);

static int amb670yf01_get_resources(struct amb670yf01 *ctx, struct device *dev)
{
	const struct {
		struct gpio_desc **desc;
		const char *name;
		enum gpiod_flags flags;
	} gpios[] = {
		{ &ctx->reset_gpio, "reset", GPIOD_OUT_HIGH },
		{ &ctx->vout_gpio, "vout", GPIOD_OUT_LOW },
		{ &ctx->bridge_reset_gpio, "bridge-reset", GPIOD_OUT_HIGH },
		{ &ctx->bridge_wake_gpio, "bridge-wakeup", GPIOD_OUT_LOW },
		{ &ctx->bridge_bypass_gpio, "bridge-bypass", GPIOD_IN },
	};
	int i, ret;

	ret = devm_regulator_bulk_get_const(dev, ARRAY_SIZE(amb670yf01_supplies),
					    amb670yf01_supplies, &ctx->supplies);
	if (ret)
		return ret;

	ctx->bridge_clk = devm_clk_get(dev, "bridge");
	if (IS_ERR(ctx->bridge_clk))
		return dev_err_probe(dev, PTR_ERR(ctx->bridge_clk),
				     "failed to get the bridge clock\n");

	for (i = 0; i < ARRAY_SIZE(gpios); i++) {
		*gpios[i].desc = devm_gpiod_get(dev, gpios[i].name, gpios[i].flags);
		if (IS_ERR(*gpios[i].desc))
			return dev_err_probe(dev, PTR_ERR(*gpios[i].desc),
					     "failed to get %s-gpios\n",
					     gpios[i].name);
	}

	return 0;
}

static int amb670yf01_probe(struct mipi_dsi_device *dsi)
{
	const struct backlight_properties props = {
		.type = BACKLIGHT_RAW,
		.brightness = 400,
		.max_brightness = 4095,
	};
	struct device *dev = &dsi->dev;
	struct amb670yf01 *ctx;
	int ret;

	ctx = devm_drm_panel_alloc(dev, struct amb670yf01, panel,
				   &amb670yf01_panel_funcs,
				   DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	ret = amb670yf01_get_resources(ctx, dev);
	if (ret)
		return ret;

	ctx->dsi = dsi;
	ctx->refresh_120hz = true;
	spin_lock_init(&ctx->pulse_lock);
	mutex_init(&ctx->lock);
	mipi_dsi_set_drvdata(dsi, ctx);

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_NO_EOT_PACKET |
			  MIPI_DSI_CLOCK_NON_CONTINUOUS |
			  MIPI_DSI_MODE_DSC_ALL_SLICES_IN_PKT |
			  MIPI_DSI_MODE_DSC_SCR1;

	/* 10 bpc source at 8 bpp, two slices per line. */
	ctx->dsc.dsc_version_major = 1;
	ctx->dsc.dsc_version_minor = 1;
	amb670yf01_set_resolution(ctx, true);
	ctx->dsc.slice_count = 2;
	ctx->dsc.bits_per_component = 10;
	ctx->dsc.bits_per_pixel = 8 << 4;
	ctx->dsc.block_pred_enable = true;
	dsi->dsc = &ctx->dsc;

	ctx->panel.prepare_prev_first = true;
	ctx->panel.backlight = devm_backlight_device_register(dev, "panel0-backlight",
							      dev, dsi,
							      &amb670yf01_bl_ops,
							      &props);
	if (IS_ERR(ctx->panel.backlight))
		return dev_err_probe(dev, PTR_ERR(ctx->panel.backlight),
				     "failed to create the backlight\n");

	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		drm_panel_remove(&ctx->panel);
		return dev_err_probe(dev, ret, "failed to attach to the DSI host\n");
	}

	martini_lcd_register(dev);
	return 0;
}

static void amb670yf01_remove(struct mipi_dsi_device *dsi)
{
	struct amb670yf01 *ctx = mipi_dsi_get_drvdata(dsi);
	int ret;

	ret = mipi_dsi_detach(dsi);
	if (ret < 0)
		dev_err(&dsi->dev, "failed to detach from the DSI host: %d\n", ret);

	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id amb670yf01_of_match[] = {
	{ .compatible = "samsung,amb670yf01" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, amb670yf01_of_match);

static struct mipi_dsi_driver amb670yf01_driver = {
	.probe = amb670yf01_probe,
	.remove = amb670yf01_remove,
	.driver = {
		.name = "panel-samsung-amb670yf01",
		.of_match_table = amb670yf01_of_match,
	},
};
module_mipi_dsi_driver(amb670yf01_driver);

MODULE_DESCRIPTION("Samsung AMB670YF01 DSI panel behind a Pixelworks Iris 5 bridge");
MODULE_LICENSE("GPL");
