// SPDX-License-Identifier: GPL-2.0-only
/* Longcheer, wugang <wugang@longcheer.com>, 2025-03-05 17:34:43 */
#include "lct_tp_core.h"

#define TP_SELF_TEST_RETRY_COUNT	3

enum tp_test_result {
	TP_RESULT_UNKNOWN = 0,
	TP_RESULT_FAIL = 1,
	TP_RESULT_PASS = 2,
};

enum tp_test_cmd {
	TP_CMD_LONGCHEER_MMI = 0,
	TP_CMD_XIAOMI_I2C = 1,
	TP_CMD_XIAOMI_OPEN = 2,
	TP_CMD_XIAOMI_SHORT = 3,
	TP_CMD_INVALID,
};

static struct proc_dir_entry *test_entry;
static tp_selftest_callback_t test_callback;
static DEFINE_MUTEX(test_lock);
static enum tp_test_result test_result;

static enum tp_test_cmd parse_test_cmd(const char *cmd)
{
	if (sysfs_streq(cmd, "mmi"))
		return TP_CMD_LONGCHEER_MMI;
	/* Mist uses the same bus check for SPI and I2C. */
	if (sysfs_streq(cmd, "spi") || sysfs_streq(cmd, "i2c"))
		return TP_CMD_XIAOMI_I2C;
	if (sysfs_streq(cmd, "open"))
		return TP_CMD_XIAOMI_OPEN;
	if (sysfs_streq(cmd, "short"))
		return TP_CMD_XIAOMI_SHORT;
	return TP_CMD_INVALID;
}

static enum tp_test_result run_selftest(enum tp_test_cmd cmd)
{
	int retry, ret;

	for (retry = 0; retry < TP_SELF_TEST_RETRY_COUNT; retry++) {
		ret = test_callback(cmd);
		if (ret == TP_RESULT_PASS)
			return TP_RESULT_PASS;
	}
	return ret == TP_RESULT_FAIL ? TP_RESULT_FAIL : TP_RESULT_UNKNOWN;
}

static ssize_t tp_selftest_read(struct file *file, char __user *buf,
				size_t size, loff_t *ppos)
{
	return lct_read_number(buf, size, ppos, READ_ONCE(test_result));
}

static ssize_t tp_selftest_write(struct file *file, const char __user *buf,
				 size_t size, loff_t *ppos)
{
	char cmd_buf[16];
	enum tp_test_cmd cmd;
	enum tp_test_result result;

	if (!size || size >= sizeof(cmd_buf))
		return -EINVAL;
	if (copy_from_user(cmd_buf, buf, size))
		return -EFAULT;
	cmd_buf[size] = '\0';
	cmd = parse_test_cmd(cmd_buf);
	if (cmd == TP_CMD_INVALID)
		return -EINVAL;
	if (!mutex_trylock(&test_lock))
		return -EBUSY;

	result = run_selftest(cmd);
	WRITE_ONCE(test_result, result);
	mutex_unlock(&test_lock);
	return size;
}

static const struct proc_ops tp_selftest_fops = {
	.proc_read = tp_selftest_read,
	.proc_write = tp_selftest_write,
};

int init_lct_tp_selftest(tp_selftest_callback_t callback)
{
	int ret = 0;

	if (!callback)
		return -EINVAL;
	mutex_lock(&lct_registration_lock);
	if (test_entry) {
		ret = -EBUSY;
		goto out;
	}
	test_callback = callback;
	WRITE_ONCE(test_result, TP_RESULT_UNKNOWN);
	test_entry = proc_create("tp_selftest", 0666, NULL, &tp_selftest_fops);
	if (!test_entry) {
		test_callback = NULL;
		ret = -ENOMEM;
	}
out:
	mutex_unlock(&lct_registration_lock);
	return ret;
}
EXPORT_SYMBOL(init_lct_tp_selftest);

void uninit_lct_tp_selftest(void)
{
	mutex_lock(&lct_registration_lock);
	proc_remove(test_entry);
	test_entry = NULL;
	test_callback = NULL;
	mutex_unlock(&lct_registration_lock);
}
EXPORT_SYMBOL(uninit_lct_tp_selftest);
