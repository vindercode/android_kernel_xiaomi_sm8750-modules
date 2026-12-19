// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, wanghan <wanghan@longcheer.com>, 2018-08-17 17:34:43 */
#include "lct_tp_core.h"

#define MAX_SCREEN_ANGLE	360

static struct proc_dir_entry *grip_entry;
static DEFINE_MUTEX(grip_lock);
static set_screen_angle_callback set_angle;
static get_screen_angle_callback get_angle;
static int angle;

int set_tp_grip_area_angle(int screen_angle)
{
	int ret;

	if (screen_angle < 0 || screen_angle > MAX_SCREEN_ANGLE)
		return -EINVAL;

	mutex_lock(&grip_lock);
	ret = set_angle ? set_angle(screen_angle) : -ENODEV;
	if (!ret)
		WRITE_ONCE(angle, screen_angle);
	mutex_unlock(&grip_lock);
	return ret;
}
EXPORT_SYMBOL(set_tp_grip_area_angle);

int get_tp_grip_area_angle(void)
{
	if (!READ_ONCE(get_angle))
		return -ENODEV;
	return READ_ONCE(angle);
}
EXPORT_SYMBOL(get_tp_grip_area_angle);

static ssize_t lct_proc_tp_grip_area_read(struct file *file, char __user *buf,
					  size_t size, loff_t *ppos)
{
	int value;

	mutex_lock(&grip_lock);
	value = get_angle ? get_angle() : READ_ONCE(angle);
	if (value >= 0)
		WRITE_ONCE(angle, value);
	mutex_unlock(&grip_lock);
	if (value < 0)
		return value;
	return lct_read_number(buf, size, ppos, value);
}

static ssize_t lct_proc_tp_grip_area_write(struct file *file, const char __user *buf,
					   size_t size, loff_t *ppos)
{
	unsigned int value;
	int ret;

	ret = lct_parse_number(buf, size, MAX_SCREEN_ANGLE, &value);
	if (ret)
		return ret;
	ret = set_tp_grip_area_angle(value);
	if (ret)
		return ret < 0 ? ret : -EIO;
	return size;
}

static const struct proc_ops lct_proc_tp_grip_area_fops = {
	.proc_read = lct_proc_tp_grip_area_read,
	.proc_write = lct_proc_tp_grip_area_write,
};

int init_lct_tp_grip_area(set_screen_angle_callback set_fun,
			  get_screen_angle_callback get_fun)
{
	int ret = 0;

	if (!set_fun)
		return -EINVAL;
	mutex_lock(&lct_registration_lock);
	if (grip_entry) {
		ret = -EBUSY;
		goto out;
	}
	mutex_lock(&grip_lock);
	WRITE_ONCE(angle, 0);
	set_angle = set_fun;
	WRITE_ONCE(get_angle, get_fun);
	grip_entry = proc_create("tp_grip_area", 0666, NULL, &lct_proc_tp_grip_area_fops);
	if (!grip_entry) {
		set_angle = NULL;
		WRITE_ONCE(get_angle, NULL);
		ret = -ENOMEM;
	}
	mutex_unlock(&grip_lock);
out:
	mutex_unlock(&lct_registration_lock);
	return ret;
}
EXPORT_SYMBOL(init_lct_tp_grip_area);

void uninit_lct_tp_grip_area(void)
{
	mutex_lock(&lct_registration_lock);
	proc_remove(grip_entry);
	grip_entry = NULL;
	mutex_lock(&grip_lock);
	set_angle = NULL;
	WRITE_ONCE(get_angle, NULL);
	mutex_unlock(&grip_lock);
	mutex_unlock(&lct_registration_lock);
}
EXPORT_SYMBOL(uninit_lct_tp_grip_area);
