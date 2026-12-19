/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LCT_TP_CORE_H
#define LCT_TP_CORE_H

#include <linux/fs.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>

#include "lct_tp_common.h"

/* Only registration and teardown take this lock. proc_remove drains I/O. */
extern struct mutex lct_registration_lock;

struct lct_switch {
	struct proc_dir_entry *entry;
	int (*apply)(bool enable);
	bool enabled;
	bool driver_reports_state;
};

int lct_switch_register(struct lct_switch *sw, const char *name, umode_t mode,
			int (*apply)(bool), bool initial);
void lct_switch_unregister(struct lct_switch *sw);
int lct_switch_request(struct lct_switch *sw, bool enable);
ssize_t lct_read_number(char __user *buf, size_t size, loff_t *ppos, int value);
int lct_parse_number(const char __user *buf, size_t size, unsigned int max,
		     unsigned int *value);

#endif
