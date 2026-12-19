// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, wanghan <wanghan@longcheer.com>, 2018-08-17 17:34:43 */
#include "lct_tp_core.h"

#define LCT_STRING_SIZE	64

struct lct_info {
	struct proc_dir_entry *entry;
	char text[LCT_STRING_SIZE];
};

static struct lct_info info;
static struct lct_info lockdown;
static DEFINE_MUTEX(info_lock);

static void lct_info_update(struct lct_info *item, const char *text)
{
	if (!text)
		return;

	mutex_lock(&info_lock);
	strscpy(item->text, text, sizeof(item->text));
	mutex_unlock(&info_lock);
}

static ssize_t lct_proc_tp_info_read(struct file *file, char __user *buf,
				     size_t size, loff_t *ppos)
{
	struct lct_info *item = pde_data(file_inode(file));
	char page[LCT_STRING_SIZE];

	mutex_lock(&info_lock);
	strscpy(page, item->text[0] ? item->text : "Unknown touchpad", sizeof(page));
	mutex_unlock(&info_lock);
	return simple_read_from_buffer(buf, size, ppos, page, strlen(page));
}

static const struct proc_ops lct_proc_tp_info_fops = {
	.proc_read = lct_proc_tp_info_read,
};

static int lct_info_register(struct lct_info *item, const char *name,
			     const char *initial)
{
	int ret = 0;

	mutex_lock(&lct_registration_lock);
	if (item->entry) {
		ret = -EBUSY;
		goto out;
	}

	lct_info_update(item, initial ?: "");
	item->entry = proc_create_data(name, 0444, NULL, &lct_proc_tp_info_fops, item);
	if (!item->entry)
		ret = -ENOMEM;
out:
	mutex_unlock(&lct_registration_lock);
	return ret;
}

static void lct_info_unregister(struct lct_info *item)
{
	mutex_lock(&lct_registration_lock);
	proc_remove(item->entry);
	item->entry = NULL;
	lct_info_update(item, "");
	mutex_unlock(&lct_registration_lock);
}

void update_lct_tp_info(char *tp_info_buf)
{
	lct_info_update(&info, tp_info_buf);
}
EXPORT_SYMBOL(update_lct_tp_info);

int init_lct_tp_info(char *tp_info_buf)
{
	return lct_info_register(&info, "tp_info", tp_info_buf);
}
EXPORT_SYMBOL(init_lct_tp_info);

void uninit_lct_tp_info(void)
{
	lct_info_unregister(&info);
}
EXPORT_SYMBOL(uninit_lct_tp_info);

void update_lct_tp_lockdown_info(char *tp_lockdown_info_buf)
{
	lct_info_update(&lockdown, tp_lockdown_info_buf);
}
EXPORT_SYMBOL(update_lct_tp_lockdown_info);

int init_lct_tp_lockdown_info(void)
{
	return lct_info_register(&lockdown, "tp_lockdown_info", NULL);
}
EXPORT_SYMBOL(init_lct_tp_lockdown_info);

void uninit_lct_tp_lockdown_info(void)
{
	lct_info_unregister(&lockdown);
}
EXPORT_SYMBOL(uninit_lct_tp_lockdown_info);
