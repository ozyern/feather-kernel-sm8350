/* SPDX-License-Identifier: GPL-2.0-only */

static void martini_dpu_put_crtc_caps(struct drm_device *dev, void *data)
{
	drm_property_blob_put(data);
}

/* Advertise the controller limits in the format expected by ColorOS SDM. */
static int martini_dpu_add_crtc_caps(struct drm_crtc *crtc, struct dpu_kms *kms)
{
	const struct dpu_mdss_cfg *catalog = kms->catalog;
	const struct dpu_caps *caps = catalog->caps;
	const struct dpu_perf_cfg *perf = catalog->perf;
	struct drm_device *dev = crtc->dev;
	struct drm_property_blob *blob;
	struct drm_property *property;
	char data[768];
	int len, ret;

	if (!of_machine_is_compatible("oplus,sm8350"))
		return 0;

	/* dpu_kms_hw_init() holds the runtime PM reference across CRTC init. */
	len = scnprintf(data, sizeof(data),
			"hw_version=%u\nmax_linewidth=%u\nmax_blendstages=%u\n"
			"qseed_type=qseed3lite\nhas_src_split=%u\n"
			"has_hdr=1\nhas_hdr_plus=0\n"
			"max_bandwidth_low=%llu\nmax_bandwidth_high=%llu\n"
			"min_core_ib=%llu\nmin_llcc_ib=%llu\nmin_dram_ib=%llu\n"
			"max_mdp_clk=%llu\nmin_prefill_lines=%u\n"
			"undersized_prefill_lines=%u\nxtra_prefill_lines=%u\n"
			"macrotile_prefill_lines=%u\nyuv_nv12_prefill_lines=%u\n"
			"linear_prefill_lines=%u\ndownscaling_prefill_lines=%u\n",
			readl_relaxed(kms->mmio), caps->max_mixer_width,
			caps->max_mixer_blendstages, caps->has_src_split,
			(u64)perf->max_bw_low * 1000, (u64)perf->max_bw_high * 1000,
			(u64)perf->min_core_ib * 1000, (u64)perf->min_llcc_ib * 1000,
			(u64)perf->min_dram_ib * 1000, kms->perf.max_core_clk_rate,
			perf->min_prefill_lines, perf->undersized_prefill_lines,
			perf->xtra_prefill_lines, perf->macrotile_prefill_lines,
			perf->yuv_nv12_prefill_lines, perf->linear_prefill_lines,
			perf->downscaling_prefill_lines);

	blob = drm_property_create_blob(dev, len, data);
	if (IS_ERR(blob))
		return PTR_ERR(blob);

	ret = drmm_add_action_or_reset(dev, martini_dpu_put_crtc_caps, blob);
	if (ret)
		return ret;

	property = drm_property_create(dev, DRM_MODE_PROP_BLOB |
				      DRM_MODE_PROP_IMMUTABLE, "capabilities", 0);
	if (!property)
		return -ENOMEM;

	drm_object_attach_property(&crtc->base, property, blob->base.id);

	property = drm_property_create_range(dev, DRM_MODE_PROP_ATOMIC,
					     "output_fence", 0, U64_MAX);
	if (!property)
		return -ENOMEM;
	drm_object_attach_property(&crtc->base, property, 0);

	property = drm_property_create_range(dev, DRM_MODE_PROP_ATOMIC,
					     "SDE_DSPP_PCC_V4", 0, U64_MAX);
	if (!property)
		return -ENOMEM;
	drm_object_attach_property(&crtc->base, property, 0);
	return 0;
}
