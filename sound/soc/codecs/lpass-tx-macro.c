// SPDX-License-Identifier: GPL-2.0-only
// Copyright (c) 2018-2020, The Linux Foundation. All rights reserved.

#include <linux/module.h>
#include <linux/init.h>
#include <linux/clk.h>
#include <linux/io.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/mutex.h>
#include <linux/kref.h>
#include <linux/list.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>
#include <sound/tlv.h>
#include <linux/of_clk.h>
#include <linux/clk-provider.h>

#include "lpass-macro-common.h"
#include "lpass-tx-macro.h"

#define CDC_TX_CLK_RST_CTRL_MCLK_CONTROL (0x0000)
#define CDC_TX_MCLK_EN_MASK		BIT(0)
#define CDC_TX_MCLK_ENABLE		BIT(0)
#define CDC_TX_CLK_RST_CTRL_FS_CNT_CONTROL (0x0004)
#define CDC_TX_FS_CNT_EN_MASK		BIT(0)
#define CDC_TX_FS_CNT_ENABLE		BIT(0)
#define CDC_TX_CLK_RST_CTRL_SWR_CONTROL	(0x0008)
#define CDC_TX_SWR_RESET_MASK		BIT(1)
#define CDC_TX_SWR_RESET_ENABLE		BIT(1)
#define CDC_TX_SWR_CLK_EN_MASK		BIT(0)
#define CDC_TX_SWR_CLK_ENABLE		BIT(0)
#define CDC_TX_TOP_CSR_TOP_CFG0		(0x0080)
#define CDC_TX_TOP_CSR_ANC_CFG		(0x0084)
#define CDC_TX_TOP_CSR_SWR_CTRL		(0x0088)
#define CDC_TX_TOP_CSR_FREQ_MCLK	(0x0090)
#define CDC_TX_TOP_CSR_DEBUG_BUS	(0x0094)
#define CDC_TX_TOP_CSR_DEBUG_EN		(0x0098)
#define CDC_TX_TOP_CSR_TX_I2S_CTL	(0x00A4)
#define CDC_TX_TOP_CSR_I2S_CLK		(0x00A8)
#define CDC_TX_TOP_CSR_I2S_RESET	(0x00AC)
#define CDC_TX_TOP_CSR_SWR_DMIC_CTL(n)	(0x00C0 + (n) * 0x4)
#define CDC_TX_TOP_CSR_SWR_DMIC0_CTL	(0x00C0)
/* Default divider for AMIC and DMIC clock: DIV2 */
#define CDC_TX_SWR_MIC_CLK_DEFAULT	0
#define CDC_TX_SWR_DMIC_CLK_SEL_MASK	GENMASK(3, 1)
#define CDC_TX_TOP_CSR_SWR_DMIC1_CTL	(0x00C4)
#define CDC_TX_TOP_CSR_SWR_DMIC2_CTL	(0x00C8)
#define CDC_TX_TOP_CSR_SWR_DMIC3_CTL	(0x00CC)
#define CDC_TX_TOP_CSR_SWR_AMIC0_CTL	(0x00D0)
#define CDC_TX_TOP_CSR_SWR_AMIC1_CTL	(0x00D4)
#define CDC_TX_INP_MUX_ADC_MUXn_CFG0(n)	(0x0100 + 0x8 * n)
#define CDC_TX_MACRO_SWR_MIC_MUX_SEL_MASK GENMASK(3, 0)
#define CDC_TX_MACRO_DMIC_MUX_SEL_MASK GENMASK(7, 4)
#define CDC_TX_INP_MUX_ADC_MUX0_CFG0	(0x0100)
#define CDC_TX_INP_MUX_ADC_MUXn_CFG1(n)	(0x0104 + 0x8 * n)
#define CDC_TX_INP_MUX_ADC_MUX0_CFG1	(0x0104)
#define CDC_TX_INP_MUX_ADC_MUX1_CFG0	(0x0108)
#define CDC_TX_INP_MUX_ADC_MUX1_CFG1	(0x010C)
#define CDC_TX_INP_MUX_ADC_MUX2_CFG0	(0x0110)
#define CDC_TX_INP_MUX_ADC_MUX2_CFG1	(0x0114)
#define CDC_TX_INP_MUX_ADC_MUX3_CFG0	(0x0118)
#define CDC_TX_INP_MUX_ADC_MUX3_CFG1	(0x011C)
#define CDC_TX_INP_MUX_ADC_MUX4_CFG0	(0x0120)
#define CDC_TX_INP_MUX_ADC_MUX4_CFG1	(0x0124)
#define CDC_TX_INP_MUX_ADC_MUX5_CFG0	(0x0128)
#define CDC_TX_INP_MUX_ADC_MUX5_CFG1	(0x012C)
#define CDC_TX_INP_MUX_ADC_MUX6_CFG0	(0x0130)
#define CDC_TX_INP_MUX_ADC_MUX6_CFG1	(0x0134)
#define CDC_TX_INP_MUX_ADC_MUX7_CFG0	(0x0138)
#define CDC_TX_INP_MUX_ADC_MUX7_CFG1	(0x013C)
#define CDC_TX_ANC0_CLK_RESET_CTL	(0x0200)
#define CDC_TX_ANC0_MODE_1_CTL		(0x0204)
#define CDC_TX_ANC0_MODE_2_CTL		(0x0208)
#define CDC_TX_ANC0_FF_SHIFT		(0x020C)
#define CDC_TX_ANC0_FB_SHIFT		(0x0210)
#define CDC_TX_ANC0_LPF_FF_A_CTL	(0x0214)
#define CDC_TX_ANC0_LPF_FF_B_CTL	(0x0218)
#define CDC_TX_ANC0_LPF_FB_CTL		(0x021C)
#define CDC_TX_ANC0_SMLPF_CTL		(0x0220)
#define CDC_TX_ANC0_DCFLT_SHIFT_CTL	(0x0224)
#define CDC_TX_ANC0_IIR_ADAPT_CTL	(0x0228)
#define CDC_TX_ANC0_IIR_COEFF_1_CTL	(0x022C)
#define CDC_TX_ANC0_IIR_COEFF_2_CTL	(0x0230)
#define CDC_TX_ANC0_FF_A_GAIN_CTL	(0x0234)
#define CDC_TX_ANC0_FF_B_GAIN_CTL	(0x0238)
#define CDC_TX_ANC0_FB_GAIN_CTL		(0x023C)
#define CDC_TXn_TX_PATH_CTL(n)		(0x0400 + 0x80 * n)
#define CDC_TXn_PCM_RATE_MASK		GENMASK(3, 0)
#define CDC_TXn_PGA_MUTE_MASK		BIT(4)
#define CDC_TXn_CLK_EN_MASK		BIT(5)
#define CDC_TX0_TX_PATH_CTL		(0x0400)
#define CDC_TXn_TX_PATH_CFG0(n)		(0x0404 + 0x80 * n)
#define CDC_TX0_TX_PATH_CFG0		(0x0404)
#define CDC_TXn_PH_EN_MASK		BIT(0)
#define CDC_TXn_ADC_MODE_MASK		GENMASK(2, 1)
#define CDC_TXn_HPF_CUT_FREQ_MASK	GENMASK(6, 5)
#define CDC_TXn_ADC_DMIC_SEL_MASK	BIT(7)
#define CDC_TX0_TX_PATH_CFG1		(0x0408)
#define CDC_TXn_TX_VOL_CTL(n)		(0x040C + 0x80 * n)
#define CDC_TX0_TX_VOL_CTL		(0x040C)
#define CDC_TX0_TX_PATH_SEC0		(0x0410)
#define CDC_TX0_TX_PATH_SEC1		(0x0414)
#define CDC_TXn_TX_PATH_SEC2(n)		(0x0418 + 0x80 * n)
#define CDC_TXn_HPF_F_CHANGE_MASK	 BIT(1)
#define CDC_TXn_HPF_ZERO_GATE_MASK	 BIT(0)
#define CDC_TX0_TX_PATH_SEC2		(0x0418)
#define CDC_TX0_TX_PATH_SEC3		(0x041C)
#define CDC_TX0_TX_PATH_SEC4		(0x0420)
#define CDC_TX0_TX_PATH_SEC5		(0x0424)
#define CDC_TX0_TX_PATH_SEC6		(0x0428)
#define CDC_TX0_TX_PATH_SEC7		(0x042C)
#define CDC_TX0_MBHC_CTL_EN_MASK	BIT(6)
#define CDC_TX1_TX_PATH_CTL		(0x0480)
#define CDC_TX1_TX_PATH_CFG0		(0x0484)
#define CDC_TX1_TX_PATH_CFG1		(0x0488)
#define CDC_TX1_TX_VOL_CTL		(0x048C)
#define CDC_TX1_TX_PATH_SEC0		(0x0490)
#define CDC_TX1_TX_PATH_SEC1		(0x0494)
#define CDC_TX1_TX_PATH_SEC2		(0x0498)
#define CDC_TX1_TX_PATH_SEC3		(0x049C)
#define CDC_TX1_TX_PATH_SEC4		(0x04A0)
#define CDC_TX1_TX_PATH_SEC5		(0x04A4)
#define CDC_TX1_TX_PATH_SEC6		(0x04A8)
#define CDC_TX2_TX_PATH_CTL		(0x0500)
#define CDC_TX2_TX_PATH_CFG0		(0x0504)
#define CDC_TX2_TX_PATH_CFG1		(0x0508)
#define CDC_TX2_TX_VOL_CTL		(0x050C)
#define CDC_TX2_TX_PATH_SEC0		(0x0510)
#define CDC_TX2_TX_PATH_SEC1		(0x0514)
#define CDC_TX2_TX_PATH_SEC2		(0x0518)
#define CDC_TX2_TX_PATH_SEC3		(0x051C)
#define CDC_TX2_TX_PATH_SEC4		(0x0520)
#define CDC_TX2_TX_PATH_SEC5		(0x0524)
#define CDC_TX2_TX_PATH_SEC6		(0x0528)
#define CDC_TX3_TX_PATH_CTL		(0x0580)
#define CDC_TX3_TX_PATH_CFG0		(0x0584)
#define CDC_TX3_TX_PATH_CFG1		(0x0588)
#define CDC_TX3_TX_VOL_CTL		(0x058C)
#define CDC_TX3_TX_PATH_SEC0		(0x0590)
#define CDC_TX3_TX_PATH_SEC1		(0x0594)
#define CDC_TX3_TX_PATH_SEC2		(0x0598)
#define CDC_TX3_TX_PATH_SEC3		(0x059C)
#define CDC_TX3_TX_PATH_SEC4		(0x05A0)
#define CDC_TX3_TX_PATH_SEC5		(0x05A4)
#define CDC_TX3_TX_PATH_SEC6		(0x05A8)
#define CDC_TX4_TX_PATH_CTL		(0x0600)
#define CDC_TX4_TX_PATH_CFG0		(0x0604)
#define CDC_TX4_TX_PATH_CFG1		(0x0608)
#define CDC_TX4_TX_VOL_CTL		(0x060C)
#define CDC_TX4_TX_PATH_SEC0		(0x0610)
#define CDC_TX4_TX_PATH_SEC1		(0x0614)
#define CDC_TX4_TX_PATH_SEC2		(0x0618)
#define CDC_TX4_TX_PATH_SEC3		(0x061C)
#define CDC_TX4_TX_PATH_SEC4		(0x0620)
#define CDC_TX4_TX_PATH_SEC5		(0x0624)
#define CDC_TX4_TX_PATH_SEC6		(0x0628)
#define CDC_TX5_TX_PATH_CTL		(0x0680)
#define CDC_TX5_TX_PATH_CFG0		(0x0684)
#define CDC_TX5_TX_PATH_CFG1		(0x0688)
#define CDC_TX5_TX_VOL_CTL		(0x068C)
#define CDC_TX5_TX_PATH_SEC0		(0x0690)
#define CDC_TX5_TX_PATH_SEC1		(0x0694)
#define CDC_TX5_TX_PATH_SEC2		(0x0698)
#define CDC_TX5_TX_PATH_SEC3		(0x069C)
#define CDC_TX5_TX_PATH_SEC4		(0x06A0)
#define CDC_TX5_TX_PATH_SEC5		(0x06A4)
#define CDC_TX5_TX_PATH_SEC6		(0x06A8)
#define CDC_TX6_TX_PATH_CTL		(0x0700)
#define CDC_TX6_TX_PATH_CFG0		(0x0704)
#define CDC_TX6_TX_PATH_CFG1		(0x0708)
#define CDC_TX6_TX_VOL_CTL		(0x070C)
#define CDC_TX6_TX_PATH_SEC0		(0x0710)
#define CDC_TX6_TX_PATH_SEC1		(0x0714)
#define CDC_TX6_TX_PATH_SEC2		(0x0718)
#define CDC_TX6_TX_PATH_SEC3		(0x071C)
#define CDC_TX6_TX_PATH_SEC4		(0x0720)
#define CDC_TX6_TX_PATH_SEC5		(0x0724)
#define CDC_TX6_TX_PATH_SEC6		(0x0728)
#define CDC_TX7_TX_PATH_CTL		(0x0780)
#define CDC_TX7_TX_PATH_CFG0		(0x0784)
#define CDC_TX7_TX_PATH_CFG1		(0x0788)
#define CDC_TX7_TX_VOL_CTL		(0x078C)
#define CDC_TX7_TX_PATH_SEC0		(0x0790)
#define CDC_TX7_TX_PATH_SEC1		(0x0794)
#define CDC_TX7_TX_PATH_SEC2		(0x0798)
#define CDC_TX7_TX_PATH_SEC3		(0x079C)
#define CDC_TX7_TX_PATH_SEC4		(0x07A0)
#define CDC_TX7_TX_PATH_SEC5		(0x07A4)
#define CDC_TX7_TX_PATH_SEC6		(0x07A8)
#define TX_MAX_OFFSET			(0x07A8)

#define TX_MACRO_RATES (SNDRV_PCM_RATE_8000 | SNDRV_PCM_RATE_16000 |\
			SNDRV_PCM_RATE_32000 | SNDRV_PCM_RATE_48000 |\
			SNDRV_PCM_RATE_96000 | SNDRV_PCM_RATE_192000)
#define TX_MACRO_FORMATS (SNDRV_PCM_FMTBIT_S16_LE |\
			SNDRV_PCM_FMTBIT_S24_LE |\
			SNDRV_PCM_FMTBIT_S24_3LE)

#define  CF_MIN_3DB_4HZ			0x0
#define  CF_MIN_3DB_75HZ		0x1
#define  CF_MIN_3DB_150HZ		0x2
#define	TX_ADC_MAX	5
#define TX_ADC_TO_DMIC(n) ((n - TX_ADC_MAX)/2)
#define NUM_DECIMATORS 8
#define TX_NUM_CLKS_MAX	5
#define TX_MACRO_DMIC_UNMUTE_DELAY_MS	40
#define TX_MACRO_AMIC_UNMUTE_DELAY_MS	100
#define TX_MACRO_DMIC_HPF_DELAY_MS	300
#define TX_MACRO_AMIC_HPF_DELAY_MS	300
#define MCLK_FREQ		19200000

enum {
	TX_MACRO_AIF1_CAP,
	TX_MACRO_AIF2_CAP,
	TX_MACRO_AIF3_CAP,
	TX_MACRO_MAX_DAIS
};

enum {
	TX_MACRO_DEC0,
	TX_MACRO_DEC1,
	TX_MACRO_DEC2,
	TX_MACRO_DEC3,
	TX_MACRO_DEC4,
	TX_MACRO_DEC5,
	TX_MACRO_DEC6,
	TX_MACRO_DEC7,
	TX_MACRO_DEC_MAX,
};

enum {
	TX_MACRO_CLK_DIV_2,
	TX_MACRO_CLK_DIV_3,
	TX_MACRO_CLK_DIV_4,
	TX_MACRO_CLK_DIV_6,
	TX_MACRO_CLK_DIV_8,
	TX_MACRO_CLK_DIV_16,
};

enum {
	MSM_DMIC,
	SWR_MIC,
	ANC_FB_TUNE1
};

struct tx_mute_work {
	struct tx_macro *tx;
	u8 decimator;
	struct delayed_work dwork;
	bool powered;
	bool settling;
};

struct hpf_work {
	struct tx_macro *tx;
	u8 decimator;
	u8 hpf_cut_off_freq;
	struct delayed_work dwork;
};

struct tx_macro_data {
	bool bolero2;
	unsigned int flags;
	unsigned int ver;
	const struct snd_soc_dapm_widget *extra_widgets;
	size_t extra_widgets_num;
	const struct snd_soc_dapm_route *extra_routes;
	size_t extra_routes_num;
};

struct tx_shared_mic {
	/* Serializes TX/VA mic owners and shared divider updates. */
	struct mutex lock;
	unsigned long active;
	unsigned int old[6];
	bool saved;
	bool failed;
	bool powered;
	bool mclk_held;
};

struct tx_va_supply {
	/* Serializes the same-card VA supply owner. */
	struct mutex lock;
	bool powered;
	bool held;
	bool failed;
};

struct tx_swr_clock {
	bool failed;
	bool mclk_held;
	bool core_held;
	bool reset_pending;
};

struct tx_native_dmic {
	/* Covers callbacks through return, including unregister's final drain.
	 * PM may run under this lock: neither macro's PM/CCF callbacks take it.
	 */
	struct mutex lock;
	const struct lpass_dmic_ops *ops;
	void *data;
	struct device *va_dev;
	bool powered;
	bool mclk_held;
};

struct tx_macro {
	struct device *dev;
	const struct tx_macro_data *data;
	struct snd_soc_component *component;
	struct hpf_work tx_hpf_work[NUM_DECIMATORS];
	struct tx_mute_work tx_mute_dwork[NUM_DECIMATORS];
	/* Serialize DAPM, DAI mute requests and the settling work. */
	struct mutex mute_lock;
	unsigned long muted_dais;
	unsigned long active_ch_mask[TX_MACRO_MAX_DAIS];
	unsigned long active_ch_cnt[TX_MACRO_MAX_DAIS];
	struct regmap *regmap;
	struct clk *mclk;
	struct clk *npl;
	struct clk *macro;
	struct clk *dcodec;
	bool runtime_votes;
	struct clk *fsgen;
	struct clk_hw hw;
	bool dec_active[NUM_DECIMATORS];
	/* An unconfirmed DEC transaction must not be hidden by runtime suspend. */
	unsigned long dec_failed;
	bool hpf_restore_pending[NUM_DECIMATORS];
	int tx_mclk_users;
	/* Serializes internal MCLK votes from CCF and DAPM. */
	struct mutex mclk_lock;
	bool mclk_failed;
	bool dapm_mclk_held;
	/* A failed POST_PMD still owes the DAPM clock reference. */
	bool dapm_mclk_release_pending;
	bool bolero2;
	struct tx_shared_mic mic;
	struct tx_va_supply va_supply;
	struct tx_swr_clock swr;
	struct tx_native_dmic dmic;
	u8 dmic_clk_div;
	bool bcs_enable;
	int dec_mode[NUM_DECIMATORS];
	struct lpass_macro *pds;
	bool bcs_clk_en;
	unsigned long bcs_active;
	/* mute_lock protects independent demand and complete control admission. */
	unsigned int capture_refs[NUM_DECIMATORS];
	unsigned int capture_unmuted[NUM_DECIMATORS];
	unsigned int capture_users;
	unsigned int capture_mutators;
	bool capture_force[NUM_DECIMATORS];
	bool capture_connected[NUM_DECIMATORS];
	struct tx_capture_state *capture_state;
};
#define to_tx_macro(_hw) container_of(_hw, struct tx_macro, hw)

/* The anchor survives devres; late owners never retain a component/widget. */
struct tx_capture_state {
	struct kref ref;
	/* Serialize grants, incremental release and revocation before devres. */
	struct mutex lock;
	struct list_head owners;
	struct tx_macro *tx;
};

struct lpass_tx_capture_owner {
	struct list_head node;
	struct tx_capture_state *state;
	struct device *dev;
	struct clk *swr_clk;
	unsigned long dec;
	unsigned long unmuted;
	bool swr_prepared;
	bool pm_held;
	bool revoked;
};

static void tx_macro_capture_revoke(struct tx_macro *tx);

static void tx_macro_capture_admit(struct tx_macro *tx)
{
	guard(mutex)(&tx->capture_state->lock);
	tx->capture_state->tx = tx;
}

/* Keep admission across the full generic DAPM/DPCM update, without holding
 * mute_lock while widget callbacks may acquire it again.
 */
static int tx_macro_capture_control_begin(struct tx_macro *tx)
{
	guard(mutex)(&tx->mute_lock);
	if (tx->capture_users)
		return -EBUSY;
	if (tx->capture_mutators == UINT_MAX)
		return -EOVERFLOW;
	tx->capture_mutators++;
	return 0;
}

static void tx_macro_capture_control_end(struct tx_macro *tx)
{
	guard(mutex)(&tx->mute_lock);
	tx->capture_mutators--;
}

static int tx_macro_capture_put_enum(struct snd_kcontrol *control,
				     struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_soc_dapm_kcontrol_to_component(control);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	int ret;

	ret = tx_macro_capture_control_begin(tx);
	if (ret)
		return ret;
	ret = snd_soc_dapm_put_enum_double(control, value);
	tx_macro_capture_control_end(tx);
	return ret;
}

static const DECLARE_TLV_DB_SCALE(digital_gain, -8400, 100, -8400);

static struct reg_default tx_defaults[] = {
	/* TX Macro */
	{ CDC_TX_CLK_RST_CTRL_MCLK_CONTROL, 0x00 },
	{ CDC_TX_CLK_RST_CTRL_FS_CNT_CONTROL, 0x00 },
	{ CDC_TX_CLK_RST_CTRL_SWR_CONTROL, 0x00},
	{ CDC_TX_TOP_CSR_TOP_CFG0, 0x00},
	{ CDC_TX_TOP_CSR_ANC_CFG, 0x00},
	{ CDC_TX_TOP_CSR_SWR_CTRL, 0x00},
	{ CDC_TX_TOP_CSR_FREQ_MCLK, 0x00},
	{ CDC_TX_TOP_CSR_DEBUG_BUS, 0x00},
	{ CDC_TX_TOP_CSR_DEBUG_EN, 0x00},
	{ CDC_TX_TOP_CSR_TX_I2S_CTL, 0x0C},
	{ CDC_TX_TOP_CSR_I2S_CLK, 0x00},
	{ CDC_TX_TOP_CSR_I2S_RESET, 0x00},
	{ CDC_TX_TOP_CSR_SWR_DMIC0_CTL, 0x00},
	{ CDC_TX_TOP_CSR_SWR_DMIC1_CTL, 0x00},
	{ CDC_TX_TOP_CSR_SWR_DMIC2_CTL, 0x00},
	{ CDC_TX_TOP_CSR_SWR_DMIC3_CTL, 0x00},
	{ CDC_TX_TOP_CSR_SWR_AMIC0_CTL, 0x00},
	{ CDC_TX_TOP_CSR_SWR_AMIC1_CTL, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX0_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX0_CFG1, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX1_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX1_CFG1, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX2_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX2_CFG1, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX3_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX3_CFG1, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX4_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX4_CFG1, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX5_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX5_CFG1, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX6_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX6_CFG1, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX7_CFG0, 0x00},
	{ CDC_TX_INP_MUX_ADC_MUX7_CFG1, 0x00},
	{ CDC_TX_ANC0_CLK_RESET_CTL, 0x00},
	{ CDC_TX_ANC0_MODE_1_CTL, 0x00},
	{ CDC_TX_ANC0_MODE_2_CTL, 0x00},
	{ CDC_TX_ANC0_FF_SHIFT, 0x00},
	{ CDC_TX_ANC0_FB_SHIFT, 0x00},
	{ CDC_TX_ANC0_LPF_FF_A_CTL, 0x00},
	{ CDC_TX_ANC0_LPF_FF_B_CTL, 0x00},
	{ CDC_TX_ANC0_LPF_FB_CTL, 0x00},
	{ CDC_TX_ANC0_SMLPF_CTL, 0x00},
	{ CDC_TX_ANC0_DCFLT_SHIFT_CTL, 0x00},
	{ CDC_TX_ANC0_IIR_ADAPT_CTL, 0x00},
	{ CDC_TX_ANC0_IIR_COEFF_1_CTL, 0x00},
	{ CDC_TX_ANC0_IIR_COEFF_2_CTL, 0x00},
	{ CDC_TX_ANC0_FF_A_GAIN_CTL, 0x00},
	{ CDC_TX_ANC0_FF_B_GAIN_CTL, 0x00},
	{ CDC_TX_ANC0_FB_GAIN_CTL, 0x00},
	{ CDC_TX0_TX_PATH_CTL, 0x04},
	{ CDC_TX0_TX_PATH_CFG0, 0x10},
	{ CDC_TX0_TX_PATH_CFG1, 0x0B},
	{ CDC_TX0_TX_VOL_CTL, 0x00},
	{ CDC_TX0_TX_PATH_SEC0, 0x00},
	{ CDC_TX0_TX_PATH_SEC1, 0x00},
	{ CDC_TX0_TX_PATH_SEC2, 0x01},
	{ CDC_TX0_TX_PATH_SEC3, 0x3C},
	{ CDC_TX0_TX_PATH_SEC4, 0x20},
	{ CDC_TX0_TX_PATH_SEC5, 0x00},
	{ CDC_TX0_TX_PATH_SEC6, 0x00},
	{ CDC_TX0_TX_PATH_SEC7, 0x25},
	{ CDC_TX1_TX_PATH_CTL, 0x04},
	{ CDC_TX1_TX_PATH_CFG0, 0x10},
	{ CDC_TX1_TX_PATH_CFG1, 0x0B},
	{ CDC_TX1_TX_VOL_CTL, 0x00},
	{ CDC_TX1_TX_PATH_SEC0, 0x00},
	{ CDC_TX1_TX_PATH_SEC1, 0x00},
	{ CDC_TX1_TX_PATH_SEC2, 0x01},
	{ CDC_TX1_TX_PATH_SEC3, 0x3C},
	{ CDC_TX1_TX_PATH_SEC4, 0x20},
	{ CDC_TX1_TX_PATH_SEC5, 0x00},
	{ CDC_TX1_TX_PATH_SEC6, 0x00},
	{ CDC_TX2_TX_PATH_CTL, 0x04},
	{ CDC_TX2_TX_PATH_CFG0, 0x10},
	{ CDC_TX2_TX_PATH_CFG1, 0x0B},
	{ CDC_TX2_TX_VOL_CTL, 0x00},
	{ CDC_TX2_TX_PATH_SEC0, 0x00},
	{ CDC_TX2_TX_PATH_SEC1, 0x00},
	{ CDC_TX2_TX_PATH_SEC2, 0x01},
	{ CDC_TX2_TX_PATH_SEC3, 0x3C},
	{ CDC_TX2_TX_PATH_SEC4, 0x20},
	{ CDC_TX2_TX_PATH_SEC5, 0x00},
	{ CDC_TX2_TX_PATH_SEC6, 0x00},
	{ CDC_TX3_TX_PATH_CTL, 0x04},
	{ CDC_TX3_TX_PATH_CFG0, 0x10},
	{ CDC_TX3_TX_PATH_CFG1, 0x0B},
	{ CDC_TX3_TX_VOL_CTL, 0x00},
	{ CDC_TX3_TX_PATH_SEC0, 0x00},
	{ CDC_TX3_TX_PATH_SEC1, 0x00},
	{ CDC_TX3_TX_PATH_SEC2, 0x01},
	{ CDC_TX3_TX_PATH_SEC3, 0x3C},
	{ CDC_TX3_TX_PATH_SEC4, 0x20},
	{ CDC_TX3_TX_PATH_SEC5, 0x00},
	{ CDC_TX3_TX_PATH_SEC6, 0x00},
	{ CDC_TX4_TX_PATH_CTL, 0x04},
	{ CDC_TX4_TX_PATH_CFG0, 0x10},
	{ CDC_TX4_TX_PATH_CFG1, 0x0B},
	{ CDC_TX4_TX_VOL_CTL, 0x00},
	{ CDC_TX4_TX_PATH_SEC0, 0x00},
	{ CDC_TX4_TX_PATH_SEC1, 0x00},
	{ CDC_TX4_TX_PATH_SEC2, 0x01},
	{ CDC_TX4_TX_PATH_SEC3, 0x3C},
	{ CDC_TX4_TX_PATH_SEC4, 0x20},
	{ CDC_TX4_TX_PATH_SEC5, 0x00},
	{ CDC_TX4_TX_PATH_SEC6, 0x00},
	{ CDC_TX5_TX_PATH_CTL, 0x04},
	{ CDC_TX5_TX_PATH_CFG0, 0x10},
	{ CDC_TX5_TX_PATH_CFG1, 0x0B},
	{ CDC_TX5_TX_VOL_CTL, 0x00},
	{ CDC_TX5_TX_PATH_SEC0, 0x00},
	{ CDC_TX5_TX_PATH_SEC1, 0x00},
	{ CDC_TX5_TX_PATH_SEC2, 0x01},
	{ CDC_TX5_TX_PATH_SEC3, 0x3C},
	{ CDC_TX5_TX_PATH_SEC4, 0x20},
	{ CDC_TX5_TX_PATH_SEC5, 0x00},
	{ CDC_TX5_TX_PATH_SEC6, 0x00},
	{ CDC_TX6_TX_PATH_CTL, 0x04},
	{ CDC_TX6_TX_PATH_CFG0, 0x10},
	{ CDC_TX6_TX_PATH_CFG1, 0x0B},
	{ CDC_TX6_TX_VOL_CTL, 0x00},
	{ CDC_TX6_TX_PATH_SEC0, 0x00},
	{ CDC_TX6_TX_PATH_SEC1, 0x00},
	{ CDC_TX6_TX_PATH_SEC2, 0x01},
	{ CDC_TX6_TX_PATH_SEC3, 0x3C},
	{ CDC_TX6_TX_PATH_SEC4, 0x20},
	{ CDC_TX6_TX_PATH_SEC5, 0x00},
	{ CDC_TX6_TX_PATH_SEC6, 0x00},
	{ CDC_TX7_TX_PATH_CTL, 0x04},
	{ CDC_TX7_TX_PATH_CFG0, 0x10},
	{ CDC_TX7_TX_PATH_CFG1, 0x0B},
	{ CDC_TX7_TX_VOL_CTL, 0x00},
	{ CDC_TX7_TX_PATH_SEC0, 0x00},
	{ CDC_TX7_TX_PATH_SEC1, 0x00},
	{ CDC_TX7_TX_PATH_SEC2, 0x01},
	{ CDC_TX7_TX_PATH_SEC3, 0x3C},
	{ CDC_TX7_TX_PATH_SEC4, 0x20},
	{ CDC_TX7_TX_PATH_SEC5, 0x00},
	{ CDC_TX7_TX_PATH_SEC6, 0x00},
};

static bool tx_is_volatile_register(struct device *dev, unsigned int reg)
{
	/* Update volatile list for tx/tx macros */
	switch (reg) {
	case CDC_TX_TOP_CSR_SWR_DMIC0_CTL:
	case CDC_TX_TOP_CSR_SWR_DMIC1_CTL:
	case CDC_TX_TOP_CSR_SWR_DMIC2_CTL:
	case CDC_TX_TOP_CSR_SWR_DMIC3_CTL:
	case CDC_TX_TOP_CSR_SWR_AMIC0_CTL:
	case CDC_TX_TOP_CSR_SWR_AMIC1_CTL:
		return true;
	}
	return false;
}

static bool tx_is_rw_register(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case CDC_TX_CLK_RST_CTRL_MCLK_CONTROL:
	case CDC_TX_CLK_RST_CTRL_FS_CNT_CONTROL:
	case CDC_TX_CLK_RST_CTRL_SWR_CONTROL:
	case CDC_TX_TOP_CSR_TOP_CFG0:
	case CDC_TX_TOP_CSR_ANC_CFG:
	case CDC_TX_TOP_CSR_SWR_CTRL:
	case CDC_TX_TOP_CSR_FREQ_MCLK:
	case CDC_TX_TOP_CSR_DEBUG_BUS:
	case CDC_TX_TOP_CSR_DEBUG_EN:
	case CDC_TX_TOP_CSR_TX_I2S_CTL:
	case CDC_TX_TOP_CSR_I2S_CLK:
	case CDC_TX_TOP_CSR_I2S_RESET:
	case CDC_TX_TOP_CSR_SWR_DMIC0_CTL:
	case CDC_TX_TOP_CSR_SWR_DMIC1_CTL:
	case CDC_TX_TOP_CSR_SWR_DMIC2_CTL:
	case CDC_TX_TOP_CSR_SWR_DMIC3_CTL:
	case CDC_TX_TOP_CSR_SWR_AMIC0_CTL:
	case CDC_TX_TOP_CSR_SWR_AMIC1_CTL:
	case CDC_TX_ANC0_CLK_RESET_CTL:
	case CDC_TX_ANC0_MODE_1_CTL:
	case CDC_TX_ANC0_MODE_2_CTL:
	case CDC_TX_ANC0_FF_SHIFT:
	case CDC_TX_ANC0_FB_SHIFT:
	case CDC_TX_ANC0_LPF_FF_A_CTL:
	case CDC_TX_ANC0_LPF_FF_B_CTL:
	case CDC_TX_ANC0_LPF_FB_CTL:
	case CDC_TX_ANC0_SMLPF_CTL:
	case CDC_TX_ANC0_DCFLT_SHIFT_CTL:
	case CDC_TX_ANC0_IIR_ADAPT_CTL:
	case CDC_TX_ANC0_IIR_COEFF_1_CTL:
	case CDC_TX_ANC0_IIR_COEFF_2_CTL:
	case CDC_TX_ANC0_FF_A_GAIN_CTL:
	case CDC_TX_ANC0_FF_B_GAIN_CTL:
	case CDC_TX_ANC0_FB_GAIN_CTL:
	case CDC_TX_INP_MUX_ADC_MUX0_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX0_CFG1:
	case CDC_TX_INP_MUX_ADC_MUX1_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX1_CFG1:
	case CDC_TX_INP_MUX_ADC_MUX2_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX2_CFG1:
	case CDC_TX_INP_MUX_ADC_MUX3_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX3_CFG1:
	case CDC_TX_INP_MUX_ADC_MUX4_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX4_CFG1:
	case CDC_TX_INP_MUX_ADC_MUX5_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX5_CFG1:
	case CDC_TX_INP_MUX_ADC_MUX6_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX6_CFG1:
	case CDC_TX_INP_MUX_ADC_MUX7_CFG0:
	case CDC_TX_INP_MUX_ADC_MUX7_CFG1:
	case CDC_TX0_TX_PATH_CTL:
	case CDC_TX0_TX_PATH_CFG0:
	case CDC_TX0_TX_PATH_CFG1:
	case CDC_TX0_TX_VOL_CTL:
	case CDC_TX0_TX_PATH_SEC0:
	case CDC_TX0_TX_PATH_SEC1:
	case CDC_TX0_TX_PATH_SEC2:
	case CDC_TX0_TX_PATH_SEC3:
	case CDC_TX0_TX_PATH_SEC4:
	case CDC_TX0_TX_PATH_SEC5:
	case CDC_TX0_TX_PATH_SEC6:
	case CDC_TX0_TX_PATH_SEC7:
	case CDC_TX1_TX_PATH_CTL:
	case CDC_TX1_TX_PATH_CFG0:
	case CDC_TX1_TX_PATH_CFG1:
	case CDC_TX1_TX_VOL_CTL:
	case CDC_TX1_TX_PATH_SEC0:
	case CDC_TX1_TX_PATH_SEC1:
	case CDC_TX1_TX_PATH_SEC2:
	case CDC_TX1_TX_PATH_SEC3:
	case CDC_TX1_TX_PATH_SEC4:
	case CDC_TX1_TX_PATH_SEC5:
	case CDC_TX1_TX_PATH_SEC6:
	case CDC_TX2_TX_PATH_CTL:
	case CDC_TX2_TX_PATH_CFG0:
	case CDC_TX2_TX_PATH_CFG1:
	case CDC_TX2_TX_VOL_CTL:
	case CDC_TX2_TX_PATH_SEC0:
	case CDC_TX2_TX_PATH_SEC1:
	case CDC_TX2_TX_PATH_SEC2:
	case CDC_TX2_TX_PATH_SEC3:
	case CDC_TX2_TX_PATH_SEC4:
	case CDC_TX2_TX_PATH_SEC5:
	case CDC_TX2_TX_PATH_SEC6:
	case CDC_TX3_TX_PATH_CTL:
	case CDC_TX3_TX_PATH_CFG0:
	case CDC_TX3_TX_PATH_CFG1:
	case CDC_TX3_TX_VOL_CTL:
	case CDC_TX3_TX_PATH_SEC0:
	case CDC_TX3_TX_PATH_SEC1:
	case CDC_TX3_TX_PATH_SEC2:
	case CDC_TX3_TX_PATH_SEC3:
	case CDC_TX3_TX_PATH_SEC4:
	case CDC_TX3_TX_PATH_SEC5:
	case CDC_TX3_TX_PATH_SEC6:
	case CDC_TX4_TX_PATH_CTL:
	case CDC_TX4_TX_PATH_CFG0:
	case CDC_TX4_TX_PATH_CFG1:
	case CDC_TX4_TX_VOL_CTL:
	case CDC_TX4_TX_PATH_SEC0:
	case CDC_TX4_TX_PATH_SEC1:
	case CDC_TX4_TX_PATH_SEC2:
	case CDC_TX4_TX_PATH_SEC3:
	case CDC_TX4_TX_PATH_SEC4:
	case CDC_TX4_TX_PATH_SEC5:
	case CDC_TX4_TX_PATH_SEC6:
	case CDC_TX5_TX_PATH_CTL:
	case CDC_TX5_TX_PATH_CFG0:
	case CDC_TX5_TX_PATH_CFG1:
	case CDC_TX5_TX_VOL_CTL:
	case CDC_TX5_TX_PATH_SEC0:
	case CDC_TX5_TX_PATH_SEC1:
	case CDC_TX5_TX_PATH_SEC2:
	case CDC_TX5_TX_PATH_SEC3:
	case CDC_TX5_TX_PATH_SEC4:
	case CDC_TX5_TX_PATH_SEC5:
	case CDC_TX5_TX_PATH_SEC6:
	case CDC_TX6_TX_PATH_CTL:
	case CDC_TX6_TX_PATH_CFG0:
	case CDC_TX6_TX_PATH_CFG1:
	case CDC_TX6_TX_VOL_CTL:
	case CDC_TX6_TX_PATH_SEC0:
	case CDC_TX6_TX_PATH_SEC1:
	case CDC_TX6_TX_PATH_SEC2:
	case CDC_TX6_TX_PATH_SEC3:
	case CDC_TX6_TX_PATH_SEC4:
	case CDC_TX6_TX_PATH_SEC5:
	case CDC_TX6_TX_PATH_SEC6:
	case CDC_TX7_TX_PATH_CTL:
	case CDC_TX7_TX_PATH_CFG0:
	case CDC_TX7_TX_PATH_CFG1:
	case CDC_TX7_TX_VOL_CTL:
	case CDC_TX7_TX_PATH_SEC0:
	case CDC_TX7_TX_PATH_SEC1:
	case CDC_TX7_TX_PATH_SEC2:
	case CDC_TX7_TX_PATH_SEC3:
	case CDC_TX7_TX_PATH_SEC4:
	case CDC_TX7_TX_PATH_SEC5:
	case CDC_TX7_TX_PATH_SEC6:
		return true;
	}

	return false;
}

static const struct regmap_config tx_regmap_config = {
	.name = "tx_macro",
	.reg_bits = 16,
	.val_bits = 32,
	.reg_stride = 4,
	.cache_type = REGCACHE_FLAT,
	.max_register = TX_MAX_OFFSET,
	.reg_defaults = tx_defaults,
	.num_reg_defaults = ARRAY_SIZE(tx_defaults),
	.writeable_reg = tx_is_rw_register,
	.volatile_reg = tx_is_volatile_register,
	.readable_reg = tx_is_rw_register,
};

static int tx_macro_mclk_off_locked(struct tx_macro *tx)
{
	int fs_ret, clk_ret, ret;

	lockdep_assert_held(&tx->mclk_lock);
	/* A failed write may have reached hardware. Force both off writes. */
	fs_ret = regmap_write_bits_readback(tx->regmap, CDC_TX_CLK_RST_CTRL_FS_CNT_CONTROL,
					    CDC_TX_FS_CNT_EN_MASK, 0);
	clk_ret = regmap_write_bits_readback(tx->regmap, CDC_TX_CLK_RST_CTRL_MCLK_CONTROL,
					     CDC_TX_MCLK_EN_MASK, 0);
	ret = fs_ret ? fs_ret : clk_ret;
	tx->mclk_failed = ret != 0;
	if (!ret)
		tx->tx_mclk_users = 0;
	return ret;
}

/* Retry a failed first-acquire rollback, never another owner's live clock. */
static int tx_macro_mclk_recover(struct tx_macro *tx)
{
	int ret = 0;

	mutex_lock(&tx->mclk_lock);
	if (tx->mclk_failed)
		ret = tx->tx_mclk_users ? -EIO : tx_macro_mclk_off_locked(tx);
	mutex_unlock(&tx->mclk_lock);
	return ret;
}

/* CCF prepare and DAPM events may enter concurrently. No CCF or runtime-PM
 * operation is allowed with mclk_lock held.
 */
static int tx_macro_mclk_enable(struct tx_macro *tx, bool enable)
{
	struct regmap *map = tx->regmap;
	int ret = 0;

	mutex_lock(&tx->mclk_lock);
	if (enable) {
		if (tx->mclk_failed) {
			/* Only zero-user failed acquisition may be reset here. */
			ret = tx->tx_mclk_users ? -EIO : tx_macro_mclk_off_locked(tx);
			if (ret)
				goto out;
		}
		if (tx->tx_mclk_users)
			goto acquired;

		/* 9.6 MHz internal MCLK, as in the existing TX sequence. */
		ret = regmap_write_bits(map, CDC_TX_TOP_CSR_FREQ_MCLK, 1, 1);
		if (ret)
			goto rollback;
		ret = regmap_write_bits(map, CDC_TX_CLK_RST_CTRL_MCLK_CONTROL,
					CDC_TX_MCLK_EN_MASK, CDC_TX_MCLK_ENABLE);
		if (ret)
			goto rollback;
		ret = regmap_write_bits(map, CDC_TX_CLK_RST_CTRL_FS_CNT_CONTROL,
					CDC_TX_FS_CNT_EN_MASK, CDC_TX_FS_CNT_ENABLE);
		if (ret)
			goto rollback;
		regcache_mark_dirty(map);
		ret = regcache_sync(map);
		if (ret)
			goto rollback;
acquired:
		tx->tx_mclk_users++;
		goto out;
	}

	if (!tx->tx_mclk_users) {
		ret = -EINVAL;
		goto out;
	}
	if (tx->tx_mclk_users > 1) {
		tx->tx_mclk_users--;
		goto out;
	}
	ret = tx_macro_mclk_off_locked(tx);
	goto out;

rollback:
	tx_macro_mclk_off_locked(tx);
out:
	mutex_unlock(&tx->mclk_lock);
	return ret;
}

static bool tx_macro_mclk_faulted(struct tx_macro *tx)
{
	bool failed;

	mutex_lock(&tx->mclk_lock);
	failed = tx->mclk_failed;
	mutex_unlock(&tx->mclk_lock);
	return failed;
}

/* Bolero 2.0 routes both TX and VA SoundWire microphones through TX. */
static const unsigned int tx_mic_div_regs[] = {
	CDC_TX_TOP_CSR_SWR_AMIC0_CTL, CDC_TX_TOP_CSR_SWR_AMIC1_CTL,
	CDC_TX_TOP_CSR_SWR_DMIC0_CTL, CDC_TX_TOP_CSR_SWR_DMIC1_CTL,
	CDC_TX_TOP_CSR_SWR_DMIC2_CTL, CDC_TX_TOP_CSR_SWR_DMIC3_CTL,
};

static const unsigned int tx_mic_div_values[] = { 0x0c, 0x0c, 0, 0, 0, 0 };

static int tx_macro_mic_restore(struct tx_macro *tx)
{
	struct tx_shared_mic *mic = &tx->mic;
	int ret = 0, err;
	unsigned int i;

	if (mic->saved) {
		for (i = 0; i < ARRAY_SIZE(tx_mic_div_regs); i++) {
			err = regmap_write_bits(tx->regmap, tx_mic_div_regs[i],
						CDC_TX_SWR_DMIC_CLK_SEL_MASK, mic->old[i]);
			if (err && !ret)
				ret = err;
		}
	}
	err = regmap_write_bits(tx->regmap, CDC_TX_TOP_CSR_SWR_CTRL, BIT(0), 0);
	if (err && !ret)
		ret = err;
	if (!ret)
		mic->saved = false;
	return ret;
}

static int tx_macro_mic_start(struct tx_macro *tx)
{
	struct tx_shared_mic *mic = &tx->mic;
	unsigned int ctrl, i;
	int ret;

	ret = regmap_read_bypassed(tx->regmap, CDC_TX_TOP_CSR_SWR_CTRL, &ctrl);
	if (ret)
		return ret;
	if (ctrl & BIT(0))
		return -EBUSY;
	for (i = 0; i < ARRAY_SIZE(tx_mic_div_regs); i++) {
		ret = regmap_read_bypassed(tx->regmap, tx_mic_div_regs[i], &mic->old[i]);
		if (ret)
			return ret;
	}
	mic->saved = true;
	ret = regmap_write_bits(tx->regmap, CDC_TX_TOP_CSR_SWR_CTRL, BIT(0), BIT(0));
	if (ret)
		goto rollback;
	for (i = 0; i < ARRAY_SIZE(tx_mic_div_regs); i++) {
		ret = regmap_write_bits(tx->regmap, tx_mic_div_regs[i],
					CDC_TX_SWR_DMIC_CLK_SEL_MASK, tx_mic_div_values[i]);
		if (ret)
			goto rollback;
	}
	mic->saved = false;
	return 0;
rollback:
	mic->failed = tx_macro_mic_restore(tx) != 0;
	return ret;
}

static int tx_macro_mic_set(struct tx_macro *tx, unsigned int owner, bool enable)
{
	struct tx_shared_mic *mic = &tx->mic;
	bool put = false;
	int ret = 0, err;

	if (owner >= 16 || !tx->bolero2)
		return -EINVAL;
	/* resume may take the CCF prepare lock; acquire it before mic->lock. */
	if (enable) {
		ret = pm_runtime_resume_and_get(tx->dev);
		if (ret < 0)
			return ret;
		put = true;
		ret = 0;
	}
	mutex_lock(&mic->lock);
	if (enable) {
		if (mic->failed || tx_macro_mclk_faulted(tx)) {
			ret = -EIO;
			goto out;
		}
		if (mic->active & BIT(owner))
			goto out;
		if (!mic->active) {
			/* Keep this PM reference until gate and MCLK are both off. */
			mic->powered = true;
			put = false;
			ret = tx_macro_mclk_enable(tx, true);
			if (ret) {
				mic->failed = tx_macro_mclk_faulted(tx);
				goto failed_start;
			}
			mic->mclk_held = true;
			ret = tx_macro_mic_start(tx);
			if (ret)
				goto failed_start;
		}
		mic->active |= BIT(owner);
		goto out;
	}

	if (!(mic->active & BIT(owner)))
		goto out;
	if (mic->active & ~BIT(owner)) {
		mic->active &= ~BIT(owner);
		goto out;
	}
	ret = regmap_write_bits(tx->regmap, CDC_TX_TOP_CSR_SWR_CTRL, BIT(0), 0);
	if (ret) {
		mic->failed = true;
		goto out;
	}
	ret = tx_macro_mclk_enable(tx, false);
	if (ret) {
		mic->failed = true;
		goto out;
	}
	mic->mclk_held = false;
	mic->active = 0;
	/* A previous fault is not forgotten by a new capture request. */
	mic->powered = false;
	put = true;
	goto out;

failed_start:
	if (!mic->failed && mic->mclk_held) {
		err = tx_macro_mclk_enable(tx, false);
		if (err)
			mic->failed = true;
		else
			mic->mclk_held = false;
	}
	if (!mic->failed) {
		mic->powered = false;
		put = true;
	}
out:
	mutex_unlock(&mic->lock);
	if (put) {
		pm_runtime_mark_last_busy(tx->dev);
		pm_runtime_put_autosuspend(tx->dev);
	}
	return ret;
}

static const struct snd_soc_component_driver tx_macro_component_drv;

struct snd_soc_component *lpass_tx_macro_bolero2_get(struct snd_soc_component *client)
{
	struct snd_soc_component *component, *found = NULL;
	struct tx_macro *tx;

	/* Only already-probed components of the same card are visible here.
	 * TX and VA must both be link components, not TX aux + VA link.
	 */
	for_each_card_components(client->card, component) {
		if (component->driver != &tx_macro_component_drv)
			continue;
		tx = snd_soc_component_get_drvdata(component);
		if (!tx->bolero2)
			continue;
		if (found)
			return ERR_PTR(-EINVAL);
		found = component;
	}
	return found ? found : ERR_PTR(-ENODEV);
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_bolero2_get);

int lpass_tx_macro_bolero2_mic_set(struct snd_soc_component *provider,
				   unsigned int owner, bool enable)
{
	if (!provider || provider->driver != &tx_macro_component_drv)
		return -EINVAL;
	return tx_macro_mic_set(snd_soc_component_get_drvdata(provider), owner, enable);
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_bolero2_mic_set);

/* One same-card VA DAPM supply, independent of the per-decimator mic gate.
 * Take runtime PM before this lock: TX resume prepares the VA fsgen clock.
 * Never call this from a VA CCF or runtime-PM callback.
 */
static int tx_macro_va_supply_set(struct tx_macro *tx, bool enable)
{
	struct tx_va_supply *supply = &tx->va_supply;
	bool put = false;
	int ret = 0;

	if (!tx->bolero2)
		return -EINVAL;
	if (enable) {
		ret = pm_runtime_resume_and_get(tx->dev);
		if (ret < 0)
			return ret;
		ret = 0;
		put = true;
	}
	mutex_lock(&supply->lock);
	if (enable) {
		if (supply->held) {
			if (supply->failed || tx_macro_mclk_faulted(tx))
				ret = -EIO;
			goto out;
		}
		ret = tx_macro_mclk_enable(tx, true);
		if (ret) {
			supply->failed = tx_macro_mclk_faulted(tx);
			if (supply->failed && !supply->powered) {
				supply->powered = true;
				put = false;
			}
			goto out;
		}
		supply->held = true;
		supply->failed = false;
		if (!supply->powered)
			put = false;
		supply->powered = true;
	} else if (supply->powered) {
		ret = supply->held ? tx_macro_mclk_enable(tx, false) :
			tx_macro_mclk_recover(tx);
		if (ret) {
			supply->failed = true;
			goto out;
		}
		supply->held = false;
		supply->failed = false;
		supply->powered = false;
		put = true;
	}
out:
	mutex_unlock(&supply->lock);
	if (put) {
		pm_runtime_mark_last_busy(tx->dev);
		pm_runtime_put_autosuspend(tx->dev);
	}
	return ret;
}

int lpass_tx_macro_bolero2_supply_set(struct snd_soc_component *provider, bool enable)
{
	if (!provider || provider->driver != &tx_macro_component_drv)
		return -EINVAL;
	return tx_macro_va_supply_set(snd_soc_component_get_drvdata(provider), enable);
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_bolero2_supply_set);

/* All native VA/TX owners use this path. VA must be active before TX resume
 * prepares VA's fsgen; a cached fsgen write alone cannot clock a microphone.
 */
static int tx_native_dmic_power(struct tx_macro *tx)
{
	struct tx_native_dmic *dmic = &tx->dmic;
	int ret;

	if (dmic->mclk_held)
		return tx_macro_mclk_faulted(tx) ? -EIO : 0;
	if (!dmic->powered) {
		ret = pm_runtime_resume_and_get(dmic->va_dev);
		if (ret < 0)
			return ret;
		ret = pm_runtime_resume_and_get(tx->dev);
		if (ret < 0)
			goto put_va;
		dmic->powered = true;
	}
	ret = tx_macro_mclk_enable(tx, true);
	if (!ret) {
		dmic->mclk_held = true;
		return 0;
	}
	/* Retain both PM references until a later stop or acquire confirms off. */
	if (tx_macro_mclk_faulted(tx))
		return ret;
	dmic->powered = false;
	pm_runtime_mark_last_busy(tx->dev);
	pm_runtime_put_autosuspend(tx->dev);
put_va:
	pm_runtime_mark_last_busy(dmic->va_dev);
	pm_runtime_put_autosuspend(dmic->va_dev);
	return ret;
}

static int tx_native_dmic_power_down(struct tx_macro *tx)
{
	struct tx_native_dmic *dmic = &tx->dmic;
	int ret;

	if (!dmic->powered)
		return 0;
	if (dmic->mclk_held) {
		ret = tx_macro_mclk_enable(tx, false);
		if (ret)
			return ret;
		dmic->mclk_held = false;
	} else {
		ret = tx_macro_mclk_recover(tx);
		if (ret)
			return ret;
	}
	dmic->powered = false;
	pm_runtime_mark_last_busy(tx->dev);
	pm_runtime_put_autosuspend(tx->dev);
	pm_runtime_mark_last_busy(dmic->va_dev);
	pm_runtime_put_autosuspend(dmic->va_dev);
	return 0;
}

int lpass_tx_macro_bolero2_dmic_register(struct snd_soc_component *provider,
					 struct snd_soc_component *va,
					 const struct lpass_dmic_ops *ops, void *data)
{
	struct tx_macro *tx;
	int ret = 0;

	if (!provider || provider->driver != &tx_macro_component_drv || !va ||
	    va->card != provider->card || !va->regmap || !ops ||
	    !ops->set || !ops->shutdown || !data)
		return -EINVAL;
	tx = snd_soc_component_get_drvdata(provider);
	if (!tx->bolero2)
		return -EINVAL;
	mutex_lock(&tx->dmic.lock);
	if (tx->dmic.ops || tx->dmic.va_dev) {
		ret = -EBUSY;
	} else {
		tx->dmic.va_dev = get_device(va->dev);
		tx->dmic.data = data;
		tx->dmic.ops = ops;
	}
	mutex_unlock(&tx->dmic.lock);
	return ret;
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_bolero2_dmic_register);

int lpass_tx_macro_bolero2_dmic_set(struct snd_soc_component *provider,
				    unsigned int owner, unsigned int mic,
				    unsigned int divider, bool enable)
{
	struct tx_native_dmic *dmic;
	struct tx_macro *tx;
	bool busy = false;
	int ret, err;

	if (!provider || provider->driver != &tx_macro_component_drv || owner >= 16 ||
	    (enable && (mic >= 8 || divider > 5)))
		return -EINVAL;
	tx = snd_soc_component_get_drvdata(provider);
	dmic = &tx->dmic;
	mutex_lock(&dmic->lock);
	if (!dmic->ops) {
		ret = -ENODEV;
		goto out;
	}
	if (enable) {
		ret = tx_native_dmic_power(tx);
		if (ret)
			goto out;
	} else if (!dmic->powered) {
		ret = 0;
		goto out;
	}
	ret = dmic->ops->set(dmic->data, owner, mic, divider, enable, &busy);
	if (!busy) {
		err = tx_native_dmic_power_down(tx);
		if (!ret)
			ret = err;
	}
out:
	mutex_unlock(&dmic->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_bolero2_dmic_set);

int lpass_tx_macro_bolero2_dmic_unregister(struct snd_soc_component *provider, void *data)
{
	struct tx_native_dmic *dmic;
	struct tx_macro *tx;
	bool busy = false;
	int ret = 0, err;

	if (!provider || provider->driver != &tx_macro_component_drv)
		return -EINVAL;
	tx = snd_soc_component_get_drvdata(provider);
	dmic = &tx->dmic;
	/* Do not take the anchor/DAPM locks while holding the callback mutex. */
	mutex_lock(&dmic->lock);
	if (!dmic->ops || dmic->data != data) {
		mutex_unlock(&dmic->lock);
		return -EINVAL;
	}
	mutex_unlock(&dmic->lock);
	tx_macro_capture_revoke(tx);
	mutex_lock(&dmic->lock);
	if (!dmic->ops || dmic->data != data) {
		ret = -EINVAL;
		goto out;
	}
	if (dmic->powered)
		ret = dmic->ops->shutdown(dmic->data, &busy);
	/* ASoC remove cannot fail. Never retain a callback into a removed VA. */
	dmic->ops = NULL;
	dmic->data = NULL;
	if (!busy) {
		err = tx_native_dmic_power_down(tx);
		if (!ret)
			ret = err;
	}
	if (!dmic->powered) {
		put_device(dmic->va_dev);
		dmic->va_dev = NULL;
	}
out:
	mutex_unlock(&dmic->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_bolero2_dmic_unregister);

/* ASoC has stopped the whole card, VA has removed its reference and TX's
 * delayed work has been drained. Never use this to reset a live capture.
 */
static void tx_macro_mic_shutdown(struct tx_macro *tx)
{
	struct tx_shared_mic *mic = &tx->mic;
	bool put = false;
	int ret;

	mutex_lock(&mic->lock);
	if (!mic->powered)
		goto out;
	ret = tx_macro_mic_restore(tx);
	if (ret) {
		mic->failed = true;
		goto failed;
	}
	if (mic->mclk_held) {
		ret = tx_macro_mclk_enable(tx, false);
		if (ret) {
			mic->failed = true;
			goto failed;
		}
		mic->mclk_held = false;
	}
	if (tx_macro_mclk_faulted(tx)) {
		mic->failed = true;
		ret = -EIO;
		goto failed;
	}
	mic->active = 0;
	mic->powered = false;
	put = true;
	goto out;
failed:
	dev_err(tx->dev, "shared microphone shutdown failed: %d\n", ret);
	/* Keep power until platform cleanup. Reject card rebind after a fault. */
out:
	mutex_unlock(&mic->lock);
	if (put) {
		pm_runtime_mark_last_busy(tx->dev);
		pm_runtime_put_autosuspend(tx->dev);
	}
}

static int tx_macro_mute_power(struct tx_macro *tx, unsigned int decimator,
			       bool on);

static int tx_macro_amic_status(struct tx_macro *tx, unsigned int dec, bool *amic)
{
	unsigned int source, selector;
	int ret;

	*amic = false;
	ret = regmap_read(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG1(dec), &source);
	if (ret || !(source & SWR_MIC))
		return ret;
	if (tx->bolero2 || tx->data->ver > LPASS_VER_9_0_0) {
		*amic = true;
		return 0;
	}
	ret = regmap_read(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG0(dec), &selector);
	if (!ret)
		*amic = (selector & CDC_TX_MACRO_SWR_MIC_MUX_SEL_MASK) < TX_ADC_MAX;
	return ret;
}

static int tx_macro_dec_hpf_apply(struct tx_macro *tx, unsigned int dec, unsigned int cutoff)
{
	unsigned int cfg = CDC_TXn_TX_PATH_CFG0(dec);
	unsigned int gate = CDC_TXn_TX_PATH_SEC2(dec);
	unsigned int mask = CDC_TXn_HPF_F_CHANGE_MASK | CDC_TXn_HPF_ZERO_GATE_MASK;
	bool amic;
	int ret;

	ret = tx_macro_amic_status(tx, dec, &amic);
	if (ret)
		return ret;
	ret = regmap_write_bits(tx->regmap, cfg, CDC_TXn_HPF_CUT_FREQ_MASK, cutoff << 5);
	if (ret)
		return ret;
	if (amic) {
		ret = regmap_write_bits(tx->regmap, gate, mask, 0x02);
		if (ret)
			return ret;
		return regmap_write_bits(tx->regmap, gate, mask, 0x01);
	}
	ret = regmap_write_bits(tx->regmap, gate, CDC_TXn_HPF_F_CHANGE_MASK,
				CDC_TXn_HPF_F_CHANGE_MASK);
	if (ret)
		return ret;
	/* Minimum 1 clk cycle delay is required as per HW spec. */
	usleep_range(1000, 1010);
	return regmap_write_bits(tx->regmap, gate, CDC_TXn_HPF_F_CHANGE_MASK, 0);
}

static void tx_macro_tx_hpf_corner_freq_callback(struct work_struct *work)
{
	struct hpf_work *hpf = container_of(to_delayed_work(work), struct hpf_work, dwork);
	struct tx_macro *tx = hpf->tx;
	int ret, mute_ret;

	ret = tx_macro_dec_hpf_apply(tx, hpf->decimator, hpf->hpf_cut_off_freq);
	if (!ret) {
		tx->hpf_restore_pending[hpf->decimator] = false;
		return;
	}
	set_bit(hpf->decimator, &tx->dec_failed);
	mute_ret = tx_macro_mute_power(tx, hpf->decimator, false);
	if (mute_ret)
		dev_err(tx->dev, "TX%u HPF failure mute unconfirmed: %d\n",
			hpf->decimator, mute_ret);
	dev_err(tx->dev, "TX%u HPF restore failed: %d\n", hpf->decimator, ret);
}

static int tx_macro_apply_mute(struct tx_macro *tx, unsigned int decimator)
{
	struct tx_mute_work *work = &tx->tx_mute_dwork[decimator];
	bool mute = true;
	unsigned int i;
	int ret, mute_ret;

	lockdep_assert_held(&tx->mute_lock);
	if (!work->powered)
		return 0;

	if (!work->settling) {
		if (tx->capture_unmuted[decimator])
			mute = false;
		for (i = 0; i < TX_MACRO_MAX_DAIS; i++) {
			if (test_bit(decimator, &tx->active_ch_mask[i]) &&
			    !test_bit(i, &tx->muted_dais)) {
				mute = false;
				break;
			}
		}
	}

	ret = regmap_write_bits(tx->regmap, CDC_TXn_TX_PATH_CTL(decimator),
				CDC_TXn_PGA_MUTE_MASK, mute ? CDC_TXn_PGA_MUTE_MASK : 0);
	if (ret) {
		set_bit(decimator, &tx->dec_failed);
		work->powered = false;
		/* The failed write may have changed cache, hardware, both or neither. */
		mute_ret = regmap_write_bits(tx->regmap, CDC_TXn_TX_PATH_CTL(decimator),
					     CDC_TXn_PGA_MUTE_MASK, CDC_TXn_PGA_MUTE_MASK);
		if (mute_ret)
			dev_err(tx->dev, "TX%u failed mute rollback unconfirmed: %d\n",
				decimator, mute_ret);
	}
	return ret;
}

static int tx_macro_mute_power(struct tx_macro *tx, unsigned int decimator,
			       bool on)
{
	struct tx_mute_work *work = &tx->tx_mute_dwork[decimator];
	int ret;

	/* The worker takes mute_lock; never wait for it while holding the lock. */
	cancel_delayed_work_sync(&work->dwork);
	mutex_lock(&tx->mute_lock);
	work->powered = false;
	work->settling = on;
	ret = regmap_write_bits(tx->regmap, CDC_TXn_TX_PATH_CTL(decimator),
				CDC_TXn_PGA_MUTE_MASK, CDC_TXn_PGA_MUTE_MASK);
	if (ret >= 0)
		work->powered = on;
	else
		set_bit(decimator, &tx->dec_failed);
	mutex_unlock(&tx->mute_lock);

	return ret < 0 ? ret : 0;
}

static int tx_macro_schedule_unmute(struct tx_macro *tx, unsigned int decimator,
				    unsigned int delay_ms)
{
	struct tx_mute_work *work = &tx->tx_mute_dwork[decimator];
	int ret = 0;

	mutex_lock(&tx->mute_lock);
	if (!work->powered) {
		ret = -EIO;
	} else {
		queue_delayed_work(system_freezable_wq, &work->dwork,
				   msecs_to_jiffies(delay_ms));
	}
	mutex_unlock(&tx->mute_lock);

	return ret;
}

static void tx_macro_mute_update_callback(struct work_struct *work)
{
	struct tx_mute_work *tx_mute_dwork;
	struct tx_macro *tx;
	struct delayed_work *delayed_work;
	u8 decimator;
	int ret;

	delayed_work = to_delayed_work(work);
	tx_mute_dwork = container_of(delayed_work, struct tx_mute_work, dwork);
	tx = tx_mute_dwork->tx;
	decimator = tx_mute_dwork->decimator;

	mutex_lock(&tx->mute_lock);
	tx_mute_dwork->settling = false;
	ret = tx_macro_apply_mute(tx, decimator);
	mutex_unlock(&tx->mute_lock);
	if (ret < 0)
		dev_err(tx->dev, "TX%u settling mute update failed: %d\n", decimator, ret);
}

/* The card DAPM mutex serializes this vote and its failed-release obligation. */
static int tx_macro_dapm_mclk_put(struct tx_macro *tx)
{
	int ret;

	if (!tx->dapm_mclk_held)
		return 0;
	ret = tx_macro_mclk_enable(tx, false);
	tx->dapm_mclk_release_pending = ret != 0;
	if (!ret)
		tx->dapm_mclk_held = false;
	return ret;
}

static int tx_macro_mclk_event(struct snd_soc_dapm_widget *w,
			       struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *component = snd_soc_dapm_to_component(w->dapm);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	int ret = 0;

	switch (event) {
	case SND_SOC_DAPM_PRE_PMU:
		if (tx->dapm_mclk_release_pending) {
			ret = tx_macro_dapm_mclk_put(tx);
			if (ret)
				break;
		}
		if (!tx->dapm_mclk_held) {
			ret = tx_macro_mclk_enable(tx, true);
			if (!ret)
				tx->dapm_mclk_held = true;
		}
		break;
	case SND_SOC_DAPM_POST_PMD:
		ret = tx_macro_dapm_mclk_put(tx);
		break;
	}
	return ret;
}

static void tx_macro_update_smic_sel_v9(struct snd_soc_component *component,
					struct snd_soc_dapm_widget *widget,
					struct tx_macro *tx, u16 mic_sel_reg,
					unsigned int val)
{
	unsigned int dmic;
	u16 dmic_clk_reg;

	if (val < 5) {
		snd_soc_component_write_field(component, mic_sel_reg,
					      CDC_TXn_ADC_DMIC_SEL_MASK, 0);
	} else {
		snd_soc_component_write_field(component, mic_sel_reg,
					      CDC_TXn_ADC_DMIC_SEL_MASK, 1);
		dmic = TX_ADC_TO_DMIC(val);
		dmic_clk_reg = CDC_TX_TOP_CSR_SWR_DMIC_CTL(dmic);
		snd_soc_component_write_field(component, dmic_clk_reg,
					      CDC_TX_SWR_DMIC_CLK_SEL_MASK,
					      CDC_TX_SWR_MIC_CLK_DEFAULT);
	}
}

static void tx_macro_update_smic_sel_v9_2(struct snd_soc_component *component,
					  struct snd_soc_dapm_widget *widget,
					  struct tx_macro *tx, u16 mic_sel_reg,
					  unsigned int val)
{
	unsigned int dmic;
	u16 dmic_clk_reg;

	if (widget->shift) {
		/* MSM DMIC */
		snd_soc_component_write_field(component, mic_sel_reg,
					      CDC_TXn_ADC_DMIC_SEL_MASK, 1);

		dmic = TX_ADC_TO_DMIC(val);
		dmic_clk_reg = CDC_TX_TOP_CSR_SWR_DMIC_CTL(dmic);
		snd_soc_component_write_field(component, dmic_clk_reg,
					      CDC_TX_SWR_DMIC_CLK_SEL_MASK,
					      CDC_TX_SWR_MIC_CLK_DEFAULT);
	} else {
		snd_soc_component_write_field(component, mic_sel_reg,
					      CDC_TXn_ADC_DMIC_SEL_MASK, 0);
	}
}

/* TX selectors 5..12 use the shared VA DMIC block on Bolero 2.0. */
#define BOLERO2_VA_DMIC_CFG	0x0094
#define BOLERO2_VA_DMIC_RESET	BIT(7)

static int tx_bolero2_release_va_dmic_reset(struct snd_soc_component *component)
{
	struct snd_soc_component *va;
	int ret;

	/* Control callbacks run while the card owns its components. Do not
	 * retain a reverse provider pointer or invoke VA DAPM from here.
	 */
	for_each_card_components(component->card, va) {
		if (!of_device_is_compatible(va->dev->of_node,
					     "qcom,sm8350-lpass-va-macro"))
			continue;
		if (!va->regmap)
			return -ENODEV;
		ret = pm_runtime_resume_and_get(va->dev);
		if (ret < 0)
			return ret;
		ret = snd_soc_component_update_bits(va, BOLERO2_VA_DMIC_CFG,
						    BOLERO2_VA_DMIC_RESET, 0);
		pm_runtime_mark_last_busy(va->dev);
		pm_runtime_put_autosuspend(va->dev);
		return ret < 0 ? ret : 0;
	}
	return -ENODEV;
}

static int tx_macro_put_dec_enum_unlocked(struct snd_kcontrol *kcontrol,
					  struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_dapm_widget *widget = snd_soc_dapm_kcontrol_to_widget(kcontrol);
	struct snd_soc_component *component = snd_soc_dapm_to_component(widget->dapm);
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	unsigned int val;
	u16 mic_sel_reg;
	int ret;

	val = ucontrol->value.enumerated.item[0];
	if (val >= e->items)
		return -EINVAL;

	switch (e->reg) {
	case CDC_TX_INP_MUX_ADC_MUX0_CFG0:
		mic_sel_reg = CDC_TX0_TX_PATH_CFG0;
		break;
	case CDC_TX_INP_MUX_ADC_MUX1_CFG0:
		mic_sel_reg = CDC_TX1_TX_PATH_CFG0;
		break;
	case CDC_TX_INP_MUX_ADC_MUX2_CFG0:
		mic_sel_reg = CDC_TX2_TX_PATH_CFG0;
		break;
	case CDC_TX_INP_MUX_ADC_MUX3_CFG0:
		mic_sel_reg = CDC_TX3_TX_PATH_CFG0;
		break;
	case CDC_TX_INP_MUX_ADC_MUX4_CFG0:
		mic_sel_reg = CDC_TX4_TX_PATH_CFG0;
		break;
	case CDC_TX_INP_MUX_ADC_MUX5_CFG0:
		mic_sel_reg = CDC_TX5_TX_PATH_CFG0;
		break;
	case CDC_TX_INP_MUX_ADC_MUX6_CFG0:
		mic_sel_reg = CDC_TX6_TX_PATH_CFG0;
		break;
	case CDC_TX_INP_MUX_ADC_MUX7_CFG0:
		mic_sel_reg = CDC_TX7_TX_PATH_CFG0;
		break;
	default:
		dev_err(component->dev, "Error in configuration!!\n");
		return -EINVAL;
	}

	if (val && tx->bolero2) {
		if (!widget->shift && val >= 5) {
			ret = tx_bolero2_release_va_dmic_reset(component);
			if (ret)
				return ret;
		}
		ret = snd_soc_component_write_field(component, mic_sel_reg,
						    CDC_TXn_ADC_DMIC_SEL_MASK,
						    widget->shift || val >= 5);
		if (ret < 0)
			return ret;
	} else if (val != 0) {
		if (widget->shift) /* MSM DMIC */
			snd_soc_component_write_field(component, mic_sel_reg,
						      CDC_TXn_ADC_DMIC_SEL_MASK, 1);
		else if (tx->data->ver <= LPASS_VER_9_0_0)
			tx_macro_update_smic_sel_v9(component, widget, tx,
						    mic_sel_reg, val);
		else
			tx_macro_update_smic_sel_v9_2(component, widget, tx,
						      mic_sel_reg, val);
	}

	return snd_soc_dapm_put_enum_double(kcontrol, ucontrol);
}

static int tx_macro_put_dec_enum(struct snd_kcontrol *control, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_soc_dapm_kcontrol_to_component(control);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	int ret;

	ret = tx_macro_capture_control_begin(tx);
	if (ret)
		return ret;
	ret = tx_macro_put_dec_enum_unlocked(control, value);
	tx_macro_capture_control_end(tx);
	return ret;
}

static int tx_macro_tx_mixer_get(struct snd_kcontrol *kcontrol,
				 struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_dapm_widget *widget = snd_soc_dapm_kcontrol_to_widget(kcontrol);
	struct snd_soc_component *component = snd_soc_dapm_to_component(widget->dapm);
	struct soc_mixer_control *mc = (struct soc_mixer_control *)kcontrol->private_value;
	u32 dai_id = widget->shift;
	u32 dec_id = mc->shift;
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);

	if (test_bit(dec_id, &tx->active_ch_mask[dai_id]))
		ucontrol->value.integer.value[0] = 1;
	else
		ucontrol->value.integer.value[0] = 0;

	return 0;
}

static int tx_macro_tx_mixer_put_unlocked(struct snd_kcontrol *kcontrol,
					  struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_dapm_widget *widget = snd_soc_dapm_kcontrol_to_widget(kcontrol);
	struct snd_soc_component *component = snd_soc_dapm_to_component(widget->dapm);
	struct snd_soc_dapm_update *update = NULL;
	struct soc_mixer_control *mc = (struct soc_mixer_control *)kcontrol->private_value;
	u32 dai_id = widget->shift;
	u32 dec_id = mc->shift;
	u32 enable = ucontrol->value.integer.value[0];
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	int ret;

	mutex_lock(&tx->mute_lock);
	if (!!enable == test_bit(dec_id, &tx->active_ch_mask[dai_id])) {
		mutex_unlock(&tx->mute_lock);
		return 0;
	}

	if (enable)
		set_bit(dec_id, &tx->active_ch_mask[dai_id]);
	else
		clear_bit(dec_id, &tx->active_ch_mask[dai_id]);
	tx->active_ch_cnt[dai_id] = hweight_long(tx->active_ch_mask[dai_id]);
	/* A shared powered decimator may not receive another DAPM event. */
	ret = tx_macro_apply_mute(tx, dec_id);
	if (ret < 0) {
		if (enable)
			clear_bit(dec_id, &tx->active_ch_mask[dai_id]);
		else
			set_bit(dec_id, &tx->active_ch_mask[dai_id]);
		tx->active_ch_cnt[dai_id] = hweight_long(tx->active_ch_mask[dai_id]);
	}
	mutex_unlock(&tx->mute_lock);
	if (ret < 0)
		return ret;
	snd_soc_dapm_mixer_update_power(widget->dapm, kcontrol, enable, update);

	return 1;
}

static int tx_macro_tx_mixer_put(struct snd_kcontrol *control, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_soc_dapm_kcontrol_to_component(control);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	int ret;

	ret = tx_macro_capture_control_begin(tx);
	if (ret)
		return ret;
	ret = tx_macro_tx_mixer_put_unlocked(control, value);
	tx_macro_capture_control_end(tx);
	return ret;
}

static int tx_macro_native_dmic_set(struct tx_macro *tx, unsigned int dec, bool enable)
{
	unsigned int source, selector;
	int ret;

	if (!tx->bolero2)
		return 0;
	if (!enable)
		return lpass_tx_macro_bolero2_dmic_set(tx->component, dec, 0, 0, false);
	ret = regmap_read(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG1(dec), &source);
	if (ret)
		return ret;
	if ((source & 0x3) != MSM_DMIC)
		return 0;
	ret = regmap_read(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG0(dec), &selector);
	if (ret)
		return ret;
	selector = (selector >> 4) & 0xf;
	if (!selector)
		return 0;
	if (selector > 8)
		return -EINVAL;
	return lpass_tx_macro_bolero2_dmic_set(tx->component, dec, selector - 1,
					       tx->dmic_clk_div, true);
}

/* Restore a queued HPF transition before stopping or retrying the path. */
static int tx_macro_dec_hpf_restore(struct tx_macro *tx, unsigned int dec)
{
	struct hpf_work *work = &tx->tx_hpf_work[dec];
	int ret;

	cancel_delayed_work_sync(&work->dwork);
	if (!tx->hpf_restore_pending[dec])
		return 0;
	ret = tx_macro_dec_hpf_apply(tx, dec, work->hpf_cut_off_freq);
	if (!ret)
		tx->hpf_restore_pending[dec] = false;
	return ret;
}

/* POST may still run after a PRE error. Force each stop write on retries:
 * a failed regmap transaction may already have updated its cache.
 */
static int tx_macro_dec_stop(struct tx_macro *tx, unsigned int dec)
{
	unsigned int ctl = CDC_TXn_TX_PATH_CTL(dec);
	unsigned int cfg = CDC_TXn_TX_PATH_CFG0(dec);
	int ret;

	ret = tx_macro_mute_power(tx, dec, false);
	if (ret)
		return ret;
	ret = tx_macro_dec_hpf_restore(tx, dec);
	if (ret)
		return ret;
	if (tx->bolero2) {
		ret = tx_macro_mic_set(tx, dec, false);
		if (ret)
			return ret;
	}
	ret = regmap_write_bits(tx->regmap, ctl, CDC_TXn_CLK_EN_MASK, 0);
	if (ret)
		return ret;
	ret = regmap_write_bits(tx->regmap, cfg, CDC_TXn_ADC_MODE_MASK, 0);
	if (ret)
		return ret;
	ret = regmap_write_bits(tx->regmap, ctl, CDC_TXn_PGA_MUTE_MASK, 0);
	if (ret)
		return ret;
	if (tx->bcs_enable || test_bit(dec, &tx->bcs_active)) {
		ret = regmap_write_bits(tx->regmap, cfg, CDC_TXn_PH_EN_MASK, 0);
		if (ret)
			return ret;
		if (!(tx->bcs_active & ~BIT(dec))) {
			ret = regmap_write_bits(tx->regmap, CDC_TX0_TX_PATH_SEC7,
						CDC_TX0_MBHC_CTL_EN_MASK, 0);
			if (ret)
				return ret;
		}
		clear_bit(dec, &tx->bcs_active);
		tx->bcs_clk_en = tx->bcs_active != 0;
	}
	return tx_macro_native_dmic_set(tx, dec, false);
}

static int tx_macro_dec_start(struct tx_macro *tx, unsigned int dec, bool post)
{
	struct regmap *map = tx->regmap;
	unsigned int cfg = CDC_TXn_TX_PATH_CFG0(dec);
	unsigned int gate = CDC_TXn_TX_PATH_SEC2(dec);
	unsigned int source, selector, value, cutoff, dmic_reg;
	int hpf_delay = TX_MACRO_DMIC_HPF_DELAY_MS;
	int unmute_delay = TX_MACRO_DMIC_UNMUTE_DELAY_MS;
	bool amic = false;
	int ret;

	ret = tx_macro_dec_hpf_restore(tx, dec);
	if (ret)
		return ret;
	ret = regmap_read(map, CDC_TX_INP_MUX_ADC_MUXn_CFG1(dec), &source);
	if (ret)
		return ret;
	if (source & SWR_MIC) {
		ret = regmap_read(map, CDC_TX_INP_MUX_ADC_MUXn_CFG0(dec), &selector);
		if (ret)
			return ret;
		selector &= CDC_TX_MACRO_SWR_MIC_MUX_SEL_MASK;
		amic = tx->bolero2 || tx->data->ver > LPASS_VER_9_0_0 || selector < TX_ADC_MAX;
		if (!tx->bolero2 && selector >= TX_ADC_MAX) {
			dmic_reg = CDC_TX_TOP_CSR_SWR_DMIC_CTL(TX_ADC_TO_DMIC(selector));
			ret = regmap_write_bits(map, dmic_reg,
						CDC_TX_SWR_DMIC_CLK_SEL_MASK,
						CDC_TX_SWR_MIC_CLK_DEFAULT << 1);
			if (ret)
				return ret;
		}
	}
	/* Repeat the PRE writes in POST: DAPM only logs a failed PRE event. */
	ret = regmap_write_bits(map, cfg, CDC_TXn_ADC_MODE_MASK, tx->dec_mode[dec] << 1);
	if (ret)
		return ret;
	ret = tx_macro_mute_power(tx, dec, true);
	if (ret)
		return ret;
	ret = tx_macro_native_dmic_set(tx, dec, true);
	if (ret || !post)
		return ret;
	if (tx->bolero2 && (source & SWR_MIC)) {
		ret = tx_macro_mic_set(tx, dec, true);
		if (ret)
			return ret;
	}
	ret = regmap_write_bits(map, CDC_TXn_TX_PATH_CTL(dec),
				CDC_TXn_CLK_EN_MASK, CDC_TXn_CLK_EN_MASK);
	if (ret)
		return ret;
	if (!amic) {
		ret = regmap_write_bits(map, gate, CDC_TXn_HPF_ZERO_GATE_MASK, 0);
		if (ret)
			return ret;
		usleep_range(1000, 1010);
	}
	ret = regmap_read(map, cfg, &value);
	if (ret)
		return ret;
	cutoff = (value & CDC_TXn_HPF_CUT_FREQ_MASK) >> 5;
	tx->tx_hpf_work[dec].hpf_cut_off_freq = cutoff;
	if (cutoff != CF_MIN_3DB_150HZ) {
		tx->hpf_restore_pending[dec] = true;
		ret = regmap_write_bits(map, cfg, CDC_TXn_HPF_CUT_FREQ_MASK,
					CF_MIN_3DB_150HZ << 5);
		if (ret)
			return ret;
		ret = regmap_write_bits(map, gate,
					CDC_TXn_HPF_F_CHANGE_MASK | CDC_TXn_HPF_ZERO_GATE_MASK,
					0x02);
		if (ret)
			return ret;
		if (!amic) {
			ret = regmap_write_bits(map, gate,
						CDC_TXn_HPF_F_CHANGE_MASK |
						CDC_TXn_HPF_ZERO_GATE_MASK, 0);
			if (ret)
				return ret;
		}
		ret = regmap_write_bits(map, gate,
					CDC_TXn_HPF_F_CHANGE_MASK | CDC_TXn_HPF_ZERO_GATE_MASK,
					0x01);
		if (ret)
			return ret;
		usleep_range(6000, 6010);
	}
	/* Apply gain only after enabling the decimator. */
	ret = regmap_read(map, CDC_TXn_TX_VOL_CTL(dec), &value);
	if (ret)
		return ret;
	ret = regmap_write(map, CDC_TXn_TX_VOL_CTL(dec), value);
	if (ret)
		return ret;
	if (tx->bcs_enable) {
		/* Remember even an uncertain write until this DEC confirms stop. */
		set_bit(dec, &tx->bcs_active);
		ret = regmap_write_bits(map, cfg, CDC_TXn_PH_EN_MASK, CDC_TXn_PH_EN_MASK);
		if (ret)
			return ret;
		tx->bcs_clk_en = true;
	}
	if (amic) {
		hpf_delay = TX_MACRO_AMIC_HPF_DELAY_MS;
		unmute_delay = TX_MACRO_AMIC_UNMUTE_DELAY_MS;
	}
	/* No asynchronous unmute or HPF work before every setup write succeeds. */
	if (cutoff != CF_MIN_3DB_150HZ)
		queue_delayed_work(system_freezable_wq, &tx->tx_hpf_work[dec].dwork,
				   msecs_to_jiffies(hpf_delay));
	return tx_macro_schedule_unmute(tx, dec, unmute_delay);
}

static int tx_macro_enable_dec(struct snd_soc_dapm_widget *w,
			       struct snd_kcontrol *kcontrol, int event)
{
	struct snd_soc_component *component = snd_soc_dapm_to_component(w->dapm);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	unsigned int dec = w->shift;
	int ret = 0;

	switch (event) {
	case SND_SOC_DAPM_PRE_PMU:
	case SND_SOC_DAPM_POST_PMU:
		if (test_bit(dec, &tx->dec_failed)) {
			ret = tx_macro_dec_stop(tx, dec);
			if (ret)
				break;
			clear_bit(dec, &tx->dec_failed);
		}
		ret = tx_macro_dec_start(tx, dec, event == SND_SOC_DAPM_POST_PMU);
		break;
	case SND_SOC_DAPM_PRE_PMD:
		ret = tx_macro_dec_hpf_restore(tx, dec);
		if (ret)
			break;
		ret = tx_macro_mute_power(tx, dec, false);
		if (ret)
			break;
		if (tx->bolero2)
			ret = tx_macro_mic_set(tx, dec, false);
		break;
	case SND_SOC_DAPM_POST_PMD:
		ret = tx_macro_dec_stop(tx, dec);
		if (!ret)
			clear_bit(dec, &tx->dec_failed);
		break;
	}
	if (ret) {
		set_bit(dec, &tx->dec_failed);
		/* DAPM may continue. Cancel unmute even if the mute write fails. */
		tx_macro_mute_power(tx, dec, false);
		cancel_delayed_work_sync(&tx->tx_hpf_work[dec].dwork);
	}
	return ret;
}

static int tx_macro_dec_mode_get(struct snd_kcontrol *kcontrol,
				 struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;
	int path = e->shift_l;

	ucontrol->value.enumerated.item[0] = tx->dec_mode[path];

	return 0;
}

static int tx_macro_dec_mode_put_unlocked(struct snd_kcontrol *kcontrol,
					  struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_soc_kcontrol_component(kcontrol);
	int value = ucontrol->value.enumerated.item[0];
	struct soc_enum *e = (struct soc_enum *)kcontrol->private_value;
	int path = e->shift_l;
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);

	if (tx->dec_mode[path] == value)
		return 0;

	tx->dec_mode[path] = value;

	return 1;
}

static int tx_macro_dec_mode_put(struct snd_kcontrol *control, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(control);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	int ret;

	ret = tx_macro_capture_control_begin(tx);
	if (ret)
		return ret;
	ret = tx_macro_dec_mode_put_unlocked(control, value);
	tx_macro_capture_control_end(tx);
	return ret;
}

static int tx_macro_get_bcs(struct snd_kcontrol *kcontrol,
			    struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);

	ucontrol->value.integer.value[0] = tx->bcs_enable;

	return 0;
}

static int tx_macro_set_bcs_unlocked(struct snd_kcontrol *kcontrol,
				     struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	int value = ucontrol->value.integer.value[0];
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);

	tx->bcs_enable = value;

	return 0;
}

static int tx_macro_set_bcs(struct snd_kcontrol *control, struct snd_ctl_elem_value *value)
{
	struct snd_soc_component *component = snd_kcontrol_chip(control);
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	int ret;

	ret = tx_macro_capture_control_begin(tx);
	if (ret)
		return ret;
	ret = tx_macro_set_bcs_unlocked(control, value);
	tx_macro_capture_control_end(tx);
	return ret;
}

static int tx_macro_hw_params(struct snd_pcm_substream *substream,
			      struct snd_pcm_hw_params *params,
			      struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	u32 sample_rate;
	u8 decimator;
	int tx_fs_rate, ret;
	unsigned int value;
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);

	sample_rate = params_rate(params);
	switch (sample_rate) {
	case 8000:
		tx_fs_rate = 0;
		break;
	case 16000:
		tx_fs_rate = 1;
		break;
	case 32000:
		tx_fs_rate = 3;
		break;
	case 48000:
		tx_fs_rate = 4;
		break;
	case 96000:
		tx_fs_rate = 5;
		break;
	case 192000:
		tx_fs_rate = 6;
		break;
	case 384000:
		tx_fs_rate = 7;
		break;
	default:
		dev_err(component->dev, "%s: Invalid TX sample rate: %d\n",
			__func__, params_rate(params));
		return -EINVAL;
	}

	ret = tx_macro_capture_control_begin(tx);
	if (ret) {
		if (ret != -EBUSY)
			return ret;
		/* A peer may re-prepare the same fixed format while voice owns it. */
		mutex_lock(&tx->mute_lock);
		for_each_set_bit(decimator, &tx->active_ch_mask[dai->id], TX_MACRO_DEC_MAX) {
			ret = regmap_read(tx->regmap, CDC_TXn_TX_PATH_CTL(decimator), &value);
			if (ret)
				break;
			if ((value & CDC_TXn_PCM_RATE_MASK) != tx_fs_rate) {
				ret = -EBUSY;
				break;
			}
		}
		mutex_unlock(&tx->mute_lock);
		return ret;
	}
	for_each_set_bit(decimator, &tx->active_ch_mask[dai->id], TX_MACRO_DEC_MAX) {
		ret = regmap_write_bits(tx->regmap, CDC_TXn_TX_PATH_CTL(decimator),
					CDC_TXn_PCM_RATE_MASK, tx_fs_rate);
		if (ret) {
			set_bit(decimator, &tx->dec_failed);
			break;
		}
	}
	tx_macro_capture_control_end(tx);
	return ret;
}

static int tx_macro_get_channel_map(const struct snd_soc_dai *dai,
				    unsigned int *tx_num, unsigned int *tx_slot,
				    unsigned int *rx_num, unsigned int *rx_slot)
{
	struct snd_soc_component *component = dai->component;
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);

	switch (dai->id) {
	case TX_MACRO_AIF1_CAP:
	case TX_MACRO_AIF2_CAP:
	case TX_MACRO_AIF3_CAP:
		*tx_slot = tx->active_ch_mask[dai->id];
		*tx_num = tx->active_ch_cnt[dai->id];
		break;
	default:
		break;
	}
	return 0;
}

static int tx_macro_digital_mute(struct snd_soc_dai *dai, int mute, int stream)
{
	struct snd_soc_component *component = dai->component;
	struct tx_macro *tx = snd_soc_component_get_drvdata(component);
	u8 decimator;
	int ret = 0, err;

	mutex_lock(&tx->mute_lock);
	if (mute)
		set_bit(dai->id, &tx->muted_dais);
	else
		clear_bit(dai->id, &tx->muted_dais);
	for_each_set_bit(decimator, &tx->active_ch_mask[dai->id], TX_MACRO_DEC_MAX) {
		err = tx_macro_apply_mute(tx, decimator);
		if (err < 0 && !ret)
			ret = err;
	}
	mutex_unlock(&tx->mute_lock);

	return ret;
}

static const struct snd_soc_dai_ops tx_macro_dai_ops = {
	.hw_params = tx_macro_hw_params,
	.get_channel_map = tx_macro_get_channel_map,
	.mute_stream = tx_macro_digital_mute,
};

static struct snd_soc_dai_driver tx_macro_dai[] = {
	{
		.name = "tx_macro_tx1",
		.id = TX_MACRO_AIF1_CAP,
		.capture = {
			.stream_name = "TX_AIF1 Capture",
			.rates = TX_MACRO_RATES,
			.formats = TX_MACRO_FORMATS,
			.rate_max = 192000,
			.rate_min = 8000,
			.channels_min = 1,
			.channels_max = 8,
		},
		.ops = &tx_macro_dai_ops,
	},
	{
		.name = "tx_macro_tx2",
		.id = TX_MACRO_AIF2_CAP,
		.capture = {
			.stream_name = "TX_AIF2 Capture",
			.rates = TX_MACRO_RATES,
			.formats = TX_MACRO_FORMATS,
			.rate_max = 192000,
			.rate_min = 8000,
			.channels_min = 1,
			.channels_max = 8,
		},
		.ops = &tx_macro_dai_ops,
	},
	{
		.name = "tx_macro_tx3",
		.id = TX_MACRO_AIF3_CAP,
		.capture = {
			.stream_name = "TX_AIF3 Capture",
			.rates = TX_MACRO_RATES,
			.formats = TX_MACRO_FORMATS,
			.rate_max = 192000,
			.rate_min = 8000,
			.channels_min = 1,
			.channels_max = 8,
		},
		.ops = &tx_macro_dai_ops,
	},
};

static const char * const adc_mux_text[] = {
	"MSM_DMIC", "SWR_MIC", "ANC_FB_TUNE1"
};

static SOC_ENUM_SINGLE_DECL(tx_dec0_enum, CDC_TX_INP_MUX_ADC_MUX0_CFG1,
		   0, adc_mux_text);
static SOC_ENUM_SINGLE_DECL(tx_dec1_enum, CDC_TX_INP_MUX_ADC_MUX1_CFG1,
		   0, adc_mux_text);
static SOC_ENUM_SINGLE_DECL(tx_dec2_enum, CDC_TX_INP_MUX_ADC_MUX2_CFG1,
		   0, adc_mux_text);
static SOC_ENUM_SINGLE_DECL(tx_dec3_enum, CDC_TX_INP_MUX_ADC_MUX3_CFG1,
		   0, adc_mux_text);
static SOC_ENUM_SINGLE_DECL(tx_dec4_enum, CDC_TX_INP_MUX_ADC_MUX4_CFG1,
		   0, adc_mux_text);
static SOC_ENUM_SINGLE_DECL(tx_dec5_enum, CDC_TX_INP_MUX_ADC_MUX5_CFG1,
		   0, adc_mux_text);
static SOC_ENUM_SINGLE_DECL(tx_dec6_enum, CDC_TX_INP_MUX_ADC_MUX6_CFG1,
		   0, adc_mux_text);
static SOC_ENUM_SINGLE_DECL(tx_dec7_enum, CDC_TX_INP_MUX_ADC_MUX7_CFG1,
		   0, adc_mux_text);

static const struct snd_kcontrol_new tx_dec0_mux = SOC_DAPM_ENUM_EXT("tx_dec0", tx_dec0_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);
static const struct snd_kcontrol_new tx_dec1_mux = SOC_DAPM_ENUM_EXT("tx_dec1", tx_dec1_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);
static const struct snd_kcontrol_new tx_dec2_mux = SOC_DAPM_ENUM_EXT("tx_dec2", tx_dec2_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);
static const struct snd_kcontrol_new tx_dec3_mux = SOC_DAPM_ENUM_EXT("tx_dec3", tx_dec3_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);
static const struct snd_kcontrol_new tx_dec4_mux = SOC_DAPM_ENUM_EXT("tx_dec4", tx_dec4_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);
static const struct snd_kcontrol_new tx_dec5_mux = SOC_DAPM_ENUM_EXT("tx_dec5", tx_dec5_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);
static const struct snd_kcontrol_new tx_dec6_mux = SOC_DAPM_ENUM_EXT("tx_dec6", tx_dec6_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);
static const struct snd_kcontrol_new tx_dec7_mux = SOC_DAPM_ENUM_EXT("tx_dec7", tx_dec7_enum,
			snd_soc_dapm_get_enum_double, tx_macro_capture_put_enum);

static const char * const dmic_mux_text[] = {
	"ZERO", "DMIC0", "DMIC1", "DMIC2", "DMIC3",
	"DMIC4", "DMIC5", "DMIC6", "DMIC7"
};

static SOC_ENUM_SINGLE_DECL(tx_dmic0_enum, CDC_TX_INP_MUX_ADC_MUX0_CFG0,
			4, dmic_mux_text);

static SOC_ENUM_SINGLE_DECL(tx_dmic1_enum, CDC_TX_INP_MUX_ADC_MUX1_CFG0,
			4, dmic_mux_text);

static SOC_ENUM_SINGLE_DECL(tx_dmic2_enum, CDC_TX_INP_MUX_ADC_MUX2_CFG0,
			4, dmic_mux_text);

static SOC_ENUM_SINGLE_DECL(tx_dmic3_enum, CDC_TX_INP_MUX_ADC_MUX3_CFG0,
			4, dmic_mux_text);

static SOC_ENUM_SINGLE_DECL(tx_dmic4_enum, CDC_TX_INP_MUX_ADC_MUX4_CFG0,
			4, dmic_mux_text);

static SOC_ENUM_SINGLE_DECL(tx_dmic5_enum, CDC_TX_INP_MUX_ADC_MUX5_CFG0,
			4, dmic_mux_text);

static SOC_ENUM_SINGLE_DECL(tx_dmic6_enum, CDC_TX_INP_MUX_ADC_MUX6_CFG0,
			4, dmic_mux_text);

static SOC_ENUM_SINGLE_DECL(tx_dmic7_enum, CDC_TX_INP_MUX_ADC_MUX7_CFG0,
			4, dmic_mux_text);

static const struct snd_kcontrol_new tx_dmic0_mux = SOC_DAPM_ENUM_EXT("tx_dmic0", tx_dmic0_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_dmic1_mux = SOC_DAPM_ENUM_EXT("tx_dmic1", tx_dmic1_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_dmic2_mux = SOC_DAPM_ENUM_EXT("tx_dmic2", tx_dmic2_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_dmic3_mux = SOC_DAPM_ENUM_EXT("tx_dmic3", tx_dmic3_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_dmic4_mux = SOC_DAPM_ENUM_EXT("tx_dmic4", tx_dmic4_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_dmic5_mux = SOC_DAPM_ENUM_EXT("tx_dmic5", tx_dmic5_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_dmic6_mux = SOC_DAPM_ENUM_EXT("tx_dmic6", tx_dmic6_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_dmic7_mux = SOC_DAPM_ENUM_EXT("tx_dmic7", tx_dmic7_enum,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);

static const char * const dec_mode_mux_text[] = {
	"ADC_DEFAULT", "ADC_LOW_PWR", "ADC_HIGH_PERF",
};

static const struct soc_enum dec_mode_mux_enum[] = {
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 0, ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 1, ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 2,  ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 3, ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 4, ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 5, ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 6, ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
	SOC_ENUM_SINGLE(SND_SOC_NOPM, 7, ARRAY_SIZE(dec_mode_mux_text),
			dec_mode_mux_text),
};

static const struct snd_kcontrol_new tx_aif1_cap_mixer[] = {
	SOC_SINGLE_EXT("DEC0", SND_SOC_NOPM, TX_MACRO_DEC0, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC1", SND_SOC_NOPM, TX_MACRO_DEC1, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC2", SND_SOC_NOPM, TX_MACRO_DEC2, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC3", SND_SOC_NOPM, TX_MACRO_DEC3, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC4", SND_SOC_NOPM, TX_MACRO_DEC4, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC5", SND_SOC_NOPM, TX_MACRO_DEC5, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC6", SND_SOC_NOPM, TX_MACRO_DEC6, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC7", SND_SOC_NOPM, TX_MACRO_DEC7, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
};

static const struct snd_kcontrol_new tx_aif2_cap_mixer[] = {
	SOC_SINGLE_EXT("DEC0", SND_SOC_NOPM, TX_MACRO_DEC0, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC1", SND_SOC_NOPM, TX_MACRO_DEC1, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC2", SND_SOC_NOPM, TX_MACRO_DEC2, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC3", SND_SOC_NOPM, TX_MACRO_DEC3, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC4", SND_SOC_NOPM, TX_MACRO_DEC4, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC5", SND_SOC_NOPM, TX_MACRO_DEC5, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC6", SND_SOC_NOPM, TX_MACRO_DEC6, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC7", SND_SOC_NOPM, TX_MACRO_DEC7, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
};

static const struct snd_kcontrol_new tx_aif3_cap_mixer[] = {
	SOC_SINGLE_EXT("DEC0", SND_SOC_NOPM, TX_MACRO_DEC0, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC1", SND_SOC_NOPM, TX_MACRO_DEC1, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC2", SND_SOC_NOPM, TX_MACRO_DEC2, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC3", SND_SOC_NOPM, TX_MACRO_DEC3, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC4", SND_SOC_NOPM, TX_MACRO_DEC4, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC5", SND_SOC_NOPM, TX_MACRO_DEC5, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC6", SND_SOC_NOPM, TX_MACRO_DEC6, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
	SOC_SINGLE_EXT("DEC7", SND_SOC_NOPM, TX_MACRO_DEC7, 1, 0,
			tx_macro_tx_mixer_get, tx_macro_tx_mixer_put),
};

static const struct snd_soc_dapm_widget tx_macro_dapm_widgets[] = {
	SND_SOC_DAPM_AIF_OUT("TX_AIF1 CAP", "TX_AIF1 Capture", 0,
		SND_SOC_NOPM, TX_MACRO_AIF1_CAP, 0),

	SND_SOC_DAPM_AIF_OUT("TX_AIF2 CAP", "TX_AIF2 Capture", 0,
		SND_SOC_NOPM, TX_MACRO_AIF2_CAP, 0),

	SND_SOC_DAPM_AIF_OUT("TX_AIF3 CAP", "TX_AIF3 Capture", 0,
		SND_SOC_NOPM, TX_MACRO_AIF3_CAP, 0),

	SND_SOC_DAPM_MIXER("TX_AIF1_CAP Mixer", SND_SOC_NOPM, TX_MACRO_AIF1_CAP, 0,
		tx_aif1_cap_mixer, ARRAY_SIZE(tx_aif1_cap_mixer)),

	SND_SOC_DAPM_MIXER("TX_AIF2_CAP Mixer", SND_SOC_NOPM, TX_MACRO_AIF2_CAP, 0,
		tx_aif2_cap_mixer, ARRAY_SIZE(tx_aif2_cap_mixer)),

	SND_SOC_DAPM_MIXER("TX_AIF3_CAP Mixer", SND_SOC_NOPM, TX_MACRO_AIF3_CAP, 0,
		tx_aif3_cap_mixer, ARRAY_SIZE(tx_aif3_cap_mixer)),

	SND_SOC_DAPM_MUX("TX DMIC MUX0", SND_SOC_NOPM, 4, 0, &tx_dmic0_mux),
	SND_SOC_DAPM_MUX("TX DMIC MUX1", SND_SOC_NOPM, 4, 0, &tx_dmic1_mux),
	SND_SOC_DAPM_MUX("TX DMIC MUX2", SND_SOC_NOPM, 4, 0, &tx_dmic2_mux),
	SND_SOC_DAPM_MUX("TX DMIC MUX3", SND_SOC_NOPM, 4, 0, &tx_dmic3_mux),
	SND_SOC_DAPM_MUX("TX DMIC MUX4", SND_SOC_NOPM, 4, 0, &tx_dmic4_mux),
	SND_SOC_DAPM_MUX("TX DMIC MUX5", SND_SOC_NOPM, 4, 0, &tx_dmic5_mux),
	SND_SOC_DAPM_MUX("TX DMIC MUX6", SND_SOC_NOPM, 4, 0, &tx_dmic6_mux),
	SND_SOC_DAPM_MUX("TX DMIC MUX7", SND_SOC_NOPM, 4, 0, &tx_dmic7_mux),

	SND_SOC_DAPM_INPUT("TX DMIC0"),
	SND_SOC_DAPM_INPUT("TX DMIC1"),
	SND_SOC_DAPM_INPUT("TX DMIC2"),
	SND_SOC_DAPM_INPUT("TX DMIC3"),
	SND_SOC_DAPM_INPUT("TX DMIC4"),
	SND_SOC_DAPM_INPUT("TX DMIC5"),
	SND_SOC_DAPM_INPUT("TX DMIC6"),
	SND_SOC_DAPM_INPUT("TX DMIC7"),

	SND_SOC_DAPM_MUX_E("TX DEC0 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC0, 0,
			   &tx_dec0_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_MUX_E("TX DEC1 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC1, 0,
			   &tx_dec1_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_MUX_E("TX DEC2 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC2, 0,
			   &tx_dec2_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_MUX_E("TX DEC3 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC3, 0,
			   &tx_dec3_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_MUX_E("TX DEC4 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC4, 0,
			   &tx_dec4_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_MUX_E("TX DEC5 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC5, 0,
			   &tx_dec5_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_MUX_E("TX DEC6 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC6, 0,
			   &tx_dec6_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_MUX_E("TX DEC7 MUX", SND_SOC_NOPM,
			   TX_MACRO_DEC7, 0,
			   &tx_dec7_mux, tx_macro_enable_dec,
			   SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMU |
			   SND_SOC_DAPM_PRE_PMD | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_SUPPLY_S("TX_MCLK", 0, SND_SOC_NOPM, 0, 0,
	tx_macro_mclk_event, SND_SOC_DAPM_PRE_PMU | SND_SOC_DAPM_POST_PMD),

	SND_SOC_DAPM_SUPPLY_S("TX_SWR_CLK", 0, SND_SOC_NOPM, 0, 0, NULL, 0),

	SND_SOC_DAPM_SUPPLY_S("VA_SWR_CLK", 0, SND_SOC_NOPM, 0, 0,
			NULL, 0),
};

static const struct snd_soc_dapm_route tx_audio_map[] = {
	{"TX_AIF1 CAP", NULL, "TX_MCLK"},
	{"TX_AIF2 CAP", NULL, "TX_MCLK"},
	{"TX_AIF3 CAP", NULL, "TX_MCLK"},

	{"TX_AIF1 CAP", NULL, "TX_AIF1_CAP Mixer"},
	{"TX_AIF2 CAP", NULL, "TX_AIF2_CAP Mixer"},
	{"TX_AIF3 CAP", NULL, "TX_AIF3_CAP Mixer"},

	{"TX_AIF1_CAP Mixer", "DEC0", "TX DEC0 MUX"},
	{"TX_AIF1_CAP Mixer", "DEC1", "TX DEC1 MUX"},
	{"TX_AIF1_CAP Mixer", "DEC2", "TX DEC2 MUX"},
	{"TX_AIF1_CAP Mixer", "DEC3", "TX DEC3 MUX"},
	{"TX_AIF1_CAP Mixer", "DEC4", "TX DEC4 MUX"},
	{"TX_AIF1_CAP Mixer", "DEC5", "TX DEC5 MUX"},
	{"TX_AIF1_CAP Mixer", "DEC6", "TX DEC6 MUX"},
	{"TX_AIF1_CAP Mixer", "DEC7", "TX DEC7 MUX"},

	{"TX_AIF2_CAP Mixer", "DEC0", "TX DEC0 MUX"},
	{"TX_AIF2_CAP Mixer", "DEC1", "TX DEC1 MUX"},
	{"TX_AIF2_CAP Mixer", "DEC2", "TX DEC2 MUX"},
	{"TX_AIF2_CAP Mixer", "DEC3", "TX DEC3 MUX"},
	{"TX_AIF2_CAP Mixer", "DEC4", "TX DEC4 MUX"},
	{"TX_AIF2_CAP Mixer", "DEC5", "TX DEC5 MUX"},
	{"TX_AIF2_CAP Mixer", "DEC6", "TX DEC6 MUX"},
	{"TX_AIF2_CAP Mixer", "DEC7", "TX DEC7 MUX"},

	{"TX_AIF3_CAP Mixer", "DEC0", "TX DEC0 MUX"},
	{"TX_AIF3_CAP Mixer", "DEC1", "TX DEC1 MUX"},
	{"TX_AIF3_CAP Mixer", "DEC2", "TX DEC2 MUX"},
	{"TX_AIF3_CAP Mixer", "DEC3", "TX DEC3 MUX"},
	{"TX_AIF3_CAP Mixer", "DEC4", "TX DEC4 MUX"},
	{"TX_AIF3_CAP Mixer", "DEC5", "TX DEC5 MUX"},
	{"TX_AIF3_CAP Mixer", "DEC6", "TX DEC6 MUX"},
	{"TX_AIF3_CAP Mixer", "DEC7", "TX DEC7 MUX"},

	{"TX DEC0 MUX", NULL, "TX_MCLK"},
	{"TX DEC1 MUX", NULL, "TX_MCLK"},
	{"TX DEC2 MUX", NULL, "TX_MCLK"},
	{"TX DEC3 MUX", NULL, "TX_MCLK"},
	{"TX DEC4 MUX", NULL, "TX_MCLK"},
	{"TX DEC5 MUX", NULL, "TX_MCLK"},
	{"TX DEC6 MUX", NULL, "TX_MCLK"},
	{"TX DEC7 MUX", NULL, "TX_MCLK"},

	{"TX DEC0 MUX", "MSM_DMIC", "TX DMIC MUX0"},
	{"TX DMIC MUX0", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX0", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX0", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX0", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX0", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX0", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX0", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX0", "DMIC7", "TX DMIC7"},

	{"TX DEC1 MUX", "MSM_DMIC", "TX DMIC MUX1"},
	{"TX DMIC MUX1", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX1", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX1", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX1", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX1", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX1", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX1", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX1", "DMIC7", "TX DMIC7"},

	{"TX DEC2 MUX", "MSM_DMIC", "TX DMIC MUX2"},
	{"TX DMIC MUX2", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX2", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX2", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX2", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX2", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX2", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX2", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX2", "DMIC7", "TX DMIC7"},

	{"TX DEC3 MUX", "MSM_DMIC", "TX DMIC MUX3"},
	{"TX DMIC MUX3", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX3", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX3", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX3", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX3", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX3", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX3", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX3", "DMIC7", "TX DMIC7"},

	{"TX DEC4 MUX", "MSM_DMIC", "TX DMIC MUX4"},
	{"TX DMIC MUX4", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX4", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX4", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX4", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX4", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX4", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX4", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX4", "DMIC7", "TX DMIC7"},

	{"TX DEC5 MUX", "MSM_DMIC", "TX DMIC MUX5"},
	{"TX DMIC MUX5", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX5", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX5", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX5", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX5", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX5", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX5", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX5", "DMIC7", "TX DMIC7"},

	{"TX DEC6 MUX", "MSM_DMIC", "TX DMIC MUX6"},
	{"TX DMIC MUX6", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX6", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX6", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX6", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX6", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX6", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX6", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX6", "DMIC7", "TX DMIC7"},

	{"TX DEC7 MUX", "MSM_DMIC", "TX DMIC MUX7"},
	{"TX DMIC MUX7", "DMIC0", "TX DMIC0"},
	{"TX DMIC MUX7", "DMIC1", "TX DMIC1"},
	{"TX DMIC MUX7", "DMIC2", "TX DMIC2"},
	{"TX DMIC MUX7", "DMIC3", "TX DMIC3"},
	{"TX DMIC MUX7", "DMIC4", "TX DMIC4"},
	{"TX DMIC MUX7", "DMIC5", "TX DMIC5"},
	{"TX DMIC MUX7", "DMIC6", "TX DMIC6"},
	{"TX DMIC MUX7", "DMIC7", "TX DMIC7"},
};

/* Controls and routes specific to LPASS <= v9.0.0 */
static const char * const smic_mux_text_v9[] = {
	"ZERO", "ADC0", "ADC1", "ADC2", "ADC3", "SWR_DMIC0",
	"SWR_DMIC1", "SWR_DMIC2", "SWR_DMIC3", "SWR_DMIC4",
	"SWR_DMIC5", "SWR_DMIC6", "SWR_DMIC7"
};

static SOC_ENUM_SINGLE_DECL(tx_smic0_enum_v9, CDC_TX_INP_MUX_ADC_MUX0_CFG0,
			0, smic_mux_text_v9);

static SOC_ENUM_SINGLE_DECL(tx_smic1_enum_v9, CDC_TX_INP_MUX_ADC_MUX1_CFG0,
			0, smic_mux_text_v9);

static SOC_ENUM_SINGLE_DECL(tx_smic2_enum_v9, CDC_TX_INP_MUX_ADC_MUX2_CFG0,
			0, smic_mux_text_v9);

static SOC_ENUM_SINGLE_DECL(tx_smic3_enum_v9, CDC_TX_INP_MUX_ADC_MUX3_CFG0,
			0, smic_mux_text_v9);

static SOC_ENUM_SINGLE_DECL(tx_smic4_enum_v9, CDC_TX_INP_MUX_ADC_MUX4_CFG0,
			0, smic_mux_text_v9);

static SOC_ENUM_SINGLE_DECL(tx_smic5_enum_v9, CDC_TX_INP_MUX_ADC_MUX5_CFG0,
			0, smic_mux_text_v9);

static SOC_ENUM_SINGLE_DECL(tx_smic6_enum_v9, CDC_TX_INP_MUX_ADC_MUX6_CFG0,
			0, smic_mux_text_v9);

static SOC_ENUM_SINGLE_DECL(tx_smic7_enum_v9, CDC_TX_INP_MUX_ADC_MUX7_CFG0,
			0, smic_mux_text_v9);

static const struct snd_kcontrol_new tx_smic0_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic0", tx_smic0_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic1_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic1", tx_smic1_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic2_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic2", tx_smic2_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic3_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic3", tx_smic3_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic4_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic4", tx_smic4_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic5_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic5", tx_smic5_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic6_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic6", tx_smic6_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic7_mux_v9 = SOC_DAPM_ENUM_EXT("tx_smic7", tx_smic7_enum_v9,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);

static const struct snd_soc_dapm_widget tx_macro_dapm_widgets_v9[] = {
	SND_SOC_DAPM_MUX("TX SMIC MUX0", SND_SOC_NOPM, 0, 0, &tx_smic0_mux_v9),
	SND_SOC_DAPM_MUX("TX SMIC MUX1", SND_SOC_NOPM, 0, 0, &tx_smic1_mux_v9),
	SND_SOC_DAPM_MUX("TX SMIC MUX2", SND_SOC_NOPM, 0, 0, &tx_smic2_mux_v9),
	SND_SOC_DAPM_MUX("TX SMIC MUX3", SND_SOC_NOPM, 0, 0, &tx_smic3_mux_v9),
	SND_SOC_DAPM_MUX("TX SMIC MUX4", SND_SOC_NOPM, 0, 0, &tx_smic4_mux_v9),
	SND_SOC_DAPM_MUX("TX SMIC MUX5", SND_SOC_NOPM, 0, 0, &tx_smic5_mux_v9),
	SND_SOC_DAPM_MUX("TX SMIC MUX6", SND_SOC_NOPM, 0, 0, &tx_smic6_mux_v9),
	SND_SOC_DAPM_MUX("TX SMIC MUX7", SND_SOC_NOPM, 0, 0, &tx_smic7_mux_v9),

	SND_SOC_DAPM_INPUT("TX SWR_ADC0"),
	SND_SOC_DAPM_INPUT("TX SWR_ADC1"),
	SND_SOC_DAPM_INPUT("TX SWR_ADC2"),
	SND_SOC_DAPM_INPUT("TX SWR_ADC3"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC0"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC1"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC2"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC3"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC4"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC5"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC6"),
	SND_SOC_DAPM_INPUT("TX SWR_DMIC7"),
};

static const struct snd_soc_dapm_route tx_audio_map_v9[] = {
	{"TX DEC0 MUX", "SWR_MIC", "TX SMIC MUX0"},
	{"TX SMIC MUX0", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX0", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX0", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX0", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX0", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX0", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX0", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX0", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX0", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX0", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX0", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX0", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX0", "SWR_DMIC7", "TX SWR_DMIC7"},

	{"TX DEC1 MUX", "SWR_MIC", "TX SMIC MUX1"},
	{"TX SMIC MUX1", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX1", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX1", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX1", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX1", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX1", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX1", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX1", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX1", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX1", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX1", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX1", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX1", "SWR_DMIC7", "TX SWR_DMIC7"},

	{"TX DEC2 MUX", "SWR_MIC", "TX SMIC MUX2"},
	{"TX SMIC MUX2", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX2", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX2", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX2", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX2", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX2", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX2", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX2", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX2", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX2", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX2", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX2", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX2", "SWR_DMIC7", "TX SWR_DMIC7"},

	{"TX DEC3 MUX", "SWR_MIC", "TX SMIC MUX3"},
	{"TX SMIC MUX3", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX3", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX3", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX3", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX3", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX3", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX3", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX3", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX3", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX3", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX3", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX3", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX3", "SWR_DMIC7", "TX SWR_DMIC7"},

	{"TX DEC4 MUX", "SWR_MIC", "TX SMIC MUX4"},
	{"TX SMIC MUX4", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX4", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX4", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX4", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX4", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX4", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX4", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX4", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX4", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX4", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX4", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX4", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX4", "SWR_DMIC7", "TX SWR_DMIC7"},

	{"TX DEC5 MUX", "SWR_MIC", "TX SMIC MUX5"},
	{"TX SMIC MUX5", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX5", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX5", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX5", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX5", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX5", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX5", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX5", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX5", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX5", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX5", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX5", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX5", "SWR_DMIC7", "TX SWR_DMIC7"},

	{"TX DEC6 MUX", "SWR_MIC", "TX SMIC MUX6"},
	{"TX SMIC MUX6", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX6", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX6", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX6", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX6", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX6", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX6", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX6", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX6", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX6", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX6", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX6", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX6", "SWR_DMIC7", "TX SWR_DMIC7"},

	{"TX DEC7 MUX", "SWR_MIC", "TX SMIC MUX7"},
	{"TX SMIC MUX7", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX7", "ADC0", "TX SWR_ADC0"},
	{"TX SMIC MUX7", "ADC1", "TX SWR_ADC1"},
	{"TX SMIC MUX7", "ADC2", "TX SWR_ADC2"},
	{"TX SMIC MUX7", "ADC3", "TX SWR_ADC3"},
	{"TX SMIC MUX7", "SWR_DMIC0", "TX SWR_DMIC0"},
	{"TX SMIC MUX7", "SWR_DMIC1", "TX SWR_DMIC1"},
	{"TX SMIC MUX7", "SWR_DMIC2", "TX SWR_DMIC2"},
	{"TX SMIC MUX7", "SWR_DMIC3", "TX SWR_DMIC3"},
	{"TX SMIC MUX7", "SWR_DMIC4", "TX SWR_DMIC4"},
	{"TX SMIC MUX7", "SWR_DMIC5", "TX SWR_DMIC5"},
	{"TX SMIC MUX7", "SWR_DMIC6", "TX SWR_DMIC6"},
	{"TX SMIC MUX7", "SWR_DMIC7", "TX SWR_DMIC7"},
};

/* Controls and routes specific to LPASS >= v9.2.0 */
static const char * const smic_mux_text_v9_2[] = {
	"ZERO", "SWR_MIC0", "SWR_MIC1", "SWR_MIC2", "SWR_MIC3",
	"SWR_MIC4", "SWR_MIC5", "SWR_MIC6", "SWR_MIC7",
	"SWR_MIC8", "SWR_MIC9", "SWR_MIC10", "SWR_MIC11"
};

static SOC_ENUM_SINGLE_DECL(tx_smic0_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX0_CFG0,
			0, smic_mux_text_v9_2);

static SOC_ENUM_SINGLE_DECL(tx_smic1_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX1_CFG0,
			0, smic_mux_text_v9_2);

static SOC_ENUM_SINGLE_DECL(tx_smic2_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX2_CFG0,
			0, smic_mux_text_v9_2);

static SOC_ENUM_SINGLE_DECL(tx_smic3_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX3_CFG0,
			0, smic_mux_text_v9_2);

static SOC_ENUM_SINGLE_DECL(tx_smic4_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX4_CFG0,
			0, smic_mux_text_v9_2);

static SOC_ENUM_SINGLE_DECL(tx_smic5_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX5_CFG0,
			0, smic_mux_text_v9_2);

static SOC_ENUM_SINGLE_DECL(tx_smic6_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX6_CFG0,
			0, smic_mux_text_v9_2);

static SOC_ENUM_SINGLE_DECL(tx_smic7_enum_v9_2, CDC_TX_INP_MUX_ADC_MUX7_CFG0,
			0, smic_mux_text_v9_2);

static const struct snd_kcontrol_new tx_smic0_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic0", tx_smic0_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic1_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic1", tx_smic1_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic2_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic2", tx_smic2_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic3_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic3", tx_smic3_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic4_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic4", tx_smic4_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic5_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic5", tx_smic5_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic6_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic6", tx_smic6_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);
static const struct snd_kcontrol_new tx_smic7_mux_v9_2 = SOC_DAPM_ENUM_EXT("tx_smic7", tx_smic7_enum_v9_2,
			snd_soc_dapm_get_enum_double, tx_macro_put_dec_enum);

static const struct snd_soc_dapm_widget tx_macro_dapm_widgets_v9_2[] = {
	SND_SOC_DAPM_MUX("TX SMIC MUX0", SND_SOC_NOPM, 0, 0, &tx_smic0_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX1", SND_SOC_NOPM, 0, 0, &tx_smic1_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX2", SND_SOC_NOPM, 0, 0, &tx_smic2_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX3", SND_SOC_NOPM, 0, 0, &tx_smic3_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX4", SND_SOC_NOPM, 0, 0, &tx_smic4_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX5", SND_SOC_NOPM, 0, 0, &tx_smic5_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX6", SND_SOC_NOPM, 0, 0, &tx_smic6_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX7", SND_SOC_NOPM, 0, 0, &tx_smic7_mux_v9_2),

	SND_SOC_DAPM_INPUT("TX SWR_INPUT0"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT1"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT2"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT3"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT4"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT5"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT6"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT7"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT8"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT9"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT10"),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT11"),
};

static const struct snd_soc_dapm_route tx_audio_map_v9_2[] = {
	{"TX DEC0 MUX", "SWR_MIC", "TX SMIC MUX0"},
	{"TX SMIC MUX0", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX0", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX0", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX0", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX0", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX0", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX0", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX0", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX0", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX0", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX0", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX0", "SWR_MIC10", "TX SWR_INPUT11"},
	{"TX SMIC MUX0", "SWR_MIC11", "TX SWR_INPUT10"},

	{"TX DEC1 MUX", "SWR_MIC", "TX SMIC MUX1"},
	{"TX SMIC MUX1", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX1", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX1", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX1", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX1", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX1", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX1", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX1", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX1", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX1", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX1", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX1", "SWR_MIC10", "TX SWR_INPUT10"},
	{"TX SMIC MUX1", "SWR_MIC11", "TX SWR_INPUT11"},

	{"TX DEC2 MUX", "SWR_MIC", "TX SMIC MUX2"},
	{"TX SMIC MUX2", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX2", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX2", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX2", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX2", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX2", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX2", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX2", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX2", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX2", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX2", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX2", "SWR_MIC10", "TX SWR_INPUT10"},
	{"TX SMIC MUX2", "SWR_MIC11", "TX SWR_INPUT11"},

	{"TX DEC3 MUX", "SWR_MIC", "TX SMIC MUX3"},
	{"TX SMIC MUX3", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX3", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX3", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX3", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX3", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX3", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX3", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX3", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX3", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX3", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX3", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX3", "SWR_MIC10", "TX SWR_INPUT10"},
	{"TX SMIC MUX3", "SWR_MIC11", "TX SWR_INPUT11"},

	{"TX DEC4 MUX", "SWR_MIC", "TX SMIC MUX4"},
	{"TX SMIC MUX4", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX4", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX4", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX4", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX4", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX4", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX4", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX4", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX4", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX4", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX4", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX4", "SWR_MIC10", "TX SWR_INPUT10"},
	{"TX SMIC MUX4", "SWR_MIC11", "TX SWR_INPUT11"},

	{"TX DEC5 MUX", "SWR_MIC", "TX SMIC MUX5"},
	{"TX SMIC MUX5", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX5", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX5", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX5", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX5", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX5", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX5", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX5", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX5", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX5", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX5", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX5", "SWR_MIC10", "TX SWR_INPUT10"},
	{"TX SMIC MUX5", "SWR_MIC11", "TX SWR_INPUT11"},

	{"TX DEC6 MUX", "SWR_MIC", "TX SMIC MUX6"},
	{"TX SMIC MUX6", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX6", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX6", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX6", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX6", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX6", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX6", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX6", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX6", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX6", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX6", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX6", "SWR_MIC10", "TX SWR_INPUT10"},
	{"TX SMIC MUX6", "SWR_MIC11", "TX SWR_INPUT11"},

	{"TX DEC7 MUX", "SWR_MIC", "TX SMIC MUX7"},
	{"TX SMIC MUX7", NULL, "TX_SWR_CLK"},
	{"TX SMIC MUX7", "SWR_MIC0", "TX SWR_INPUT0"},
	{"TX SMIC MUX7", "SWR_MIC1", "TX SWR_INPUT1"},
	{"TX SMIC MUX7", "SWR_MIC2", "TX SWR_INPUT2"},
	{"TX SMIC MUX7", "SWR_MIC3", "TX SWR_INPUT3"},
	{"TX SMIC MUX7", "SWR_MIC4", "TX SWR_INPUT4"},
	{"TX SMIC MUX7", "SWR_MIC5", "TX SWR_INPUT5"},
	{"TX SMIC MUX7", "SWR_MIC6", "TX SWR_INPUT6"},
	{"TX SMIC MUX7", "SWR_MIC7", "TX SWR_INPUT7"},
	{"TX SMIC MUX7", "SWR_MIC8", "TX SWR_INPUT8"},
	{"TX SMIC MUX7", "SWR_MIC9", "TX SWR_INPUT9"},
	{"TX SMIC MUX7", "SWR_MIC10", "TX SWR_INPUT10"},
	{"TX SMIC MUX7", "SWR_MIC11", "TX SWR_INPUT11"},
};

static const struct snd_kcontrol_new tx_macro_snd_controls[] = {
	SOC_SINGLE_S8_TLV("TX_DEC0 Volume",
			  CDC_TX0_TX_VOL_CTL,
			  -84, 40, digital_gain),
	SOC_SINGLE_S8_TLV("TX_DEC1 Volume",
			  CDC_TX1_TX_VOL_CTL,
			  -84, 40, digital_gain),
	SOC_SINGLE_S8_TLV("TX_DEC2 Volume",
			  CDC_TX2_TX_VOL_CTL,
			  -84, 40, digital_gain),
	SOC_SINGLE_S8_TLV("TX_DEC3 Volume",
			  CDC_TX3_TX_VOL_CTL,
			  -84, 40, digital_gain),
	SOC_SINGLE_S8_TLV("TX_DEC4 Volume",
			  CDC_TX4_TX_VOL_CTL,
			  -84, 40, digital_gain),
	SOC_SINGLE_S8_TLV("TX_DEC5 Volume",
			  CDC_TX5_TX_VOL_CTL,
			  -84, 40, digital_gain),
	SOC_SINGLE_S8_TLV("TX_DEC6 Volume",
			  CDC_TX6_TX_VOL_CTL,
			  -84, 40, digital_gain),
	SOC_SINGLE_S8_TLV("TX_DEC7 Volume",
			  CDC_TX7_TX_VOL_CTL,
			  -84, 40, digital_gain),

	SOC_ENUM_EXT("DEC0 MODE", dec_mode_mux_enum[0],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_ENUM_EXT("DEC1 MODE", dec_mode_mux_enum[1],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_ENUM_EXT("DEC2 MODE", dec_mode_mux_enum[2],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_ENUM_EXT("DEC3 MODE", dec_mode_mux_enum[3],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_ENUM_EXT("DEC4 MODE", dec_mode_mux_enum[4],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_ENUM_EXT("DEC5 MODE", dec_mode_mux_enum[5],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_ENUM_EXT("DEC6 MODE", dec_mode_mux_enum[6],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_ENUM_EXT("DEC7 MODE", dec_mode_mux_enum[7],
			tx_macro_dec_mode_get, tx_macro_dec_mode_put),

	SOC_SINGLE_EXT("DEC0_BCS Switch", SND_SOC_NOPM, 0, 1, 0,
		       tx_macro_get_bcs, tx_macro_set_bcs),
};

/* Bolero 2.0 shares the 12-source enum but has one SoundWire input. */
static const struct snd_soc_dapm_widget tx_bolero2_widgets[] = {
	SND_SOC_DAPM_MUX("TX SMIC MUX0", SND_SOC_NOPM, 0, 0, &tx_smic0_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX1", SND_SOC_NOPM, 0, 0, &tx_smic1_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX2", SND_SOC_NOPM, 0, 0, &tx_smic2_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX3", SND_SOC_NOPM, 0, 0, &tx_smic3_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX4", SND_SOC_NOPM, 0, 0, &tx_smic4_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX5", SND_SOC_NOPM, 0, 0, &tx_smic5_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX6", SND_SOC_NOPM, 0, 0, &tx_smic6_mux_v9_2),
	SND_SOC_DAPM_MUX("TX SMIC MUX7", SND_SOC_NOPM, 0, 0, &tx_smic7_mux_v9_2),
	SND_SOC_DAPM_INPUT("TX SWR_INPUT"),
};

static const struct snd_soc_dapm_route tx_bolero2_routes[] = {
	{ "TX DEC0 MUX", "SWR_MIC", "TX SMIC MUX0" },
	{ "TX SMIC MUX0", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX0", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX0", "SWR_MIC11", "TX SWR_INPUT" },
	{ "TX DEC1 MUX", "SWR_MIC", "TX SMIC MUX1" },
	{ "TX SMIC MUX1", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX1", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX1", "SWR_MIC11", "TX SWR_INPUT" },
	{ "TX DEC2 MUX", "SWR_MIC", "TX SMIC MUX2" },
	{ "TX SMIC MUX2", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX2", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX2", "SWR_MIC11", "TX SWR_INPUT" },
	{ "TX DEC3 MUX", "SWR_MIC", "TX SMIC MUX3" },
	{ "TX SMIC MUX3", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX3", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX3", "SWR_MIC11", "TX SWR_INPUT" },
	{ "TX DEC4 MUX", "SWR_MIC", "TX SMIC MUX4" },
	{ "TX SMIC MUX4", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX4", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX4", "SWR_MIC11", "TX SWR_INPUT" },
	{ "TX DEC5 MUX", "SWR_MIC", "TX SMIC MUX5" },
	{ "TX SMIC MUX5", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX5", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX5", "SWR_MIC11", "TX SWR_INPUT" },
	{ "TX DEC6 MUX", "SWR_MIC", "TX SMIC MUX6" },
	{ "TX SMIC MUX6", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX6", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX6", "SWR_MIC11", "TX SWR_INPUT" },
	{ "TX DEC7 MUX", "SWR_MIC", "TX SMIC MUX7" },
	{ "TX SMIC MUX7", NULL, "TX_SWR_CLK" },
	{ "TX SMIC MUX7", "SWR_MIC0", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC1", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC2", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC3", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC4", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC5", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC6", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC7", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC8", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC9", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC10", "TX SWR_INPUT" },
	{ "TX SMIC MUX7", "SWR_MIC11", "TX SWR_INPUT" },
};

static int tx_macro_component_extend(struct snd_soc_component *comp)
{
	struct snd_soc_dapm_context *dapm = snd_soc_component_to_dapm(comp);
	struct tx_macro *tx = snd_soc_component_get_drvdata(comp);
	int ret;

	if (tx->data->extra_widgets_num) {
		ret = snd_soc_dapm_new_controls(dapm, tx->data->extra_widgets,
						tx->data->extra_widgets_num);
		if (ret) {
			dev_err(tx->dev, "failed to add extra widgets: %d\n", ret);
			return ret;
		}
	}

	if (tx->data->extra_routes_num) {
		ret = snd_soc_dapm_add_routes(dapm, tx->data->extra_routes,
					      tx->data->extra_routes_num);
		if (ret) {
			dev_err(tx->dev, "failed to add extra routes: %d\n", ret);
			return ret;
		}
	}

	return 0;
}

static int tx_macro_component_probe(struct snd_soc_component *comp)
{
	struct tx_macro *tx = snd_soc_component_get_drvdata(comp);
	int i, ret;

	if (tx->mic.failed || tx->va_supply.failed || tx_macro_mclk_faulted(tx) ||
	    READ_ONCE(tx->dec_failed))
		return -EIO;

	tx->muted_dais = GENMASK(TX_MACRO_MAX_DAIS - 1, 0);

	ret = tx_macro_component_extend(comp);
	if (ret)
		return ret;

	snd_soc_component_init_regmap(comp, tx->regmap);

	for (i = 0; i < NUM_DECIMATORS; i++) {
		tx->tx_hpf_work[i].tx = tx;
		tx->tx_hpf_work[i].decimator = i;
		INIT_DELAYED_WORK(&tx->tx_hpf_work[i].dwork,
			tx_macro_tx_hpf_corner_freq_callback);
	}

	for (i = 0; i < NUM_DECIMATORS; i++) {
		tx->tx_mute_dwork[i].tx = tx;
		tx->tx_mute_dwork[i].decimator = i;
		tx->tx_mute_dwork[i].powered = false;
		tx->tx_mute_dwork[i].settling = false;
		INIT_DELAYED_WORK(&tx->tx_mute_dwork[i].dwork,
			  tx_macro_mute_update_callback);
	}
	tx->component = comp;

	snd_soc_component_update_bits(comp, CDC_TX0_TX_PATH_SEC7, 0x3F,
				      0x0A);
	/* Bolero 2.0 dividers are programmed only by the shared gate. */
	if (tx->bolero2) {
		tx_macro_capture_admit(tx);
		return 0;
	}
	/* Enable swr mic0 and mic1 clock */
	snd_soc_component_write(comp, CDC_TX_TOP_CSR_SWR_AMIC0_CTL,
				CDC_TX_SWR_MIC_CLK_DEFAULT);
	snd_soc_component_write(comp, CDC_TX_TOP_CSR_SWR_AMIC1_CTL,
				CDC_TX_SWR_MIC_CLK_DEFAULT);

	tx_macro_capture_admit(tx);
	return 0;
}

static void tx_macro_component_remove(struct snd_soc_component *comp)
{
	struct tx_macro *tx = snd_soc_component_get_drvdata(comp);
	int i, ret;

	tx_macro_capture_revoke(tx);
	/* ASoC flushes runtime work, not these private decimator works. */
	for (i = 0; i < NUM_DECIMATORS; i++) {
		cancel_delayed_work_sync(&tx->tx_hpf_work[i].dwork);
		cancel_delayed_work_sync(&tx->tx_mute_dwork[i].dwork);
	}
	tx_macro_mic_shutdown(tx);
	ret = tx_macro_va_supply_set(tx, false);
	if (ret && tx->bolero2)
		dev_err(tx->dev, "VA supply shutdown failed: %d\n", ret);
	/* Also unwind a DAPM vote left behind by a failed power-down event. */
	if (tx->dapm_mclk_held) {
		ret = pm_runtime_resume_and_get(tx->dev);
		if (ret >= 0) {
			ret = tx_macro_dapm_mclk_put(tx);
			pm_runtime_mark_last_busy(tx->dev);
			pm_runtime_put_autosuspend(tx->dev);
		}
		if (ret < 0) {
			mutex_lock(&tx->mclk_lock);
			tx->mclk_failed = true;
			mutex_unlock(&tx->mclk_lock);
			dev_err(tx->dev, "DAPM MCLK shutdown failed: %d\n", ret);
		}
	}
	tx->component = NULL;
}

/* CCF serializes these callbacks. Keep the macro's functional clocks alive
 * after an incomplete rollback: unprepare cannot propagate an error to CCF.
 */
static int tx_bolero2_swr_release(struct tx_macro *tx)
{
	int ret;

	/* Force the write even if a failed transaction updated regcache. */
	ret = regmap_write_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
				CDC_TX_SWR_CLK_EN_MASK | CDC_TX_SWR_RESET_MASK, 0);
	if (ret)
		return ret;
	if (tx->swr.core_held) {
		ret = tx_macro_mclk_enable(tx, false);
		if (ret)
			return ret;
		tx->swr.core_held = false;
	}
	if (tx->swr.mclk_held) {
		clk_disable_unprepare(tx->mclk);
		tx->swr.mclk_held = false;
	}
	return 0;
}

static int tx_bolero2_swr_enable(struct tx_macro *tx)
{
	int ret;

	/* CCF calls prepare only at zero prepare_count. No other prepared SWR
	 * consumer can be reset here. Retained mic/internal MCLK peers still vote.
	 */
	if (READ_ONCE(tx->swr.failed)) {
		if (!tx->swr.core_held && tx_macro_mclk_faulted(tx)) {
			ret = regmap_write_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
						CDC_TX_SWR_CLK_EN_MASK | CDC_TX_SWR_RESET_MASK, 0);
			if (ret)
				return ret;
			ret = tx_macro_mclk_recover(tx);
			if (ret)
				return ret;
		}
		ret = tx_bolero2_swr_release(tx);
		if (ret)
			return ret;
		WRITE_ONCE(tx->swr.failed, false);
	}
	if (tx_macro_mclk_faulted(tx))
		return -EIO;
	if (tx->swr.core_held)
		return 0;

	ret = clk_prepare_enable(tx->mclk);
	if (ret)
		return ret;
	tx->swr.mclk_held = true;

	ret = tx_macro_mclk_enable(tx, true);
	if (ret) {
		if (tx_macro_mclk_faulted(tx)) {
			WRITE_ONCE(tx->swr.failed, true);
		} else {
			clk_disable_unprepare(tx->mclk);
			tx->swr.mclk_held = false;
		}
		return ret;
	}
	tx->swr.core_held = true;

	/* Stock Bolero resets on the first actual SoundWire clock request. */
	if (tx->swr.reset_pending) {
		ret = regmap_write_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
					CDC_TX_SWR_RESET_MASK, CDC_TX_SWR_RESET_ENABLE);
		if (ret)
			goto rollback;
	}
	ret = regmap_write_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
				CDC_TX_SWR_CLK_EN_MASK, CDC_TX_SWR_CLK_ENABLE);
	if (ret)
		goto rollback;
	if (tx->swr.reset_pending) {
		ret = regmap_write_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
					CDC_TX_SWR_RESET_MASK, 0);
		if (ret)
			goto rollback;
	}
	tx->swr.reset_pending = false;
	return 0;

rollback:
	if (tx_bolero2_swr_release(tx))
		WRITE_ONCE(tx->swr.failed, true);
	return ret;
}

static void tx_bolero2_swr_disable(struct tx_macro *tx)
{
	int ret;

	if (!tx->swr.core_held)
		return;
	ret = tx_bolero2_swr_release(tx);
	if (ret) {
		WRITE_ONCE(tx->swr.failed, true);
		dev_err(tx->dev, "SoundWire clock release failed: %d\n", ret);
	}
}

static void tx_bolero2_swr_cleanup(struct tx_macro *tx)
{
	int ret = 0, err;

	/* Provider and card are gone. Retry incomplete shutdown while the
	 * retained functional clocks still allow register access.
	 */
	if (tx->swr.core_held) {
		ret = tx_bolero2_swr_release(tx);
	} else if (tx->swr.mclk_held && tx_macro_mclk_faulted(tx)) {
		/* A failed acquisition never created an internal MCLK vote. */
		ret = regmap_write_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_FS_CNT_CONTROL,
					CDC_TX_FS_CNT_EN_MASK, 0);
		err = regmap_write_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_MCLK_CONTROL,
					CDC_TX_MCLK_EN_MASK, 0);
		if (!ret)
			ret = err;
	}
	if (ret)
		dev_err(tx->dev, "Final SoundWire clock teardown failed: %d\n", ret);
	/* A terminal device removal cannot retain an unowned CCF reference. */
	if (tx->swr.mclk_held) {
		clk_disable_unprepare(tx->mclk);
		tx->swr.mclk_held = false;
	}
}

static int swclk_gate_enable(struct clk_hw *hw)
{
	struct tx_macro *tx = to_tx_macro(hw);
	struct regmap *regmap = tx->regmap;
	int ret;

	if (tx->bolero2)
		return tx_bolero2_swr_enable(tx);

	ret = clk_prepare_enable(tx->mclk);
	if (ret) {
		dev_err(tx->dev, "failed to enable mclk\n");
		return ret;
	}

	ret = tx_macro_mclk_enable(tx, true);
	if (ret)
		goto err_mclk;

	ret = regmap_write_bits(regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
				CDC_TX_SWR_CLK_EN_MASK, CDC_TX_SWR_CLK_ENABLE);
	if (ret) {
		if (tx_macro_mclk_enable(tx, false))
			dev_err(tx->dev, "failed to unwind internal MCLK\n");
		goto err_mclk;
	}
	return 0;
err_mclk:
	clk_disable_unprepare(tx->mclk);
	return ret;
}

static void swclk_gate_disable(struct clk_hw *hw)
{
	struct tx_macro *tx = to_tx_macro(hw);
	struct regmap *regmap = tx->regmap;

	if (tx->bolero2) {
		tx_bolero2_swr_disable(tx);
		return;
	}

	regmap_update_bits(regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
			   CDC_TX_SWR_CLK_EN_MASK, 0x0);

	if (tx_macro_mclk_enable(tx, false))
		dev_err(tx->dev, "failed to disable internal MCLK\n");
	clk_disable_unprepare(tx->mclk);
}

static int swclk_gate_is_enabled(struct clk_hw *hw)
{
	struct tx_macro *tx = to_tx_macro(hw);
	int ret, val;

	ret = regmap_read(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL, &val);
	if (ret)
		return ret;
	ret = val & BIT(0);

	return ret;
}

static unsigned long swclk_recalc_rate(struct clk_hw *hw,
				       unsigned long parent_rate)
{
	return parent_rate / 2;
}

static const struct clk_ops swclk_gate_ops = {
	.prepare = swclk_gate_enable,
	.unprepare = swclk_gate_disable,
	.is_enabled = swclk_gate_is_enabled,
	.recalc_rate = swclk_recalc_rate,

};

static int tx_macro_register_mclk_output(struct tx_macro *tx)
{
	struct device *dev = tx->dev;
	const char *parent_clk_name = NULL;
	const char *clk_name = "lpass-tx-mclk";
	struct clk_hw *hw;
	struct clk_init_data init;
	int ret;

	if (tx->npl)
		parent_clk_name = __clk_get_name(tx->npl);
	else
		parent_clk_name = __clk_get_name(tx->mclk);

	init.name = clk_name;
	init.ops = &swclk_gate_ops;
	init.flags = 0;
	init.parent_names = &parent_clk_name;
	init.num_parents = 1;
	tx->hw.init = &init;
	hw = &tx->hw;
	ret = devm_clk_hw_register(dev, hw);
	if (ret)
		return ret;

	return devm_of_clk_add_hw_provider(dev, of_clk_hw_simple_get, hw);
}

static void tx_macro_capture_state_free(struct kref *ref)
{
	struct tx_capture_state *state = container_of(ref, struct tx_capture_state, ref);

	kfree(state);
}

/* The caller holds the card DAPM mutex. Never save a widget in an owner. */
static struct snd_soc_dapm_widget *tx_macro_capture_widget(struct tx_macro *tx, unsigned int dec)
{
	struct snd_soc_dapm_widget *w;
	struct snd_soc_dapm_context *dapm = snd_soc_component_to_dapm(tx->component);

	for_each_card_widgets(tx->component->card, w) {
		if (w->dapm == dapm && w->event == tx_macro_enable_dec && w->shift == dec)
			return w;
	}
	return NULL;
}

static int tx_macro_capture_pin_restore(struct tx_macro *tx, unsigned int dec,
					struct snd_soc_dapm_widget *w)
{
	struct snd_soc_dapm_context *dapm = w->dapm;
	int ret;

	if (tx->capture_force[dec])
		return snd_soc_dapm_force_enable_pin_unlocked(dapm, w->name);
	/* Clear force without leaving a normally connected internal MUX off. */
	ret = snd_soc_dapm_disable_pin_unlocked(dapm, w->name);
	if (ret || !tx->capture_connected[dec])
		return ret;
	return snd_soc_dapm_enable_pin_unlocked(dapm, w->name);
}

static int tx_macro_capture_check(struct tx_macro *tx, unsigned long dec, bool *swr)
{
	struct snd_soc_dapm_widget *w;
	unsigned int source, selector, ctl, cfg, i, dai;
	bool unmuted;
	int ret;

	lockdep_assert_held(&tx->mute_lock);
	if (tx->capture_mutators)
		return -EBUSY;
	if (tx->capture_users == UINT_MAX)
		return -EOVERFLOW;
	if (!tx->dapm_mclk_held || tx->dapm_mclk_release_pending ||
	    tx_macro_mclk_faulted(tx) ||
	    READ_ONCE(tx->swr.failed) || READ_ONCE(tx->dec_failed))
		return -EIO;
	*swr = false;
	for_each_set_bit(i, &dec, NUM_DECIMATORS) {
		if (tx->capture_refs[i] == UINT_MAX || tx->capture_unmuted[i] == UINT_MAX)
			return -EOVERFLOW;
		w = tx_macro_capture_widget(tx, i);
		if (!w || !w->power || !w->connected || !tx->tx_mute_dwork[i].powered)
			return -ENODATA;
		unmuted = false;
		for (dai = 0; dai < TX_MACRO_MAX_DAIS; dai++)
			if (test_bit(i, &tx->active_ch_mask[dai]) &&
			    !test_bit(dai, &tx->muted_dais))
				unmuted = true;
		if (!unmuted)
			return -EAGAIN;
		ret = regmap_read_bypassed(tx->regmap, CDC_TXn_TX_PATH_CTL(i), &ctl);
		if (ret)
			return ret;
		ret = regmap_read_bypassed(tx->regmap, CDC_TXn_TX_PATH_CFG0(i), &cfg);
		if (ret)
			return ret;
		if (!(ctl & CDC_TXn_CLK_EN_MASK) ||
		    ((cfg & CDC_TXn_ADC_MODE_MASK) >> 1) != tx->dec_mode[i])
			return -EIO;
		ret = regmap_read_bypassed(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG1(i), &source);
		if (ret)
			return ret;
		ret = regmap_read_bypassed(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG0(i), &selector);
		if (ret)
			return ret;
		if ((source & 3) == SWR_MIC) {
			selector &= CDC_TX_MACRO_SWR_MIC_MUX_SEL_MASK;
			if (!selector || selector > 12)
				return -EINVAL;
			mutex_lock(&tx->mic.lock);
			ret = tx->mic.failed || !test_bit(i, &tx->mic.active) ? -EIO : 0;
			mutex_unlock(&tx->mic.lock);
			if (ret)
				return ret;
			*swr = true;
		} else if ((source & 3) == MSM_DMIC) {
			selector = (selector >> 4) & 0xf;
			if (!selector || selector > 8)
				return -EINVAL;
			mutex_lock(&tx->dmic.lock);
			ret = !tx->dmic.ops || !tx->dmic.powered || !tx->dmic.mclk_held ?
				-ENODEV : 0;
			mutex_unlock(&tx->dmic.lock);
			if (ret)
				return ret;
		} else {
			return -EOPNOTSUPP;
		}
		if (tx->bcs_enable && !test_bit(i, &tx->bcs_active))
			return -EIO;
	}
	if (*swr && (!READ_ONCE(tx->swr.core_held) || !READ_ONCE(tx->swr.mclk_held)))
		return -EIO;
	return 0;
}

int lpass_tx_macro_capture_hold(struct snd_soc_component *component, unsigned long dec,
				struct lpass_tx_capture_owner **owner)
{
	struct lpass_tx_capture_owner *hold;
	struct tx_capture_state *state;
	struct snd_soc_dapm_context *dapm;
	struct snd_soc_dapm_widget *w;
	struct tx_macro *tx;
	unsigned long forced = 0;
	unsigned int i;
	bool swr;
	int ret;

	if (IS_ERR_OR_NULL(component) || component->driver != &tx_macro_component_drv ||
	    !owner || !dec || dec & ~GENMASK(NUM_DECIMATORS - 1, 0))
		return -EINVAL;
	if (*owner)
		return -EBUSY;
	tx = snd_soc_component_get_drvdata(component);
	if (!tx || !tx->bolero2 || !tx->capture_state)
		return -ENODEV;
	state = tx->capture_state;
	hold = kzalloc_obj(*hold, GFP_KERNEL);
	if (!hold)
		return -ENOMEM;
	if (!try_module_get(THIS_MODULE)) {
		kfree(hold);
		return -ENODEV;
	}
	mutex_lock(&state->lock);
	if (state->tx != tx || tx->component != component) {
		ret = -ENODEV;
		goto unlock;
	}
	ret = pm_runtime_resume_and_get(tx->dev);
	if (ret < 0)
		goto unlock;
	dapm = snd_soc_component_to_dapm(component);
	snd_soc_dapm_mutex_lock(dapm);
	mutex_lock(&tx->mute_lock);
	ret = tx_macro_capture_check(tx, dec, &swr);
	if (ret) {
		mutex_unlock(&tx->mute_lock);
		goto put_pm;
	}
	for_each_set_bit(i, &dec, NUM_DECIMATORS) {
		w = tx_macro_capture_widget(tx, i);
		if (!tx->capture_refs[i]) {
			tx->capture_force[i] = w->force;
			tx->capture_connected[i] = w->connected;
		}
		tx->capture_refs[i]++;
		tx->capture_unmuted[i]++;
	}
	tx->capture_users++;
	mutex_unlock(&tx->mute_lock);
	/* Ordinary context, never the output clock's own prepare callback. */
	if (swr) {
		hold->swr_clk = clk_hw_get_clk(&tx->hw, "capture");
		if (IS_ERR(hold->swr_clk)) {
			ret = PTR_ERR(hold->swr_clk);
			hold->swr_clk = NULL;
			goto rollback;
		}
		ret = clk_prepare_enable(hold->swr_clk);
		if (ret)
			goto rollback;
		hold->swr_prepared = true;
	}
	for_each_set_bit(i, &dec, NUM_DECIMATORS) {
		w = tx_macro_capture_widget(tx, i);
		ret = snd_soc_dapm_force_enable_pin_unlocked(dapm, w->name);
		if (ret)
			goto rollback;
		if (tx->capture_refs[i] == 1)
			set_bit(i, &forced);
	}
	/* Every adopted widget and its supplies are already powered. No PMU is
	 * needed here; the next graph sync observes the independent force demand.
	 */
	hold->state = state;
	hold->dev = get_device(tx->dev);
	hold->dec = dec;
	hold->unmuted = dec;
	hold->pm_held = true;
	kref_get(&state->ref);
	list_add_tail(&hold->node, &state->owners);
	*owner = hold;
	snd_soc_dapm_mutex_unlock(dapm);
	mutex_unlock(&state->lock);
	return 0;

rollback:
	for_each_set_bit(i, &forced, NUM_DECIMATORS)
		tx_macro_capture_pin_restore(tx, i, tx_macro_capture_widget(tx, i));
	if (hold->swr_prepared)
		clk_disable_unprepare(hold->swr_clk);
	clk_put(hold->swr_clk);
	mutex_lock(&tx->mute_lock);
	for_each_set_bit(i, &dec, NUM_DECIMATORS) {
		int mute_ret;

		tx->capture_refs[i]--;
		tx->capture_unmuted[i]--;
		/* DAI mute can change while CCF/pin acquisition is in flight. */
		mute_ret = tx_macro_apply_mute(tx, i);
		if (mute_ret)
			dev_err(tx->dev, "TX%u capture rollback mute unconfirmed: %d\n",
				i, mute_ret);
	}
	tx->capture_users--;
	mutex_unlock(&tx->mute_lock);
put_pm:
	snd_soc_dapm_mutex_unlock(dapm);
	pm_runtime_mark_last_busy(tx->dev);
	pm_runtime_put_autosuspend(tx->dev);
unlock:
	mutex_unlock(&state->lock);
	module_put(THIS_MODULE);
	kfree(hold);
	return ret;
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_capture_hold);

int lpass_tx_macro_capture_snapshot(struct lpass_tx_capture_owner *owner,
				    struct lpass_tx_capture_info *info)
{
	struct lpass_tx_capture_info result = {};
	struct tx_capture_state *state;
	struct tx_macro *tx;
	unsigned int source, selector, ctl, cfg, i;
	int ret;

	if (!owner || !info)
		return -EINVAL;
	state = owner->state;
	guard(mutex)(&state->lock);
	tx = state->tx;
	if (owner->revoked || !tx)
		return -ENODEV;
	guard(mutex)(&tx->mute_lock);
	if (!owner->dec || owner->unmuted != owner->dec || !owner->pm_held)
		return -EPIPE;
	if (tx->capture_mutators)
		return -EBUSY;
	if (READ_ONCE(tx->dec_failed) & owner->dec)
		return -EIO;
	for_each_set_bit(i, &owner->dec, NUM_DECIMATORS) {
		if (!tx->capture_refs[i])
			return -EPIPE;
		ret = regmap_read_bypassed(tx->regmap, CDC_TXn_TX_PATH_CTL(i), &ctl);
		if (ret)
			return ret;
		ret = regmap_read_bypassed(tx->regmap, CDC_TXn_TX_PATH_CFG0(i), &cfg);
		if (ret)
			return ret;
		if (!(ctl & CDC_TXn_CLK_EN_MASK) ||
		    ((cfg & CDC_TXn_ADC_MODE_MASK) >> 1) != tx->dec_mode[i])
			return -EIO;
		ret = regmap_read_bypassed(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG1(i), &source);
		if (ret)
			return ret;
		ret = regmap_read_bypassed(tx->regmap, CDC_TX_INP_MUX_ADC_MUXn_CFG0(i), &selector);
		if (ret)
			return ret;
		source &= 3;
		if (source == SWR_MIC)
			selector &= CDC_TX_MACRO_SWR_MIC_MUX_SEL_MASK;
		else if (source == MSM_DMIC)
			selector = (selector >> 4) & 0xf;
		else
			return -EOPNOTSUPP;
		if (!selector || selector > (source == SWR_MIC ? 12 : 8))
			return -EINVAL;
		result.source[i] = source;
		result.input[i] = selector;
		result.mode[i] = tx->dec_mode[i];
		result.rate_code[i] = ctl & CDC_TXn_PCM_RATE_MASK;
	}
	result.dec = owner->dec;
	*info = result;
	return 0;
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_capture_snapshot);

int lpass_tx_macro_capture_mute(struct lpass_tx_capture_owner *owner, bool mute)
{
	struct tx_capture_state *state;
	struct tx_macro *tx;
	unsigned int i;
	int ret = 0;

	if (!owner)
		return -EINVAL;
	state = owner->state;
	mutex_lock(&state->lock);
	tx = state->tx;
	if (owner->revoked || !tx) {
		ret = -ENODEV;
		goto unlock;
	}
	if (!owner->dec) {
		ret = -ENODATA;
		goto unlock;
	}
	mutex_lock(&tx->mute_lock);
	if (READ_ONCE(tx->dec_failed) & owner->dec) {
		ret = -EIO;
		goto put_mute;
	}
	for_each_set_bit(i, &owner->dec, NUM_DECIMATORS) {
		if (test_bit(i, &owner->unmuted) != mute)
			continue;
		if (mute)
			tx->capture_unmuted[i]--;
		else
			tx->capture_unmuted[i]++;
		ret = tx_macro_apply_mute(tx, i);
		if (ret) {
			if (mute)
				tx->capture_unmuted[i]++;
			else
				tx->capture_unmuted[i]--;
			break;
		}
		if (mute)
			clear_bit(i, &owner->unmuted);
		else
			set_bit(i, &owner->unmuted);
	}
	/* Each successful DEC is committed independently for precise retry. */
put_mute:
	mutex_unlock(&tx->mute_lock);
unlock:
	mutex_unlock(&state->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_capture_mute);

/* Drop one pin, preserving latest DAPM stream intent rather than old power. */
static int tx_macro_capture_drop_dec(struct tx_macro *tx,
				     struct lpass_tx_capture_owner *hold, unsigned int dec)
{
	struct snd_soc_dapm_widget *w = tx_macro_capture_widget(tx, dec);
	int ret;

	if (!w)
		return -ENODEV;
	if (tx->capture_refs[dec] == 1) {
		ret = tx_macro_capture_pin_restore(tx, dec, w);
		if (ret)
			return ret;
		ret = snd_soc_dapm_sync_unlocked(w->dapm);
		/* DAPM logs widget errors but does not return them from sync. */
		if (!w->power && test_bit(dec, &tx->dec_failed)) {
			int stop = tx_macro_dec_stop(tx, dec);

			if (!stop)
				clear_bit(dec, &tx->dec_failed);
			if (!ret)
				ret = stop;
		}
		if (!ret && test_bit(dec, &tx->dec_failed))
			ret = -EIO;
		if (ret)
			goto restore;
	}
	mutex_lock(&tx->mute_lock);
	if (WARN_ON(!tx->capture_refs[dec])) {
		ret = -EINVAL;
		goto put_mute;
	}
	tx->capture_refs[dec]--;
	if (test_bit(dec, &hold->unmuted))
		tx->capture_unmuted[dec]--;
	ret = tx_macro_apply_mute(tx, dec);
	if (ret) {
		tx->capture_refs[dec]++;
		if (test_bit(dec, &hold->unmuted))
			tx->capture_unmuted[dec]++;
	}
put_mute:
	mutex_unlock(&tx->mute_lock);
	if (!ret) {
		clear_bit(dec, &hold->dec);
		clear_bit(dec, &hold->unmuted);
		return 0;
	}
restore:
	/* Keep the failed obligation. Do not restart a failed stop in this call. */
	snd_soc_dapm_force_enable_pin_unlocked(w->dapm, w->name);
	return ret;
}

int lpass_tx_macro_capture_release(struct lpass_tx_capture_owner **owner)
{
	struct lpass_tx_capture_owner *hold;
	struct tx_capture_state *state;
	struct snd_soc_dapm_context *dapm;
	struct tx_macro *tx;
	unsigned int i;
	bool retry_mclk;
	int ret;

	if (!owner)
		return -EINVAL;
	hold = *owner;
	if (!hold)
		return 0;
	state = hold->state;
	mutex_lock(&state->lock);
	if (hold->revoked)
		goto free;
	tx = state->tx;
	dapm = snd_soc_component_to_dapm(tx->component);
	snd_soc_dapm_mutex_lock(dapm);
	retry_mclk = tx->dapm_mclk_release_pending;
	for_each_set_bit(i, &hold->dec, NUM_DECIMATORS) {
		ret = tx_macro_capture_drop_dec(tx, hold, i);
		if (ret)
			goto put_dapm;
	}
	if (tx->dapm_mclk_release_pending) {
		/* DAPM logs POST_PMD errors. Keep this owner for a later retry. */
		ret = retry_mclk ? tx_macro_dapm_mclk_put(tx) : -EIO;
		if (ret)
			goto put_dapm;
	}
	snd_soc_dapm_mutex_unlock(dapm);
	if (hold->swr_clk) {
		if (!hold->swr_prepared && READ_ONCE(tx->swr.failed)) {
			ret = clk_prepare_enable(hold->swr_clk);
			if (ret)
				goto unlock;
			hold->swr_prepared = true;
		}
		if (hold->swr_prepared) {
			clk_disable_unprepare(hold->swr_clk);
			hold->swr_prepared = false;
		}
		if (READ_ONCE(tx->swr.failed)) {
			ret = -EIO;
			goto unlock;
		}
		clk_put(hold->swr_clk);
		hold->swr_clk = NULL;
	}
	mutex_lock(&tx->mute_lock);
	tx->capture_users--;
	mutex_unlock(&tx->mute_lock);
	list_del(&hold->node);
	pm_runtime_mark_last_busy(hold->dev);
	pm_runtime_put_autosuspend(hold->dev);
	hold->pm_held = false;
free:
	mutex_unlock(&state->lock);
	*owner = NULL;
	put_device(hold->dev);
	kref_put(&state->ref, tx_macro_capture_state_free);
	kfree(hold);
	module_put(THIS_MODULE);
	return 0;
put_dapm:
	snd_soc_dapm_mutex_unlock(dapm);
unlock:
	mutex_unlock(&state->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(lpass_tx_macro_capture_release);

/* Revoke before VA callbacks, component, clock provider or regmap disappear. */
static void tx_macro_capture_revoke(struct tx_macro *tx)
{
	struct tx_capture_state *state = tx->capture_state;
	struct lpass_tx_capture_owner *hold, *next;
	unsigned long dec = 0;
	unsigned int i;
	int ret;

	if (!state)
		return;
	mutex_lock(&state->lock);
	state->tx = NULL;
	list_for_each_entry(hold, &state->owners, node)
		dec |= hold->dec;
	for_each_set_bit(i, &dec, NUM_DECIMATORS) {
		cancel_delayed_work_sync(&tx->tx_hpf_work[i].dwork);
		cancel_delayed_work_sync(&tx->tx_mute_dwork[i].dwork);
	}
	mutex_lock(&tx->mute_lock);
	list_for_each_entry(hold, &state->owners, node) {
		for_each_set_bit(i, &hold->dec, NUM_DECIMATORS) {
			tx->capture_refs[i]--;
			if (test_bit(i, &hold->unmuted))
				tx->capture_unmuted[i]--;
		}
		tx->capture_users--;
	}
	mutex_unlock(&tx->mute_lock);
	for_each_set_bit(i, &dec, NUM_DECIMATORS) {
		ret = tx_macro_dec_stop(tx, i);
		if (ret) {
			set_bit(i, &tx->dec_failed);
			dev_err(tx->dev, "TX%u capture revoke stop unconfirmed: %d\n", i, ret);
		} else {
			clear_bit(i, &tx->dec_failed);
		}
	}
	list_for_each_entry_safe(hold, next, &state->owners, node) {
		if (hold->swr_prepared) {
			clk_disable_unprepare(hold->swr_clk);
			hold->swr_prepared = false;
		}
		clk_put(hold->swr_clk);
		hold->swr_clk = NULL;
		if (hold->pm_held) {
			pm_runtime_put_noidle(hold->dev);
			hold->pm_held = false;
		}
		hold->revoked = true;
		list_del(&hold->node);
	}
	mutex_unlock(&state->lock);
}

static void tx_macro_capture_state_cleanup(void *data)
{
	struct tx_macro *tx = data;

	tx_macro_capture_revoke(tx);
	kref_put(&tx->capture_state->ref, tx_macro_capture_state_free);
}

static int tx_macro_capture_state_init(struct tx_macro *tx)
{
	struct tx_capture_state *state;

	state = kzalloc_obj(*state, GFP_KERNEL);
	if (!state)
		return -ENOMEM;
	kref_init(&state->ref);
	mutex_init(&state->lock);
	INIT_LIST_HEAD(&state->owners);
	tx->capture_state = state;
	return devm_add_action_or_reset(tx->dev, tx_macro_capture_state_cleanup, tx);
}

static const struct snd_soc_component_driver tx_macro_component_drv = {
	.name = "TX-MACRO",
	.probe_order = SND_SOC_COMP_ORDER_FIRST,
	.remove_order = SND_SOC_COMP_ORDER_LAST,
	.probe = tx_macro_component_probe,
	.remove = tx_macro_component_remove,
	.controls = tx_macro_snd_controls,
	.num_controls = ARRAY_SIZE(tx_macro_snd_controls),
	.dapm_widgets = tx_macro_dapm_widgets,
	.num_dapm_widgets = ARRAY_SIZE(tx_macro_dapm_widgets),
	.dapm_routes = tx_audio_map,
	.num_dapm_routes = ARRAY_SIZE(tx_audio_map),
};

static int tx_macro_disable_clocks(struct device *dev)
{
	struct tx_macro *tx = dev_get_drvdata(dev);

	regcache_cache_only(tx->regmap, true);
	regcache_mark_dirty(tx->regmap);

	clk_disable_unprepare(tx->fsgen);
	clk_disable_unprepare(tx->npl);
	clk_disable_unprepare(tx->mclk);
	if (tx->runtime_votes)
		lpass_macro_unvote(tx->macro, tx->dcodec);

	return 0;
}

static int tx_macro_runtime_suspend(struct device *dev)
{
	struct tx_macro *tx = dev_get_drvdata(dev);

	if (READ_ONCE(tx->swr.failed) || READ_ONCE(tx->dec_failed) ||
	    READ_ONCE(tx->dapm_mclk_release_pending) || tx_macro_mclk_faulted(tx))
		return -EBUSY;
	return tx_macro_disable_clocks(dev);
}

static void tx_macro_cleanup(void *data)
{
	struct tx_macro *tx = data;
	struct device *dev = tx->dev;

	pm_runtime_disable(dev);
	/* The card and clock provider have gone. A failed final mic cleanup
	 * retains one usage reference until this unconditional power teardown.
	 */
	if (tx->mic.powered) {
		pm_runtime_put_noidle(dev);
		tx->mic.powered = false;
	}
	if (tx->va_supply.powered) {
		pm_runtime_put_noidle(dev);
		tx->va_supply.powered = false;
	}
	if (tx->dmic.powered) {
		dev_err(dev, "native DMIC stop unconfirmed at terminal teardown\n");
		pm_runtime_put_noidle(dev);
		pm_runtime_put_noidle(tx->dmic.va_dev);
		tx->dmic.powered = false;
	}
	put_device(tx->dmic.va_dev);
	tx->dmic.va_dev = NULL;
	pm_runtime_dont_use_autosuspend(dev);
	tx_bolero2_swr_cleanup(tx);
	if (!pm_runtime_status_suspended(dev))
		tx_macro_disable_clocks(dev);
	pm_runtime_set_suspended(dev);

	if (!tx->runtime_votes)
		lpass_macro_unvote(tx->macro, tx->dcodec);
	lpass_macro_pds_exit(tx->pds);
}

static int tx_macro_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct tx_macro *tx;
	void __iomem *base;
	u32 sample_rate;
	static const unsigned int dmic_divisors[] = { 2, 3, 4, 6, 8, 16 };
	unsigned int i;
	int ret, reg;

	tx = devm_kzalloc(dev, sizeof(*tx), GFP_KERNEL);
	if (!tx)
		return -ENOMEM;

	mutex_init(&tx->mclk_lock);
	/* State cleanup can run before any card component has probed. */
	mutex_init(&tx->mute_lock);
	mutex_init(&tx->mic.lock);
	mutex_init(&tx->va_supply.lock);
	mutex_init(&tx->dmic.lock);
	tx->data = device_get_match_data(dev);
	tx->bolero2 = tx->data->bolero2;
	tx->swr.reset_pending = tx->bolero2;
	if (tx->bolero2) {
		ret = of_property_read_u32(np, "qcom,dmic-sample-rate", &sample_rate);
		if (ret)
			return dev_err_probe(dev, ret, "native DMIC sample rate missing\n");
		for (i = 0; i < ARRAY_SIZE(dmic_divisors); i++)
			if (sample_rate && 9600000 % sample_rate == 0 &&
			    9600000 / sample_rate == dmic_divisors[i])
				break;
		if (i == ARRAY_SIZE(dmic_divisors))
			return dev_err_probe(dev, -EINVAL, "invalid native DMIC sample rate\n");
		tx->dmic_clk_div = i;
	}

	tx->macro = devm_clk_get_optional(dev, "macro");
	if (IS_ERR(tx->macro))
		return dev_err_probe(dev, PTR_ERR(tx->macro), "unable to get macro clock\n");

	tx->dcodec = devm_clk_get_optional(dev, "dcodec");
	if (IS_ERR(tx->dcodec))
		return dev_err_probe(dev, PTR_ERR(tx->dcodec), "unable to get dcodec clock\n");

	tx->mclk = devm_clk_get(dev, "mclk");
	if (IS_ERR(tx->mclk))
		return dev_err_probe(dev, PTR_ERR(tx->mclk), "unable to get mclk clock\n");

	if (tx->data->flags & LPASS_MACRO_FLAG_HAS_NPL_CLOCK) {
		tx->npl = devm_clk_get(dev, "npl");
		if (IS_ERR(tx->npl))
			return dev_err_probe(dev, PTR_ERR(tx->npl), "unable to get npl clock\n");
	}

	tx->fsgen = devm_clk_get(dev, "fsgen");
	if (IS_ERR(tx->fsgen))
		return dev_err_probe(dev, PTR_ERR(tx->fsgen), "unable to get fsgen clock\n");

	tx->pds = lpass_macro_pds_init(dev);
	if (IS_ERR(tx->pds))
		return PTR_ERR(tx->pds);

	base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(base)) {
		ret = PTR_ERR(base);
		goto err;
	}

	/* Update defaults for lpass sc7280 */
	if (of_device_is_compatible(np, "qcom,sc7280-lpass-tx-macro")) {
		for (reg = 0; reg < ARRAY_SIZE(tx_defaults); reg++) {
			switch (tx_defaults[reg].reg) {
			case CDC_TX_TOP_CSR_SWR_AMIC0_CTL:
			case CDC_TX_TOP_CSR_SWR_AMIC1_CTL:
				tx_defaults[reg].def = 0x0E;
				break;
			default:
				break;
			}
		}
	}

	tx->regmap = devm_regmap_init_mmio(dev, base, &tx_regmap_config);
	if (IS_ERR(tx->regmap)) {
		ret = PTR_ERR(tx->regmap);
		goto err;
	}

	dev_set_drvdata(dev, tx);

	tx->dev = dev;

	/* set MCLK and NPL rates */
	ret = clk_set_rate(tx->mclk, MCLK_FREQ);
	if (ret)
		goto err;
	ret = clk_set_rate(tx->npl, MCLK_FREQ);
	if (ret)
		goto err;

	tx->runtime_votes = tx->bolero2 && of_machine_is_compatible("oplus,sm8350");
	ret = lpass_macro_vote(tx->macro, tx->dcodec);
	if (ret)
		goto err;

	ret = clk_prepare_enable(tx->mclk);
	if (ret)
		goto err_mclk;

	ret = clk_prepare_enable(tx->npl);
	if (ret)
		goto err_npl;

	ret = clk_prepare_enable(tx->fsgen);
	if (ret)
		goto err_fsgen;


	if (!tx->bolero2) {
		/* reset soundwire block */
		if (tx->data->flags & LPASS_MACRO_FLAG_RESET_SWR)
			regmap_update_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
					   CDC_TX_SWR_RESET_MASK, CDC_TX_SWR_RESET_ENABLE);

		regmap_update_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
				   CDC_TX_SWR_CLK_EN_MASK,
				   CDC_TX_SWR_CLK_ENABLE);

		if (tx->data->flags & LPASS_MACRO_FLAG_RESET_SWR)
			regmap_update_bits(tx->regmap, CDC_TX_CLK_RST_CTRL_SWR_CONTROL,
					   CDC_TX_SWR_RESET_MASK, 0x0);
	}

	ret = pm_runtime_set_active(dev);
	if (ret)
		goto err_clkout;

	pm_runtime_set_autosuspend_delay(dev, 3000);
	pm_runtime_use_autosuspend(dev);
	/* Keep the hardware powered until all interfaces are published. */
	pm_runtime_get_noresume(dev);
	pm_runtime_enable(dev);

	/* Release the component and clock provider before powering down. */
	ret = devm_add_action_or_reset(dev, tx_macro_cleanup, tx);
	if (ret)
		goto err_probe_pm;

	ret = tx_macro_register_mclk_output(tx);
	if (ret)
		goto err_probe_pm;

	ret = tx_macro_capture_state_init(tx);
	if (ret)
		goto err_probe_pm;

	ret = devm_snd_soc_register_component(dev, &tx_macro_component_drv,
					    tx_macro_dai,
					    ARRAY_SIZE(tx_macro_dai));
	if (ret)
		goto err_probe_pm;

	pm_runtime_mark_last_busy(dev);
	pm_runtime_put_autosuspend(dev);

	return 0;

err_probe_pm:
	pm_runtime_put_noidle(dev);
	return ret;
err_clkout:
	clk_disable_unprepare(tx->fsgen);
err_fsgen:
	clk_disable_unprepare(tx->npl);
err_npl:
	clk_disable_unprepare(tx->mclk);
err_mclk:
	lpass_macro_unvote(tx->macro, tx->dcodec);
err:
	lpass_macro_pds_exit(tx->pds);

	return ret;
}

static int tx_macro_runtime_resume(struct device *dev)
{
	struct tx_macro *tx = dev_get_drvdata(dev);
	int ret;

	if (tx->runtime_votes) {
		ret = lpass_macro_vote(tx->macro, tx->dcodec);
		if (ret)
			return ret;
	}

	ret = clk_prepare_enable(tx->mclk);
	if (ret) {
		dev_err(dev, "unable to prepare mclk\n");
		goto err_mclk;
	}

	ret = clk_prepare_enable(tx->npl);
	if (ret) {
		dev_err(dev, "unable to prepare npl\n");
		goto err_npl;
	}

	ret = clk_prepare_enable(tx->fsgen);
	if (ret) {
		dev_err(dev, "unable to prepare fsgen\n");
		goto err_fsgen;
	}

	regcache_cache_only(tx->regmap, false);
	ret = regcache_sync(tx->regmap);
	if (ret) {
		regcache_cache_only(tx->regmap, true);
		goto err_sync;
	}

	return 0;
err_sync:
	clk_disable_unprepare(tx->fsgen);
err_fsgen:
	clk_disable_unprepare(tx->npl);
err_npl:
	clk_disable_unprepare(tx->mclk);

err_mclk:
	if (tx->runtime_votes)
		lpass_macro_unvote(tx->macro, tx->dcodec);
	return ret;
}

static const struct dev_pm_ops tx_macro_pm_ops = {
	RUNTIME_PM_OPS(tx_macro_runtime_suspend, tx_macro_runtime_resume, NULL)
};

static const struct tx_macro_data sm8350_tx_data = {
	.bolero2 = true,
	.flags = LPASS_MACRO_FLAG_HAS_NPL_CLOCK,
	.extra_widgets = tx_bolero2_widgets,
	.extra_widgets_num = ARRAY_SIZE(tx_bolero2_widgets),
	.extra_routes = tx_bolero2_routes,
	.extra_routes_num = ARRAY_SIZE(tx_bolero2_routes),
};

static const struct tx_macro_data lpass_ver_9 = {
	.flags			= LPASS_MACRO_FLAG_HAS_NPL_CLOCK |
				  LPASS_MACRO_FLAG_RESET_SWR,
	.ver			= LPASS_VER_9_0_0,
	.extra_widgets		= tx_macro_dapm_widgets_v9,
	.extra_widgets_num	= ARRAY_SIZE(tx_macro_dapm_widgets_v9),
	.extra_routes		= tx_audio_map_v9,
	.extra_routes_num	= ARRAY_SIZE(tx_audio_map_v9),
};

static const struct tx_macro_data lpass_ver_9_2 = {
	.flags			= LPASS_MACRO_FLAG_HAS_NPL_CLOCK |
				  LPASS_MACRO_FLAG_RESET_SWR,
	.ver			= LPASS_VER_9_2_0,
	.extra_widgets		= tx_macro_dapm_widgets_v9_2,
	.extra_widgets_num	= ARRAY_SIZE(tx_macro_dapm_widgets_v9_2),
	.extra_routes		= tx_audio_map_v9_2,
	.extra_routes_num	= ARRAY_SIZE(tx_audio_map_v9_2),
};

static const struct tx_macro_data lpass_ver_10_sm6115 = {
	.flags			= LPASS_MACRO_FLAG_HAS_NPL_CLOCK |
				  LPASS_MACRO_FLAG_RESET_SWR,
	.ver			= LPASS_VER_10_0_0,
	.extra_widgets		= tx_macro_dapm_widgets_v9_2,
	.extra_widgets_num	= ARRAY_SIZE(tx_macro_dapm_widgets_v9_2),
	.extra_routes		= tx_audio_map_v9_2,
	.extra_routes_num	= ARRAY_SIZE(tx_audio_map_v9_2),
};

static const struct tx_macro_data lpass_ver_11 = {
	.flags			= LPASS_MACRO_FLAG_RESET_SWR,
	.ver			= LPASS_VER_11_0_0,
	.extra_widgets		= tx_macro_dapm_widgets_v9_2,
	.extra_widgets_num	= ARRAY_SIZE(tx_macro_dapm_widgets_v9_2),
	.extra_routes		= tx_audio_map_v9_2,
	.extra_routes_num	= ARRAY_SIZE(tx_audio_map_v9_2),
};

static const struct of_device_id tx_macro_dt_match[] = {
	{
		/*
		 * The block is actually LPASS v9.4, but keep LPASS v9 match
		 * data and audio widgets, due to compatibility reasons.
		 * Microphones are working on SC7280 fine, so apparently the fix
		 * is not necessary.
		 */
		.compatible = "qcom,sc7280-lpass-tx-macro",
		.data = &lpass_ver_9,
	}, {
		.compatible = "qcom,sm6115-lpass-tx-macro",
		.data = &lpass_ver_10_sm6115,
	}, {
		.compatible = "qcom,sm8250-lpass-tx-macro",
		.data = &lpass_ver_9,
	}, {
		.compatible = "qcom,sm8350-lpass-tx-macro",
		.data = &sm8350_tx_data,
	}, {
		.compatible = "qcom,sm8450-lpass-tx-macro",
		.data = &lpass_ver_9_2,
	}, {
		.compatible = "qcom,sm8550-lpass-tx-macro",
		.data = &lpass_ver_11,
	}, {
		.compatible = "qcom,sc8280xp-lpass-tx-macro",
		/*
		 * The block is actually LPASS v9.3, but keep LPASS v9 match
		 * data and audio widgets, due to compatibility reasons.
		 * Microphones are working on SC8280xp fine, so apparently the
		 * fix is not necessary.
		 */
		.data = &lpass_ver_9,
	},
	{ }
};
MODULE_DEVICE_TABLE(of, tx_macro_dt_match);
static struct platform_driver tx_macro_driver = {
	.driver = {
		.name = "tx_macro",
		.of_match_table = tx_macro_dt_match,
		.suppress_bind_attrs = true,
		.pm = pm_ptr(&tx_macro_pm_ops),
	},
	.probe = tx_macro_probe,
};

module_platform_driver(tx_macro_driver);

MODULE_DESCRIPTION("TX macro driver");
MODULE_LICENSE("GPL");
