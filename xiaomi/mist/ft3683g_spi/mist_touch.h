/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MIST_FTS_TOUCH_H
#define _MIST_FTS_TOUCH_H

#include <linux/build_bug.h>
#include <linux/mutex.h>
#include <linux/wait.h>

/*
 * Mist Global OS4.0.8.0, lct_tp and xiaomi_tp. These providers take
 * callbacks without a device argument. The second SPI controller uses
 * the same API, so register only after a positive FocalTech probe.
 */
int init_lct_tp_info(char *info);
void uninit_lct_tp_info(void);
int init_lct_tp_proximity_data(void);
void uninit_lct_tp_proximity_data(void);
void update_lct_tp_proximity_data(int value);
int init_lct_tp_proximity_switch(int (*callback)(bool enabled));
void uninit_lct_tp_proximity_switch(void);
void set_lct_tp_proximity_switch_status(bool enabled);
int init_lct_tp_gesture(int (*callback)(bool enabled));
void uninit_lct_tp_gesture(void);
void set_lct_tp_gesture_status(bool enabled);
int touch_factory_enable(void);

/* Native arm64 layout from Mist's split BTF. Ravelin lacks the THP queues. */
struct common_data {
	s8 touch_id;
	u8 cmd;
	u16 mode;
	u16 data_len;
	s32 data_buf[128];
};
struct xiaomi_touch_interface {
	int thp_cmd_buf[256];
	char thp_cmd_data_buf[256];
	int thp_cmd_ready_buf[256];
	int thp_cmd_size;
	int thp_cmd_ready_size;
	int thp_cmd_data_size;
	int touch_mode[41][6];
	wait_queue_head_t wait_queue;
	wait_queue_head_t wait_queue_ready;
	int touch_event_status;
	int touch_event_ready_status;
	int (*setModeValue)(int mode, int value);
	int (*setModeLongValue)(int mode, int len, int *values);
	int (*getModeValue)(int mode, int type);
	int (*getModeAll)(int mode, int *values);
	int (*resetMode)(int value);
	int (*prox_sensor_read)(void);
	int (*prox_sensor_write)(int value);
	int (*palm_sensor_read)(void);
	int (*palm_sensor_write)(int value);
	int (*get_touch_rx_num)(void);
	int (*get_touch_tx_num)(void);
	int (*get_touch_freq_num)(void);
	int (*get_touch_x_resolution)(void);
	int (*get_touch_y_resolution)(void);
	int (*set_up_interrupt_mode)(int value);
	int (*enable_touch_raw)(int value);
	int (*enable_clicktouch_raw)(int value);
	int (*enable_touch_delta)(bool enabled);
	u8 (*panel_vendor_read)(void);
	u8 (*panel_color_read)(void);
	u8 (*panel_display_read)(void);
	char (*touch_vendor_read)(void);
	int (*get_touch_super_resolution_factor)(void);
	int (*set_touch_reg_status)(void);
	int (*set_touch_fw_update)(void);
	int (*set_irq_disable)(void);
	int (*set_irq_enable)(void);
	int (*set_irq_re_register)(void);
	int (*get_irq_status)(void);
	int (*touch_doze_analysis)(int value);
	u8 *(*get_touch_ic_buffer)(void);
	int long_mode_len;
	int long_mode_value[256];
	bool is_enable_touchraw;
	int palm_sensor_onoff;
	int thp_downthreshold;
	int thp_upthreshold;
	int thp_movethreshold;
	int thp_noisefilter;
	int thp_islandthreshold;
	int thp_smooth;
	int thp_dump_raw;
	int thp_test_mode;
	int thp_test_result;
	int thp_preset_point;
	int thp_disconnect_detect;
	int thp_disconnect_result;
	char thp_disconnect_type[256];
	char tp_hal_version[64];
	bool is_enable_touchdelta;
	bool active_status;
	bool finger_status;
	int irq_no;
	int touch_sensor_ctrl_value;
	struct list_head private_data_list;
	spinlock_t private_data_lock;
	struct mutex common_data_buf_lock;
	atomic_t common_data_buf_index;
	struct common_data common_data_buf[10];
	void (*touch_dfs_test)(int value);
};

static_assert(sizeof(struct xiaomi_touch_interface) == 10312);
static_assert(offsetof(struct xiaomi_touch_interface, setModeValue) == 0xd20);
static_assert(offsetof(struct xiaomi_touch_interface, getModeValue) == 0xd30);
static_assert(offsetof(struct xiaomi_touch_interface, getModeAll) == 0xd38);
static_assert(offsetof(struct xiaomi_touch_interface, palm_sensor_write) == 0xd60);

int xiaomitouch_register_modedata(int id, struct xiaomi_touch_interface *data);
int update_fod_press_status(int value);
int update_palm_sensor_value(int value);

#endif
