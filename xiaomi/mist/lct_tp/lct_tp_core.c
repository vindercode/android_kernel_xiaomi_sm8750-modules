// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, wugang <wugang@longcheer.com>, 2025-03-05 17:34:43 */
/*
 * Longcheer touchpad core, adapted from MiCode/SPRD_kernel_module
 * d7b2f01c32263bae74ee3628145243850fe771e5, kernel5.15/touchscreen/lct_tp.
 * Use the Qualcomm interfaces shared by the two Mist SPI controllers.
 */
#include <linux/of.h>

#include "lct_tp_core.h"

DEFINE_MUTEX(lct_registration_lock);
static DEFINE_MUTEX(request_lock);

int lcm_compatibility_check(const char *expected_lcm)
{
	struct device_node *chosen;
	const char *args;
	int ret = -ENODEV;

	if (!expected_lcm || !*expected_lcm)
		return -EINVAL;

	chosen = of_find_node_by_path("/chosen");
	if (!chosen)
		return -ENODEV;
	if (!of_property_read_string(chosen, "bootargs", &args) &&
	    strstr(args, expected_lcm))
		ret = 0;
	of_node_put(chosen);
	return ret;
}
EXPORT_SYMBOL(lcm_compatibility_check);

ssize_t lct_read_number(char __user *buf, size_t size, loff_t *ppos, int value)
{
	char page[16];
	int len = scnprintf(page, sizeof(page), "%d\n", value);

	return simple_read_from_buffer(buf, size, ppos, page, len);
}

int lct_parse_number(const char __user *buf, size_t size, unsigned int max,
		     unsigned int *value)
{
	int ret;

	if (!size || size > 16)
		return -EINVAL;
	ret = kstrtouint_from_user(buf, size, 10, value);
	if (ret)
		return ret;
	return *value > max ? -EINVAL : 0;
}

static ssize_t lct_switch_read(struct file *file, char __user *buf, size_t size,
			       loff_t *ppos)
{
	struct lct_switch *sw = pde_data(file_inode(file));

	return lct_read_number(buf, size, ppos, READ_ONCE(sw->enabled));
}

/*
 * Serialize requests to the active controller. Gesture and proximity
 * callbacks report the resulting state while holding the controller mutex.
 * Those reports must never take request_lock or dispatch another request.
 */
int lct_switch_request(struct lct_switch *sw, bool enable)
{
	int ret = 0;

	mutex_lock(&request_lock);
	if (!sw->apply) {
		ret = -ENODEV;
	} else if (READ_ONCE(sw->enabled) != enable) {
		ret = sw->apply(enable);
		if (!ret && !sw->driver_reports_state)
			WRITE_ONCE(sw->enabled, enable);
	}
	mutex_unlock(&request_lock);
	return ret;
}

static ssize_t lct_switch_write(struct file *file, const char __user *buf,
				size_t size, loff_t *ppos)
{
	struct lct_switch *sw = pde_data(file_inode(file));
	unsigned int value;
	int ret;

	ret = lct_parse_number(buf, size, 1, &value);
	if (ret)
		return ret;
	ret = lct_switch_request(sw, value);
	if (ret)
		return ret < 0 ? ret : -EIO;
	return size;
}

static const struct proc_ops lct_switch_ops = {
	.proc_read = lct_switch_read,
	.proc_write = lct_switch_write,
};

int lct_switch_register(struct lct_switch *sw, const char *name, umode_t mode,
			int (*apply)(bool), bool initial)
{
	int ret = 0;

	if (!apply)
		return -EINVAL;

	mutex_lock(&lct_registration_lock);
	if (sw->entry) {
		ret = -EBUSY;
		goto out;
	}
	mutex_lock(&request_lock);
	WRITE_ONCE(sw->enabled, initial);
	sw->apply = apply;
	sw->entry = proc_create_data(name, mode, NULL, &lct_switch_ops, sw);
	if (!sw->entry) {
		sw->apply = NULL;
		WRITE_ONCE(sw->enabled, false);
		ret = -ENOMEM;
	}
	mutex_unlock(&request_lock);
out:
	mutex_unlock(&lct_registration_lock);
	return ret;
}

void lct_switch_unregister(struct lct_switch *sw)
{
	mutex_lock(&lct_registration_lock);
	proc_remove(sw->entry);
	sw->entry = NULL;
	mutex_lock(&request_lock);
	sw->apply = NULL;
	WRITE_ONCE(sw->enabled, false);
	mutex_unlock(&request_lock);
	mutex_unlock(&lct_registration_lock);
}

static void __exit lct_tp_core_exit(void)
{
	uninit_lct_tp_work();
	uninit_lct_tp_gesture();
	uninit_lct_tp_proximity_switch();
	uninit_lct_tp_proximity_data();
	uninit_lct_tp_selftest();
	uninit_lct_tp_lockdown_info();
	uninit_lct_tp_info();
	uninit_lct_tp_grip_area();
}
module_exit(lct_tp_core_exit);

MODULE_DESCRIPTION("Longcheer Touchpad Driver Core");
MODULE_LICENSE("GPL");
