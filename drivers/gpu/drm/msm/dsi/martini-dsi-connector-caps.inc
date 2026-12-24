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

struct martini_dsi_panel_caps {
	const char *compatible;
	const char *name;
	unsigned long bit_clk_rate;
	u32 transfer_time_us;
	/* struct drm_panel_hdr_properties: enabled, WRGB x/y, peak, blackness */
	u32 hdr[11];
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
	char caps[256];
	int len, ret;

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
	if (msm_dsi_is_cmd_mode(dsi) && dsc && dsc->pic_width == 1080 &&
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
