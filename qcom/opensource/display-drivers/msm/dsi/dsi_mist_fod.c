// SPDX-License-Identifier: GPL-2.0-only
// SPDX-FileCopyrightText: The LineageOS Project
/*
 * Mist panel and fingerprint interfaces adapted from Xiaomi mi_disp_file,
 * mi_disp_feature, mi_disp_lhbm, mi_disp_sysfs and mi_dsi_display.
 *
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2020 XiaoMi, Inc. All rights reserved.
 * Copyright (c) 2026 VinderCode
 */

#include <linux/cdev.h>
#include <linux/compat.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/kfifo.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>

#include "dsi_panel.h"
#include "dsi_mist_fod.h"
#include "dsi_mist_fod_abi.h"

#define FOD_LOW_BRIGHTNESS_CAPTURE	BIT(2)
#define LOCAL_HBM_UI_READY		BIT(3)

struct mist_fod_client {
	struct list_head node;
	wait_queue_head_t wait;
	DECLARE_KFIFO(events, struct mist_disp_event, 64);
	u32 subscriptions[2];
	bool disconnected;
};

/* Mist has one internal panel. Serialize its lifetime and LHBM requests. */
static DEFINE_MUTEX(fod_lock);
static struct dsi_panel *fod_panel;
static struct mist_fod_client *fod_owner;
static struct class *fod_class;
static struct cdev *fod_cdev;
static dev_t fod_devt;
static u32 delay_frames;
static u32 ready_state;

/* Panel callbacks already hold panel_lock and must never acquire fod_lock. */
static DEFINE_SPINLOCK(event_lock);
static LIST_HEAD(fod_clients);

static void fod_notify(u32 type, u32 value)
{
	struct mist_disp_event event = {
		.type = type,
		.length = sizeof(event),
		.value = value,
	};
	struct mist_fod_client *client;

	spin_lock(&event_lock);
	list_for_each_entry(client, &fod_clients, node) {
		if (!(client->subscriptions[0] & BIT(type)) || client->disconnected)
			continue;
		if (kfifo_is_full(&client->events))
			kfifo_skip(&client->events);
		kfifo_put(&client->events, event);
		wake_up_interruptible(&client->wait);
	}
	spin_unlock(&event_lock);
}

void dsi_mist_fod_backlight(struct dsi_panel *panel, u32 level)
{
	if (panel == READ_ONCE(fod_panel))
		fod_notify(MI_DISP_EVENT_BACKLIGHT, level);
}

void dsi_mist_notify_power(struct dsi_panel *panel, u32 mode)
{
	if (panel == READ_ONCE(fod_panel))
		fod_notify(MI_DISP_EVENT_POWER, mode);
}

void dsi_mist_notify_fps(struct dsi_panel *panel, u32 fps)
{
	if (panel == READ_ONCE(fod_panel))
		fod_notify(MI_DISP_EVENT_FPS, fps);
}

void dsi_mist_fod_blank(struct dsi_panel *panel)
{
	lockdep_assert_held(&panel->panel_lock);
	if (panel == READ_ONCE(fod_panel) && ready_state) {
		ready_state = 0;
		fod_notify(MI_DISP_EVENT_FOD, 0);
	}
}

static void fod_ready(struct work_struct *work)
{
	/* Unbind drains this work before releasing the panel. */
	struct dsi_panel *panel = fod_panel;

	mutex_lock(&panel->panel_lock);
	if (ready_state && dsi_panel_initialized(panel) &&
	    !atomic_read(&panel->esd_recovery_pending))
		fod_notify(MI_DISP_EVENT_FOD, ready_state);
	mutex_unlock(&panel->panel_lock);
}

static DECLARE_DELAYED_WORK(ready_work, fod_ready);

static int fod_set_lhbm(struct mist_fod_client *client, u32 value)
{
	struct dsi_panel *panel = fod_panel;
	enum dsi_cmd_set_type type;
	bool lp, on;
	u32 fps;
	int rc;

	lockdep_assert_held(&fod_lock);
	if (value > LHBM_WHITE_110NIT)
		return -EOPNOTSUPP;

	cancel_delayed_work_sync(&ready_work);
	mutex_lock(&panel->panel_lock);
	if (!panel->cur_mode || !panel->cur_mode->timing.refresh_rate) {
		rc = -EAGAIN;
		goto out;
	}

	fps = panel->cur_mode->timing.refresh_rate;
	lp = panel->power_mode == SDE_MODE_DPMS_LP1 || panel->power_mode == SDE_MODE_DPMS_LP2;
	on = value == LHBM_WHITE_1000NIT || value == LHBM_WHITE_110NIT;
	if (!on)
		type = DSI_CMD_SET_LHBM_OFF_TO_NORMAL;
	else if (value == LHBM_WHITE_1000NIT)
		type = lp ? DSI_CMD_SET_LHBM_HLPM_WHITE_1000NIT :
			    DSI_CMD_SET_LHBM_NORMAL_WHITE_1000NIT;
	else
		type = lp ? DSI_CMD_SET_LHBM_HLPM_WHITE_110NIT :
			    DSI_CMD_SET_LHBM_NORMAL_WHITE_110NIT;

	rc = dsi_panel_tx_lhbm_locked(panel, type);
	if (rc)
		goto out;

	if (on) {
		fod_owner = client;
		ready_state = LOCAL_HBM_UI_READY;
		if (value == LHBM_WHITE_110NIT)
			ready_state |= FOD_LOW_BRIGHTNESS_CAPTURE;
		/* Allow for the partial timer tick when queuing the work. */
		schedule_delayed_work(&ready_work,
				      usecs_to_jiffies((USEC_PER_SEC / fps) * delay_frames) + 1);
	} else {
		fod_owner = NULL;
		ready_state = 0;
		fod_notify(MI_DISP_EVENT_FOD, 0);
	}
out:
	mutex_unlock(&panel->panel_lock);
	return rc;
}

static long fod_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct mist_fod_client *client = file->private_data;
	struct mist_disp_request req;
	int rc = 0;

	if (cmd != MI_DISP_IOCTL_REGISTER_EVENT && cmd != MI_DISP_IOCTL_DEREGISTER_EVENT &&
	    cmd != MI_DISP_IOCTL_SET_LOCAL_HBM)
		return -ENOTTY;
	if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
		return -EFAULT;
	if (req.disp_id >= ARRAY_SIZE(client->subscriptions))
		return -EINVAL;

	mutex_lock(&fod_lock);
	if (client->disconnected) {
		rc = -ENODEV;
	} else if (cmd == MI_DISP_IOCTL_SET_LOCAL_HBM) {
		rc = req.disp_id ? -ENODEV : fod_set_lhbm(client, req.value);
	} else if (req.value == MI_DISP_EVENT_FOD || req.value == MI_DISP_EVENT_BACKLIGHT ||
		   req.value == MI_DISP_EVENT_POWER || req.value == MI_DISP_EVENT_FPS) {
		spin_lock(&event_lock);
		if (cmd == MI_DISP_IOCTL_REGISTER_EVENT)
			client->subscriptions[req.disp_id] |= BIT(req.value);
		else
			client->subscriptions[req.disp_id] &= ~BIT(req.value);
		spin_unlock(&event_lock);
	} else {
		rc = -EOPNOTSUPP;
	}
	mutex_unlock(&fod_lock);
	return rc;
}

static __poll_t fod_poll(struct file *file, poll_table *wait)
{
	struct mist_fod_client *client = file->private_data;

	poll_wait(file, &client->wait, wait);
	if (READ_ONCE(client->disconnected))
		return EPOLLHUP;
	return kfifo_is_empty(&client->events) ? 0 : EPOLLIN | EPOLLRDNORM;
}

static ssize_t fod_read(struct file *file, char __user *buf, size_t count, loff_t *offset)
{
	struct mist_fod_client *client = file->private_data;
	struct mist_disp_event event;
	int rc;

	if (count < sizeof(event))
		return -EINVAL;

	for (;;) {
		if (READ_ONCE(client->disconnected))
			return -ENODEV;
		if (kfifo_out_spinlocked(&client->events, &event, 1, &event_lock))
			break;
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		rc = wait_event_interruptible(client->wait, READ_ONCE(client->disconnected) ||
					      !kfifo_is_empty(&client->events));
		if (rc)
			return rc;
	}
	if (copy_to_user(buf, &event, sizeof(event)))
		return -EFAULT;
	return sizeof(event);
}

static int fod_open(struct inode *inode, struct file *file)
{
	struct mist_fod_client *client;

	client = kzalloc(sizeof(*client), GFP_KERNEL);
	if (!client)
		return -ENOMEM;
	INIT_KFIFO(client->events);
	init_waitqueue_head(&client->wait);

	mutex_lock(&fod_lock);
	if (!fod_panel || inode->i_cdev != fod_cdev) {
		mutex_unlock(&fod_lock);
		kfree(client);
		return -ENODEV;
	}
	file->private_data = client;
	spin_lock(&event_lock);
	list_add_tail(&client->node, &fod_clients);
	spin_unlock(&event_lock);
	mutex_unlock(&fod_lock);
	return stream_open(inode, file);
}

static int fod_release(struct inode *inode, struct file *file)
{
	struct mist_fod_client *client = file->private_data;

	mutex_lock(&fod_lock);
	spin_lock(&event_lock);
	list_del(&client->node);
	spin_unlock(&event_lock);
	if (fod_owner == client) {
		fod_set_lhbm(client, LHBM_OFF_AUTH_STOP);
		fod_owner = NULL;
	}
	mutex_unlock(&fod_lock);
	kfree(client);
	return 0;
}

static const struct file_operations fod_fops = {
	.owner = THIS_MODULE,
	.open = fod_open,
	.release = fod_release,
	.unlocked_ioctl = fod_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
	.read = fod_read,
	.poll = fod_poll,
};

static ssize_t panel_info_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	const struct device_node *node = dev_get_drvdata(dev);
	const char *sep = strrchr(node->name, ',');

	/* Xiaomi's calibration files use the panel node name without the vendor prefix. */
	return sysfs_emit(buf, "panel_name=%s\n", sep ? sep + 1 : node->name);
}
static DEVICE_ATTR_RO(panel_info);

static struct attribute *mist_panel_attrs[] = {
	&dev_attr_panel_info.attr,
	NULL,
};
ATTRIBUTE_GROUPS(mist_panel);

int dsi_mist_fod_register(struct dsi_panel *panel)
{
	struct device *dev, *panel_dev;
	u32 frames;
	int rc;

	if (strcmp(panel->type, "primary") ||
	    !of_property_read_bool(panel->panel_of_node, "mi,local-hbm-enabled"))
		return 0;

	rc = of_property_read_u32(panel->panel_of_node,
				  "mi,local-hbm-ui-ready-delay-num-frame", &frames);
	if (rc || !frames || frames > U32_MAX / USEC_PER_SEC)
		return -EINVAL;

	mutex_lock(&fod_lock);
	if (fod_panel) {
		rc = -EBUSY;
		goto out;
	}
	fod_class = class_create("mi_display");
	if (IS_ERR(fod_class)) {
		rc = PTR_ERR(fod_class);
		goto out;
	}
	rc = alloc_chrdev_region(&fod_devt, 0, 1, "disp_feature");
	if (rc)
		goto destroy_class;
	fod_cdev = cdev_alloc();
	if (!fod_cdev) {
		rc = -ENOMEM;
		goto free_region;
	}
	fod_cdev->ops = &fod_fops;
	fod_cdev->owner = THIS_MODULE;
	rc = cdev_add(fod_cdev, fod_devt, 1);
	if (rc) {
		kobject_put(&fod_cdev->kobj);
		goto free_region;
	}

	dev = device_create(fod_class, NULL, fod_devt, NULL, "disp_feature");
	if (IS_ERR(dev)) {
		rc = PTR_ERR(dev);
		goto del_cdev;
	}

	panel_dev = device_create_with_groups(fod_class, dev, 0, panel->panel_of_node,
					      mist_panel_groups, "disp-DSI-0");
	if (IS_ERR(panel_dev)) {
		rc = PTR_ERR(panel_dev);
		device_destroy(fod_class, fod_devt);
		goto del_cdev;
	}
	delay_frames = frames;
	WRITE_ONCE(fod_panel, panel);
	goto out;

del_cdev:
	cdev_del(fod_cdev);
free_region:
	unregister_chrdev_region(fod_devt, 1);
destroy_class:
	class_destroy(fod_class);
out:
	mutex_unlock(&fod_lock);
	return rc;
}

void dsi_mist_fod_unregister(struct dsi_panel *panel)
{
	struct mist_fod_client *client;

	mutex_lock(&fod_lock);
	if (!fod_panel || panel != fod_panel)
		goto out;
	cancel_delayed_work_sync(&ready_work);
	mutex_lock(&panel->panel_lock);
	WRITE_ONCE(fod_panel, NULL);
	fod_owner = NULL;
	ready_state = 0;
	mutex_unlock(&panel->panel_lock);

	spin_lock(&event_lock);
	list_for_each_entry(client, &fod_clients, node) {
		WRITE_ONCE(client->disconnected, true);
		wake_up_interruptible(&client->wait);
	}
	spin_unlock(&event_lock);

	device_destroy(fod_class, 0);
	device_destroy(fod_class, fod_devt);
	cdev_del(fod_cdev);
	unregister_chrdev_region(fod_devt, 1);
	class_destroy(fod_class);
out:
	mutex_unlock(&fod_lock);
}
