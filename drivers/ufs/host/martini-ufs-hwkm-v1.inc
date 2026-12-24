/* SPDX-License-Identifier: GPL-2.0-only */
/* Included by the SM8350 UFS host in the stock-storage profile. */

static void __iomem *martini_ufs_map(struct platform_device *pdev, const char *name,
				     resource_size_t base, resource_size_t size)
{
	struct resource *res = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);

	if (!res || res->start != base || resource_size(res) != size)
		return ERR_PTR(-EINVAL);
	return devm_ioremap_resource(&pdev->dev, res);
}

static int martini_ufs_hwkm_init(struct ufs_qcom_host *host)
{
	struct ufs_hba *hba = host->hba;
	struct blk_crypto_profile *profile = &hba->crypto_profile;
	struct device *dev = hba->dev;
	struct platform_device *pdev = to_platform_device(dev);
	void __iomem *ice, *master, *slave;
	struct clk *master_clk;
	union ufs_crypto_capabilities caps;
	struct martini_ufs_crypto_recovery *recovery;
	unsigned int mask = 0, i;
	int ret;

	if (!of_machine_is_compatible("oplus,sm8350") ||
	    !of_device_is_compatible(dev->of_node, "qcom,sm8350-ufshc") ||
	    !(ufshcd_readl(hba, REG_CONTROLLER_CAPABILITIES) & MASK_CRYPTO_SUPPORT) ||
	    (hba->quirks & (UFSHCI_QUIRK_BROKEN_HCE | UFSHCD_QUIRK_BROKEN_CRYPTO_ENABLE)))
		return -EOPNOTSUPP;

	ice = martini_ufs_map(pdev, "martini_ice", 0x01d88000, 0x8000);
	if (IS_ERR(ice))
		return PTR_ERR(ice);
	master = martini_ufs_map(pdev, "martini_master", 0x010c0000, 0x9000);
	if (IS_ERR(master))
		return PTR_ERR(master);
	slave = martini_ufs_map(pdev, "martini_slave", 0x01d90000, 0x9000);
	if (IS_ERR(slave))
		return PTR_ERR(slave);
	master_clk = devm_clk_get(dev, "martini_hwkm");
	if (IS_ERR(master_clk))
		return PTR_ERR(master_clk);

	host->martini_hwkm = martini_hwkm_v1_create(dev, ice, master, slave, master_clk);
	if (IS_ERR(host->martini_hwkm))
		return PTR_ERR(host->martini_hwkm);

	caps.reg_val = cpu_to_le32(ufshcd_readl(hba, REG_UFS_CCAP));
	if (!caps.num_crypto_cap || !martini_hwkm_v1_slots_supported(caps.config_count + 1))
		return -EOPNOTSUPP;
	hba->crypto_cap_array = devm_kcalloc(dev, caps.num_crypto_cap,
					     sizeof(*hba->crypto_cap_array), GFP_KERNEL);
	if (!hba->crypto_cap_array)
		return -ENOMEM;
	hba->crypto_capabilities = caps;
	for (i = 0; i < caps.num_crypto_cap; i++) {
		union ufs_crypto_cap_entry *cap = &hba->crypto_cap_array[i];

		cap->reg_val = cpu_to_le32(ufshcd_readl(hba, REG_UFS_CRYPTOCAP + i * sizeof(*cap)));
		if (cap->algorithm_id == UFS_CRYPTO_ALG_AES_XTS &&
		    cap->key_size == UFS_CRYPTO_KEY_SIZE_256)
			mask |= cap->sdus_mask * 512;
	}
	if (!(mask & 4096))
		return -EOPNOTSUPP;

	recovery = devm_kzalloc(dev, sizeof(*recovery), GFP_KERNEL);
	if (!recovery)
		return -ENOMEM;
	ret = devm_blk_crypto_profile_init(dev, profile, caps.config_count + 1);
	if (ret)
		return ret;
	profile->ll_ops.keyslot_program = ufs_qcom_crypto_ops.keyslot_program;
	profile->ll_ops.keyslot_evict = ufs_qcom_crypto_ops.keyslot_evict;
	profile->ll_ops.derive_sw_secret = ufs_qcom_crypto_ops.derive_sw_secret;
	profile->max_dun_bytes_supported = 8;
	profile->key_types_supported = BLK_CRYPTO_KEY_TYPE_HW_WRAPPED;
	profile->modes_supported[BLK_ENCRYPTION_MODE_AES_256_XTS] = mask;
	profile->dev = dev;

	martini_ufs_crypto_init(recovery);
	recovery->invalidate_slots = martini_hwkm_v1_disable;
	recovery->backend = host->martini_hwkm;
	to_hba_priv(hba)->martini_crypto = recovery;
	hba->caps |= UFSHCD_CAP_CRYPTO;
	/*
	 * System suspend collapses ufs_phy_gdsc (PWRSTS_OFF_ON), so force
	 * LINK_OFF (UFS_PM_LVL_5) to fence, reset, and replay all HWKM keys
	 * across system sleep. Runtime PM uses UFS_PM_LVL_3 (SLEEP+HIBERN8)
	 * with ufs_phy_gdsc kept powered, so keep aggressive HBA power collapse
	 * disabled while enabling clk gating, clk scaling, and RPM autosuspend.
	 */
	hba->spm_lvl = UFS_PM_LVL_5;
	hba->rpm_lvl = UFS_PM_LVL_3;
	hba->caps &= ~UFSHCD_CAP_AGGR_POWER_COLLAPSE;
	hba->quirks |= UFSHCD_QUIRK_CUSTOM_CRYPTO_PROFILE | UFSHCD_QUIRK_BROKEN_AUTO_HIBERN8;
	return 0;
}

static int martini_ufs_hwkm_commit(struct ufs_qcom_host *host, int ret)
{
	struct ufs_hba *hba = host->hba;
	struct martini_ufs_crypto_recovery *recovery = to_hba_priv(hba)->martini_crypto;

	if (ret && martini_hwkm_v1_failed(host->martini_hwkm))
		martini_ufs_crypto_fail(recovery);
	return ret;
}

static int martini_ufs_hwkm_program(struct ufs_qcom_host *host,
				    const struct blk_crypto_key *key, unsigned int slot)
{
	struct ufs_hba *hba = host->hba;
	unsigned int unit = key->crypto_cfg.data_unit_size / 512;
	unsigned int i;

	for (i = 0; i < hba->crypto_capabilities.num_crypto_cap; i++) {
		const union ufs_crypto_cap_entry *cap = &hba->crypto_cap_array[i];

		if (cap->algorithm_id == UFS_CRYPTO_ALG_AES_XTS &&
		    cap->key_size == UFS_CRYPTO_KEY_SIZE_256 &&
		    (cap->sdus_mask & unit))
			return martini_ufs_hwkm_commit(host,
				martini_hwkm_v1_program(host->martini_hwkm, key, slot, unit, i));
	}
	return -EOPNOTSUPP;
}

static int martini_ufs_hwkm_enable(struct ufs_qcom_host *host)
{
	struct ufs_hba *hba = host->hba;
	struct martini_ufs_crypto_recovery *recovery = to_hba_priv(hba)->martini_crypto;
	const u32 enable = CONTROLLER_ENABLE | CRYPTO_GENERAL_ENABLE;
	int ret;

	if ((ufshcd_readl(hba, REG_CONTROLLER_ENABLE) & enable) != enable ||
	    READ_ONCE(recovery->phase) != MARTINI_UFS_CRYPTO_CLOSED)
		return -EIO;
	ret = martini_hwkm_v1_enable(host->martini_hwkm);
	if (!ret)
		ret = martini_ufs_crypto_restore(recovery, &hba->crypto_profile, true, true);
	if (!ret &&
	    (ufshcd_readl(hba, REG_CONTROLLER_ENABLE) & enable) == enable) {
		martini_hwkm_v1_publish(host->martini_hwkm);
		ret = martini_ufs_crypto_activate(recovery,
			(ufshcd_readl(hba, REG_CONTROLLER_ENABLE) & enable) == enable);
	} else if (!ret) {
		ret = -EIO;
	}
	if (ret) {
		martini_hwkm_v1_disable(host->martini_hwkm);
		martini_ufs_crypto_fail(recovery);
		dev_err(hba->dev, "MARTINI618_HWKM_V1 activation failed: %d\n", ret);
	} else {
		dev_info(hba->dev, "MARTINI618_HWKM_V1 profile online, %u slots\n",
			 hba->crypto_profile.num_slots);
	}
	return ret;
}
