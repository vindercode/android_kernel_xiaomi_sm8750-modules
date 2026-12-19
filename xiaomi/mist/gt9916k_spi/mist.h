/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MIST_GT9916K_H
#define _MIST_GT9916K_H

#include "goodix_ts_core.h"

/* Signatures of the two Mist touch providers, including their callback ABI. */
int init_lct_tp_info(char *info);
void update_lct_tp_info(char *info);
void uninit_lct_tp_info(void);
int init_lct_tp_lockdown_info(void);
void update_lct_tp_lockdown_info(char *info);
void uninit_lct_tp_lockdown_info(void);
int init_lct_tp_selftest(int (*callback)(unsigned char cmd));
void uninit_lct_tp_selftest(void);
int init_lct_tp_gesture(int (*callback)(bool enabled));
void set_lct_tp_gesture_status(bool enabled);
void uninit_lct_tp_gesture(void);
int init_lct_tp_work(int (*callback)(bool enabled));
bool get_lct_tp_work_status(void);
void uninit_lct_tp_work(void);

int update_fod_press_status(int value);
int update_palm_sensor_value(int value);
void xiaomi_touch_mievent_report_int(unsigned int code, int panel,
				    const char *fault, const char *vendor, long error);
void xiaomi_touch_mievent_report_str(unsigned int code, int panel,
				    const char *fault, const char *vendor);

enum mist_panel_variant {
	MIST_PANEL_FIRST = 1,
	MIST_PANEL_THIRD = 3,
};

extern struct mutex mist_gt_lock;
bool mist_gt_selected(void);
struct drm_panel *mist_gt_panel(void);
int mist_gt_firmware(struct device_node *np, struct goodix_ts_board_data *board,
		     enum mist_panel_variant variant);
int mist_gt_attach(struct goodix_ts_core *cd);
void mist_gt_detach(struct goodix_ts_core *cd);
void mist_gt_restore(struct goodix_ts_core *cd);
int mist_gt_set_gesture(u16 mask, bool enable);
void mist_gt_fod(struct goodix_ts_core *cd, bool down);
void mist_gt_read_palm(struct goodix_ts_core *cd);
void mist_gt_transfer_error(int error);
void mist_gt_param_error(int error);
int lct_goodix_tp_selftest_callback(unsigned char cmd);
#endif
