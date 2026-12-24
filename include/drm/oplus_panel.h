/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __OPLUS_PANEL_H__
#define __OPLUS_PANEL_H__

#include <linux/errno.h>
#include <linux/types.h>

struct drm_display_mode;

/* Stock display controls of the SM8350 OPLUS panels, -ENODEV if not fitted. */
#if IS_BUILTIN(CONFIG_DRM_PANEL_SAMSUNG_AMS662ZS01)
int ams662zs01_set_hbm(bool on);
int ams662zs01_set_power_status(int status);
#else
static inline int ams662zs01_set_hbm(bool on) { return -ENODEV; }
static inline int ams662zs01_set_power_status(int status) { return -ENODEV; }
#endif

#if IS_BUILTIN(CONFIG_DRM_PANEL_SAMSUNG_AMB670YF01)
int amb670yf01_set_hbm(bool on);
int amb670yf01_set_power_status(int status);
int amb670yf01_set_refresh_120(bool enabled);
long amb670yf01_set_mode(const struct drm_display_mode *mode);
#else
static inline int amb670yf01_set_hbm(bool on) { return -ENODEV; }
static inline int amb670yf01_set_power_status(int status) { return -ENODEV; }
static inline int amb670yf01_set_refresh_120(bool enabled) { return -ENODEV; }
static inline long amb670yf01_set_mode(const struct drm_display_mode *mode)
{
	return -ENODEV;
}
#endif

/* Local high brightness for the optical fingerprint sensor. */
static inline int oplus_panel_set_hbm(bool on)
{
	int ret = ams662zs01_set_hbm(on);

	return ret == -ENODEV ? amb670yf01_set_hbm(on) : ret;
}

/* 0 off, 1 doze, 2 on, 3 doze suspend */
static inline int oplus_panel_set_power_status(int status)
{
	int ret = ams662zs01_set_power_status(status);

	return ret == -ENODEV ? amb670yf01_set_power_status(status) : ret;
}

#endif
