/* SPDX-License-Identifier: GPL-2.0-only */
/* SPDX-FileCopyrightText: The LineageOS Project */
/*
 * Copyright (c) 2026 VinderCode
 */
#ifndef _DSI_MIST_FOD_H_
#define _DSI_MIST_FOD_H_

struct dsi_panel;

#ifdef CONFIG_MACH_XIAOMI_MIST
int dsi_mist_fod_register(struct dsi_panel *panel);
void dsi_mist_fod_unregister(struct dsi_panel *panel);
void dsi_mist_fod_backlight(struct dsi_panel *panel, u32 level);
void dsi_mist_notify_power(struct dsi_panel *panel, u32 mode);
void dsi_mist_notify_fps(struct dsi_panel *panel, u32 fps);
void dsi_mist_fod_blank(struct dsi_panel *panel);
#else
static inline int dsi_mist_fod_register(struct dsi_panel *panel) { return 0; }
static inline void dsi_mist_fod_unregister(struct dsi_panel *panel) {}
static inline void dsi_mist_fod_backlight(struct dsi_panel *panel, u32 level) {}
static inline void dsi_mist_notify_power(struct dsi_panel *panel, u32 mode) {}
static inline void dsi_mist_notify_fps(struct dsi_panel *panel, u32 fps) {}
static inline void dsi_mist_fod_blank(struct dsi_panel *panel) {}
#endif

#endif
