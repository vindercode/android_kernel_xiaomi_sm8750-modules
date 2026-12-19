// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, hongmo <hongmo@longcheer.com>, 2023-07-25 17:34:43 */
#include "lct_tp_core.h"

static struct lct_switch proximity = {
	.driver_reports_state = true,
};

void set_lct_tp_proximity_switch_status(bool en)
{
	/* FT3610 acknowledges the switch here with fts_lock held. */
	WRITE_ONCE(proximity.enabled, en);
}
EXPORT_SYMBOL(set_lct_tp_proximity_switch_status);

bool get_lct_tp_proximity_switch_status(void)
{
	return READ_ONCE(proximity.enabled);
}
EXPORT_SYMBOL(get_lct_tp_proximity_switch_status);

int init_lct_tp_proximity_switch(tp_proximity_switch_cb_t callback)
{
	return lct_switch_register(&proximity, "tp_proximity_switch", 0666,
				   callback, false);
}
EXPORT_SYMBOL(init_lct_tp_proximity_switch);

void uninit_lct_tp_proximity_switch(void)
{
	lct_switch_unregister(&proximity);
}
EXPORT_SYMBOL(uninit_lct_tp_proximity_switch);
