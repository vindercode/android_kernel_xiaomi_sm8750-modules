/* SPDX-License-Identifier: GPL-2.0-only */
/* Longcheer touch interfaces, based on MiCode arctic-w-oss. */
#ifndef LCT_TP_COMMON_H
#define LCT_TP_COMMON_H

#include <linux/types.h>

int lcm_compatibility_check(const char *expected_lcm);

typedef int (*tp_gesture_cb_t)(bool enable_tp);
int init_lct_tp_gesture(tp_gesture_cb_t callback);
void uninit_lct_tp_gesture(void);
void set_lct_tp_gesture_status(bool en);
bool get_lct_tp_gesture_status(void);

typedef int (*get_screen_angle_callback)(void);
typedef int (*set_screen_angle_callback)(int angle);
int init_lct_tp_grip_area(set_screen_angle_callback set_fun,
			  get_screen_angle_callback get_fun);
void uninit_lct_tp_grip_area(void);
int set_tp_grip_area_angle(int screen_angle);
int get_tp_grip_area_angle(void);

int init_lct_tp_info(char *tp_info_buf);
void uninit_lct_tp_info(void);
void update_lct_tp_info(char *tp_info_buf);

int init_lct_tp_lockdown_info(void);
void uninit_lct_tp_lockdown_info(void);
void update_lct_tp_lockdown_info(char *tp_lockdown_info_buf);

int init_lct_tp_proximity_data(void);
void uninit_lct_tp_proximity_data(void);
void update_lct_tp_proximity_data(int value);

typedef int (*tp_proximity_switch_cb_t)(bool enable_tp);
int init_lct_tp_proximity_switch(tp_proximity_switch_cb_t callback);
void uninit_lct_tp_proximity_switch(void);
void set_lct_tp_proximity_switch_status(bool en);
bool get_lct_tp_proximity_switch_status(void);

typedef int (*tp_selftest_callback_t)(unsigned char cmd);
int init_lct_tp_selftest(tp_selftest_callback_t callback);
void uninit_lct_tp_selftest(void);

typedef int (*tp_work_cb_t)(bool enable_tp);
int init_lct_tp_work(tp_work_cb_t callback);
void uninit_lct_tp_work(void);
void set_lct_tp_work_status(bool en);
bool get_lct_tp_work_status(void);

#endif
