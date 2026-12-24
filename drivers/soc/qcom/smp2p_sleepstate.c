// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2014-2019, The Linux Foundation. All rights reserved.
 *
 * Tells the sensor DSP over SMP2P whether the application processor is awake.
 * The DSP withholds events of non-wakeup sensors while the bit is clear.
 */
#include <linux/err.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/mod_devicetable.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/soc/qcom/smem_state.h>
#include <linux/suspend.h>

#define AWAKE_BIT	BIT(12)

struct sleepstate {
	struct qcom_smem_state *state;
	struct notifier_block nb;
};

static int sleepstate_pm_notifier(struct notifier_block *nb,
				  unsigned long event, void *unused)
{
	struct sleepstate *ss = container_of(nb, struct sleepstate, nb);

	switch (event) {
	case PM_SUSPEND_PREPARE:
		qcom_smem_state_update_bits(ss->state, AWAKE_BIT, 0);
		break;
	case PM_POST_SUSPEND:
		qcom_smem_state_update_bits(ss->state, AWAKE_BIT, AWAKE_BIT);
		break;
	}

	return NOTIFY_DONE;
}

static irqreturn_t sleepstate_irq(int irq, void *data)
{
	pm_wakeup_event(data, 200);
	return IRQ_HANDLED;
}

static void sleepstate_unregister(void *data)
{
	struct sleepstate *ss = data;

	unregister_pm_notifier(&ss->nb);
}

static int sleepstate_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct sleepstate *ss;
	unsigned int bit;
	int irq, ret;

	ss = devm_kzalloc(dev, sizeof(*ss), GFP_KERNEL);
	if (!ss)
		return -ENOMEM;

	ss->state = devm_qcom_smem_state_get(dev, NULL, &bit);
	if (IS_ERR(ss->state))
		return dev_err_probe(dev, PTR_ERR(ss->state), "no smem state\n");

	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;

	ret = devm_device_init_wakeup(dev);
	if (ret)
		return ret;

	ret = devm_request_threaded_irq(dev, irq, NULL, sleepstate_irq,
					IRQF_ONESHOT | IRQF_TRIGGER_RISING,
					"smp2p_sleepstate", dev);
	if (ret)
		return dev_err_probe(dev, ret, "cannot request irq\n");

	ss->nb.notifier_call = sleepstate_pm_notifier;
	ss->nb.priority = INT_MAX;
	ret = register_pm_notifier(&ss->nb);
	if (ret)
		return ret;

	ret = devm_add_action_or_reset(dev, sleepstate_unregister, ss);
	if (ret)
		return ret;

	return qcom_smem_state_update_bits(ss->state, AWAKE_BIT, AWAKE_BIT);
}

static const struct of_device_id sleepstate_of_match[] = {
	{ .compatible = "qcom,smp2p-sleepstate" },
	{}
};
MODULE_DEVICE_TABLE(of, sleepstate_of_match);

static struct platform_driver sleepstate_driver = {
	.probe = sleepstate_probe,
	.driver = {
		.name = "smp2p_sleepstate",
		.of_match_table = sleepstate_of_match,
	},
};
module_platform_driver(sleepstate_driver);

MODULE_DESCRIPTION("Qualcomm SMP2P sleep state");
MODULE_LICENSE("GPL");
