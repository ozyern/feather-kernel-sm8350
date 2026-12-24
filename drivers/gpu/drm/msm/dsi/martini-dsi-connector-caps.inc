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

/* The vendor HAL uses these blobs to select the primary panel and mode. */
static int martini_dsi_add_connector_caps(struct msm_dsi *dsi,
					 struct drm_connector *connector)
{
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
			"panel name=samsung ams662zs01 fhd cmd mode dsc dsi panel\n"
			"panel mode=%s\nqsync support=false\ndfps support=false\n",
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
	    dsc->pic_height == 2400 && dsc->slice_count == 2) {
		mode.hdisplay = dsc->pic_width;
		mode.vdisplay = dsc->pic_height;
		drm_mode_set_name(&mode);
		len = scnprintf(caps, sizeof(caps),
				"mode_name=%s\nbit_clk_rate=1100000000\n"
				"topology=sde_dualpipe_dscmerge\n"
				"mdp_transfer_time_us=12000\nallowed_mode_switch=1\n",
				mode.name);
		ret = martini_dsi_add_blob(connector, "mode_properties", caps, len);
		if (ret)
			return ret;
	}

	/* Stock AMS662ZS01 DVT HDR10/HLG properties (struct drm_panel_hdr_properties) */
	{
		static const u32 ams662_hdr_props[11] = {
			1, /* hdr_enabled */
			/* [WX, WY, RX, RY, GX, GY, BX, BY] from stock-runtime-r38.dts */
			0x3d13, 0x4042, 0x84d0, 0x3e80, 0x33c2, 0x86c4, 0x1d4c, 0xbb8,
			0x5265c0, /* peak_brightness (5400000 = 540 nits * 10000) */
			0xfa0,    /* blackness_level (4000 = 0.4 nits * 10000) */
		};

		ret = martini_dsi_add_blob(connector, "hdr_properties",
					   (const char *)ams662_hdr_props,
					   sizeof(ams662_hdr_props));
		if (ret)
			return ret;
	}

	property = drm_property_create_range(dev, DRM_MODE_PROP_ATOMIC,
					     "RETIRE_FENCE", 0, U64_MAX);
	if (!property)
		return -ENOMEM;
	drm_object_attach_property(&connector->base, property, 0);
	return 0;
}
