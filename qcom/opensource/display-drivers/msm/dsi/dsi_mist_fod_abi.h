/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */
/*
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 */
#ifndef _DSI_MIST_FOD_ABI_H_
#define _DSI_MIST_FOD_ABI_H_

#include <linux/ioctl.h>
#include <linux/types.h>

/* Fixed-width subset of Xiaomi's mi_disp.h for display and fingerprint clients. */
struct mist_disp_request {
	__u32 flag;
	__u32 disp_id;
	__u32 value;
};

struct mist_disp_event {
	__s32 disp_id;
	__u32 type;
	__u32 length;
	__u32 value;
};

#define MI_DISP_IOCTL_REGISTER_EVENT	_IOW('D', 0x07, struct mist_disp_request)
#define MI_DISP_IOCTL_DEREGISTER_EVENT	_IOW('D', 0x08, struct mist_disp_request)
#define MI_DISP_IOCTL_SET_LOCAL_HBM	_IOW('D', 0x0e, struct mist_disp_request)

#define MI_DISP_EVENT_POWER		0
#define MI_DISP_EVENT_BACKLIGHT		1
#define MI_DISP_EVENT_FOD		2
#define MI_DISP_EVENT_FPS		4

enum mist_lhbm_value {
	LHBM_OFF_FINGER_UP = 0,
	LHBM_OFF_AUTH_STOP = 1,
	LHBM_WHITE_1000NIT = 2,
	LHBM_WHITE_110NIT = 3,
};

#endif
