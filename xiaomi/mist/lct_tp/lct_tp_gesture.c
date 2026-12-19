// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, wanghan <wanghan@longcheer.com>, 2018-09-30 17:34:43 */
#include "lct_tp_core.h"

static struct lct_switch gesture = {
	.driver_reports_state = true,
};

void set_lct_tp_gesture_status(bool en)
{
	/* Both SPI drivers call this from their double-tap callbacks. */
	WRITE_ONCE(gesture.enabled, en);
}
EXPORT_SYMBOL(set_lct_tp_gesture_status);

bool get_lct_tp_gesture_status(void)
{
	return READ_ONCE(gesture.enabled);
}
EXPORT_SYMBOL(get_lct_tp_gesture_status);

int init_lct_tp_gesture(tp_gesture_cb_t callback)
{
	return lct_switch_register(&gesture, "tp_gesture", 0644, callback, false);
}
EXPORT_SYMBOL(init_lct_tp_gesture);

void uninit_lct_tp_gesture(void)
{
	lct_switch_unregister(&gesture);
}
EXPORT_SYMBOL(uninit_lct_tp_gesture);
