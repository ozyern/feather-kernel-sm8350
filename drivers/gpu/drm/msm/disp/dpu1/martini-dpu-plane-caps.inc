/* SPDX-License-Identifier: GPL-2.0-only */

static void martini_dpu_put_plane_caps(struct drm_device *dev, void *data)
{
	drm_property_blob_put(data);
}

/* ColorOS libsdedrm looks up the immutable SDE "capabilities" blob on
 * each plane before its first modeset. Derive it from the DPU plane's
 * real formats and limits so the vendor HAL sees what this driver accepts.
 */
static int martini_dpu_add_plane_caps(struct drm_plane *plane,
				     const struct dpu_sspp_cfg *pipe)
{
	struct drm_device *dev = plane->dev;
	const struct dpu_mdss_cfg *catalog = _dpu_plane_get_kms(plane)->catalog;
	struct drm_property_blob *blob;
	struct drm_property *property;
	unsigned int i, j, upscale = 1, downscale = 1;
	bool first = true;
	size_t len, size;
	int pipe_index = -1;
	int ret;
	char *caps;

	if (!of_machine_is_compatible("oplus,sm8350"))
		return 0;

	if (!pipe || pipe->sblk->scaler_blk.len) {
		upscale = MAX_UPSCALE_RATIO;
		downscale = MAX_DOWNSCALE_RATIO;
	}
	if (pipe && pipe->type == SSPP_TYPE_VIG)
		pipe_index = pipe->id - SSPP_VIG0;
	else if (pipe && pipe->type == SSPP_TYPE_DMA)
		pipe_index = pipe->id - SSPP_DMA0;

	/* Each token is at most 23 bytes including its leading separator. */
	size = 256 + plane->format_count * plane->modifier_count * 24;
	caps = kmalloc(size, GFP_KERNEL);
	if (!caps)
		return -ENOMEM;

	len = scnprintf(caps, size,
			"max_linewidth=%u\nmax_upscale=%u\nmax_downscale=%u\n"
			"max_horizontal_deci=0\nmax_vertical_deci=0\npipe_idx=%d\n",
			catalog->caps->max_linewidth, upscale, downscale, pipe_index);
	if (pipe && pipe->sblk->max_per_pipe_bw)
		len += scnprintf(caps + len, size - len, "max_per_pipe_bw=%llu\n",
				 (u64)pipe->sblk->max_per_pipe_bw * 1000);

	len += scnprintf(caps + len, size - len, "pixel_formats=");
	for (i = 0; i < plane->format_count; i++) {
		u32 format = plane->format_types[i];

		/* Route 10-bit P010 HDR video through GPU RenderEngine for proper PQ/HLG tonemapping */
		if (format == DRM_FORMAT_P010)
			continue;

		for (j = 0; j < plane->modifier_count; j++) {
			u64 modifier = plane->modifiers[j];

			if (!dpu_plane_format_mod_supported(plane, format, modifier))
				continue;

			len += scnprintf(caps + len, size - len, "%s%c%c%c%c",
					 first ? "" : " ", format & 0xff,
					 (format >> 8) & 0xff, (format >> 16) & 0xff,
					 (format >> 24) & 0xff);
			if (modifier)
				len += scnprintf(caps + len, size - len, "/%llX/%llX",
						 modifier >> 56,
						 modifier & GENMASK_ULL(55, 0));
			first = false;
		}
	}
	len += scnprintf(caps + len, size - len, "\n");

	blob = drm_property_create_blob(dev, len, caps);
	kfree(caps);
	if (IS_ERR(blob))
		return PTR_ERR(blob);

	ret = drmm_add_action_or_reset(dev, martini_dpu_put_plane_caps, blob);
	if (ret)
		return ret;

	property = drm_property_create(dev, DRM_MODE_PROP_BLOB |
				      DRM_MODE_PROP_IMMUTABLE, "capabilities", 0);
	if (!property)
		return -ENOMEM;

	drm_object_attach_property(&plane->base, property, blob->base.id);

	property = drm_property_create_range(dev, DRM_MODE_PROP_ATOMIC,
					     "input_fence", 0, INT_MAX);
	if (!property)
		return -ENOMEM;
	drm_object_attach_property(&plane->base, property, 0);
	return 0;
}
