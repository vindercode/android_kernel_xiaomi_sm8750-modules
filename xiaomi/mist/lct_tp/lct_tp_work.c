// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, wanghan <wanghan@longcheer.com>, 2018-09-30 17:34:43 */
#include "lct_tp_core.h"

static struct lct_switch work;

void set_lct_tp_work_status(bool en)
{
	lct_switch_request(&work, en);
}
EXPORT_SYMBOL(set_lct_tp_work_status);

bool get_lct_tp_work_status(void)
{
	return READ_ONCE(work.enabled);
}
EXPORT_SYMBOL(get_lct_tp_work_status);

int init_lct_tp_work(tp_work_cb_t callback)
{
	return lct_switch_register(&work, "tp_work", 0644, callback, true);
}
EXPORT_SYMBOL(init_lct_tp_work);

void uninit_lct_tp_work(void)
{
	lct_switch_unregister(&work);
}
EXPORT_SYMBOL(uninit_lct_tp_work);
