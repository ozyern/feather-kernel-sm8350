/* SPDX-License-Identifier: GPL-2.0-only */

#include <drm/drm_panel.h>

#if IS_REACHABLE(CONFIG_DRM_PANEL_SAMSUNG_AMS662ZS01)
bool ams662zs01_frame_pending(struct drm_panel *panel);
void ams662zs01_frame_done(struct drm_panel *panel);

static struct drm_panel *martini_dsi_panel(struct drm_encoder *encoder)
{
	struct drm_bridge *bridge;
	struct msm_dsi *dsi;
	struct device_node *node;
	struct drm_panel *panel;

	if (!of_machine_is_compatible("oplus,sm8350"))
		return NULL;

	bridge = drm_bridge_chain_get_first_bridge(encoder);
	if (!bridge || bridge->funcs != &dsi_mgr_bridge_funcs)
		return NULL;

	dsi = dsi_mgr_get_dsi(dsi_mgr_bridge_get_id(bridge));
	if (!dsi || !dsi->next_bridge)
		return NULL;

	node = dsi->next_bridge->of_node;
	if (!of_device_is_compatible(node, "samsung,ams662zs01") &&
	    !of_device_is_compatible(node, "samsung,ams662zs01-dvt"))
		return NULL;

	panel = of_drm_find_panel(node);
	return IS_ERR(panel) ? NULL : panel;
}

bool msm_dsi_martini_frame_pending(struct drm_encoder *encoder)
{
	struct drm_panel *panel = martini_dsi_panel(encoder);

	return panel && ams662zs01_frame_pending(panel);
}

void msm_dsi_martini_frame_done(struct drm_encoder *encoder)
{
	struct drm_panel *panel = martini_dsi_panel(encoder);

	if (panel)
		ams662zs01_frame_done(panel);
}
#else
bool msm_dsi_martini_frame_pending(struct drm_encoder *encoder)
{
	return false;
}

void msm_dsi_martini_frame_done(struct drm_encoder *encoder)
{
}
#endif
