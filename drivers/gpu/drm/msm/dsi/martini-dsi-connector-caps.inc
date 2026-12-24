/* SPDX-License-Identifier: GPL-2.0-only */

#include <drm/display/drm_dsc.h>

static void martini_dsi_put_connector_caps(struct drm_device *dev, void *data)
{
	drm_property_blob_put(data);
}

static int martini_dsi_add_blob(struct drm_connector *connector,
				const char *name, const char *data, size_t len)
{
	struct drm_device *dev = connector->dev;
	struct drm_property_blob *blob;
	struct drm_property *property;
	int ret;

	blob = drm_property_create_blob(dev, len, data);
	if (IS_ERR(blob))
		return PTR_ERR(blob);

	ret = drmm_add_action_or_reset(dev, martini_dsi_put_connector_caps, blob);
	if (ret)
		return ret;

	property = drm_property_create(dev, DRM_MODE_PROP_BLOB |
					      DRM_MODE_PROP_IMMUTABLE, name, 0);
	if (!property)
		return -ENOMEM;

	drm_object_attach_property(&connector->base, property, blob->base.id);
	return 0;
}

struct martini_dsi_mode_caps {
	const char *name;
	unsigned long bit_clk_rate;
	u32 transfer_time_us;
	/* Bit mask of the modes in this list that need no full mode set. */
	u32 seamless;
};

struct martini_dsi_panel_caps {
	const char *compatible;
	const char *name;
	unsigned long bit_clk_rate;
	u32 transfer_time_us;
	/* struct drm_panel_hdr_properties: enabled, WRGB x/y, peak, blackness */
	u32 hdr[11];
	/* For panels with several modes, the names match those of the panel. */
	const struct martini_dsi_mode_caps *modes;
	int num_modes;
};

/* In the order the connector lists them. */
static const struct martini_dsi_mode_caps amb670yf01_mode_caps[] = {
	{ "1440x3216x120", 1372000000, 7700, BIT(0) | BIT(1) },
	{ "1440x3216x60", 1372000000, 7700, BIT(0) | BIT(1) },
	{ "1080x2412x120", 825600000, 6000, BIT(2) | BIT(3) },
	{ "1080x2412x60", 825600000, 6000, BIT(2) | BIT(3) },
};

static const struct martini_dsi_panel_caps martini_dsi_panels[] = {
	{
		.name = "samsung ams662zs01 fhd cmd mode dsc dsi panel",
		.bit_clk_rate = 1100000000,
		.transfer_time_us = 12000,
		.hdr = { 1, 0x3d13, 0x4042, 0x84d0, 0x3e80, 0x33c2, 0x86c4,
			 0x1d4c, 0xbb8, 5400000, 4000 },
	}, {
		.compatible = "samsung,amb670yf01",
		.name = "samsung amb670yf01 dsc cmd mode panel",
		.bit_clk_rate = 825600000,
		.transfer_time_us = 6000,
		.hdr = { 1, 15635, 16450, 34000, 16000, 13250, 34500,
			 7500, 3000, 5400000, 2000 },
		.modes = amb670yf01_mode_caps,
		.num_modes = ARRAY_SIZE(amb670yf01_mode_caps),
	},
};

static const struct martini_dsi_panel_caps *martini_dsi_panel_caps(struct msm_dsi *dsi)
{
	struct device_node *node = dsi->next_bridge ? dsi->next_bridge->of_node : NULL;
	int i;

	for (i = 1; node && i < ARRAY_SIZE(martini_dsi_panels); i++)
		if (of_device_is_compatible(node, martini_dsi_panels[i].compatible))
			return &martini_dsi_panels[i];

	return &martini_dsi_panels[0];
}

/* The vendor HAL uses these blobs to select the primary panel and mode. */
static int martini_dsi_add_connector_caps(struct msm_dsi *dsi,
					 struct drm_connector *connector)
{
	const struct martini_dsi_panel_caps *caps_info = martini_dsi_panel_caps(dsi);
	struct drm_device *dev = connector->dev;
	struct drm_dsc_config *dsc;
	struct drm_display_mode mode = { };
	struct drm_property *property;
	char caps[768];
	int i, len, ret;

	if (!of_machine_is_compatible("oplus,sm8350") ||
	    dsi->id != DSI_0 || connector->connector_type != DRM_MODE_CONNECTOR_DSI)
		return 0;

	len = scnprintf(caps, sizeof(caps),
			"display type=primary\ndisplay config=single display\n"
			"panel name=%s\n"
			"panel mode=%s\nqsync support=false\ndfps support=false\n",
			caps_info->name,
			msm_dsi_is_cmd_mode(dsi) ? "command" : "video");
	ret = martini_dsi_add_blob(connector, "capabilities", caps, len);
	if (ret)
		return ret;

	/*
	 * The stock 60 Hz mode uses two mixers and two DSCs on DSI0.
	 * Use the same mode name as the panel's fixed-mode helper.
	 */
	dsc = msm_dsi_get_dsc_config(dsi);
	if (caps_info->num_modes) {
		for (i = 0, len = 0; i < caps_info->num_modes; i++)
			len += scnprintf(caps + len, sizeof(caps) - len,
					 "mode_name=%s\nbit_clk_rate=%lu\n"
					 "topology=sde_dualpipe_dscmerge\n"
					 "mdp_transfer_time_us=%u\n"
					 "allowed_mode_switch=%u\n",
					 caps_info->modes[i].name,
					 caps_info->modes[i].bit_clk_rate,
					 caps_info->modes[i].transfer_time_us,
					 caps_info->modes[i].seamless);
		ret = martini_dsi_add_blob(connector, "mode_properties", caps, len);
		if (ret)
			return ret;
	} else if (msm_dsi_is_cmd_mode(dsi) && dsc && dsc->pic_width == 1080 &&
	    dsc->slice_count == 2) {
		mode.hdisplay = dsc->pic_width;
		mode.vdisplay = dsc->pic_height;
		drm_mode_set_name(&mode);
		len = scnprintf(caps, sizeof(caps),
				"mode_name=%s\nbit_clk_rate=%lu\n"
				"topology=sde_dualpipe_dscmerge\n"
				"mdp_transfer_time_us=%u\nallowed_mode_switch=1\n",
				mode.name, caps_info->bit_clk_rate,
				caps_info->transfer_time_us);
		ret = martini_dsi_add_blob(connector, "mode_properties", caps, len);
		if (ret)
			return ret;
	}

	ret = martini_dsi_add_blob(connector, "hdr_properties",
				   (const char *)caps_info->hdr,
				   sizeof(caps_info->hdr));
	if (ret)
		return ret;

	property = drm_property_create_range(dev, DRM_MODE_PROP_ATOMIC,
					     "RETIRE_FENCE", 0, U64_MAX);
	if (!property)
		return -ENOMEM;
	drm_object_attach_property(&connector->base, property, 0);
	return 0;
}
