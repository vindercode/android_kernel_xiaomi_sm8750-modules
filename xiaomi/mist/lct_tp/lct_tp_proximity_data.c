// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, hongmo <hongmo@longcheer.com>, 2023-07-25 17:34:43 */
#include "lct_tp_core.h"

#define PROXIMITY_DATA_MAX	3

static struct proc_dir_entry *data_entry;
static int tp_proximity_data;

void update_lct_tp_proximity_data(int value)
{
	if (value >= 0 && value <= PROXIMITY_DATA_MAX)
		WRITE_ONCE(tp_proximity_data, value);
}
EXPORT_SYMBOL(update_lct_tp_proximity_data);

static ssize_t lct_proc_tp_proximity_data_read(struct file *file, char __user *buf,
					       size_t size, loff_t *ppos)
{
	return lct_read_number(buf, size, ppos, READ_ONCE(tp_proximity_data));
}

static ssize_t lct_proc_tp_proximity_data_write(struct file *file, const char __user *buf,
						size_t size, loff_t *ppos)
{
	unsigned int value;
	int ret;

	ret = lct_parse_number(buf, size, PROXIMITY_DATA_MAX, &value);
	if (ret)
		return ret;
	update_lct_tp_proximity_data(value);
	return size;
}

/* Allow readers to rewind an open proximity file between samples. */
static loff_t lct_proc_tp_proximity_data_lseek(struct file *file, loff_t offset,
					       int whence)
{
	if (whence != SEEK_SET && whence != SEEK_CUR)
		return -EINVAL;
	return default_llseek(file, offset, whence);
}

static const struct proc_ops lct_proc_tp_proximity_data_fops = {
	.proc_read = lct_proc_tp_proximity_data_read,
	.proc_write = lct_proc_tp_proximity_data_write,
	.proc_lseek = lct_proc_tp_proximity_data_lseek,
};

int init_lct_tp_proximity_data(void)
{
	int ret = 0;

	mutex_lock(&lct_registration_lock);
	if (data_entry) {
		ret = -EBUSY;
		goto out;
	}
	WRITE_ONCE(tp_proximity_data, 0);
	data_entry = proc_create("tp_proximity_data", 0666, NULL,
				 &lct_proc_tp_proximity_data_fops);
	if (!data_entry)
		ret = -ENOMEM;
out:
	mutex_unlock(&lct_registration_lock);
	return ret;
}
EXPORT_SYMBOL(init_lct_tp_proximity_data);

void uninit_lct_tp_proximity_data(void)
{
	mutex_lock(&lct_registration_lock);
	proc_remove(data_entry);
	data_entry = NULL;
	WRITE_ONCE(tp_proximity_data, 0);
	mutex_unlock(&lct_registration_lock);
}
EXPORT_SYMBOL(uninit_lct_tp_proximity_data);
