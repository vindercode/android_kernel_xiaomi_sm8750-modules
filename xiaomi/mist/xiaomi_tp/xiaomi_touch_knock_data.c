// SPDX-License-Identifier: GPL-2.0-only
/*
 * Xiaomi touch knock interface from MiCode's Spinel kernel.
 * Adapted for Mist on 2026-12-21.
 */

#include <linux/miscdevice.h>
#include <linux/dma-mapping.h>
#include <linux/poll.h>
#include "xiaomi_touch_common.h"
#define KNOCK_RAW_DATA_SIZE PAGE_SIZE
#define KNOCK_NODE_NAME "xiaomi-touch-knock"
struct knock_data {
	struct miscdevice misc_dev;
	unsigned int *raw_data;
	dma_addr_t phy_base;
	wait_queue_head_t wait_data_complete_queue_head;
	int need_frame_count;
	bool has_data_update;
	void (*need_frame_count_change_listener)(int);
};
static struct knock_data knock_data;

void knock_data_notify(void)
{
	wake_up_interruptible(&knock_data.wait_data_complete_queue_head);
}
EXPORT_SYMBOL_GPL(knock_data_notify);

void update_knock_data(u8 *buf, int size, int frame_id)
{
	if (!knock_data.raw_data || !buf || size < 0 ||
	    size > KNOCK_RAW_DATA_SIZE)
		return;
	memcpy(knock_data.raw_data, buf, size);
	smp_store_release(&knock_data.has_data_update, true);
}
EXPORT_SYMBOL_GPL(update_knock_data);

void register_frame_count_change_listener(void *listener)
{
	knock_data.need_frame_count_change_listener = listener;
}
EXPORT_SYMBOL_GPL(register_frame_count_change_listener);

static ssize_t knock_data_read(struct file *file, char __user *buf,
			       size_t count, loff_t *pos)
{
	char tmp[16];
	int len = scnprintf(tmp, sizeof(tmp), "%d\n",
			    knock_data.need_frame_count);

	return simple_read_from_buffer(buf, count, pos, tmp, len);
}

static ssize_t knock_data_write(struct file *file, const char __user *buf,
				size_t count, loff_t *pos)
{
	char tmp[16];
	int frames;

	if (!count || count >= sizeof(tmp))
		return -EINVAL;
	if (copy_from_user(tmp, buf, count))
		return -EFAULT;
	tmp[count] = '\0';
	if (kstrtoint(tmp, 10, &frames))
		return -EINVAL;
	knock_data.need_frame_count = frames;
	if (knock_data.need_frame_count_change_listener)
		knock_data.need_frame_count_change_listener(frames);
	thp_send_cmd_to_hal(THP_KNOCK_FRAME_COUNT, frames);
	return count;
}

static long knock_data_ioctl(struct file *file, unsigned int cmd,
			     unsigned long arg)
{
	if (!cmd) {
		smp_store_release(&knock_data.has_data_update, true);
		knock_data_notify();
	}
	return 0;
}

static __poll_t knock_data_poll(struct file *file, poll_table *wait)
{
	poll_wait(file, &knock_data.wait_data_complete_queue_head, wait);
	if (xchg(&knock_data.has_data_update, false))
		return EPOLLIN | EPOLLRDNORM;
	return 0;
}

static int knock_data_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long size = vma->vm_end - vma->vm_start;

	if (!knock_data.raw_data || vma->vm_pgoff || size > KNOCK_RAW_DATA_SIZE)
		return -EINVAL;
	return remap_pfn_range(vma, vma->vm_start,
			       knock_data.phy_base >> PAGE_SHIFT, size,
			       vma->vm_page_prot);
}

static const struct file_operations xiaomi_knock_fops = {
	.owner = THIS_MODULE,
	.poll = knock_data_poll,
	.mmap = knock_data_mmap,
	.read = knock_data_read,
	.write = knock_data_write,
	.unlocked_ioctl = knock_data_ioctl,
};
int knock_node_init(void)
{
	int ret;

	init_waitqueue_head(&knock_data.wait_data_complete_queue_head);
	knock_data.raw_data = kzalloc(KNOCK_RAW_DATA_SIZE, GFP_KERNEL);
	if (!knock_data.raw_data)
		return -ENOMEM;
	knock_data.phy_base = virt_to_phys(knock_data.raw_data);
	knock_data.misc_dev.minor = MISC_DYNAMIC_MINOR;
	knock_data.misc_dev.name = KNOCK_NODE_NAME;
	knock_data.misc_dev.fops = &xiaomi_knock_fops;
	ret = misc_register(&knock_data.misc_dev);
	if (ret) {
		kfree(knock_data.raw_data);
		knock_data.raw_data = NULL;
	}
	return ret;
}

void knock_node_release(void)
{
	misc_deregister(&knock_data.misc_dev);
	kfree(knock_data.raw_data);
	knock_data.raw_data = NULL;
}
