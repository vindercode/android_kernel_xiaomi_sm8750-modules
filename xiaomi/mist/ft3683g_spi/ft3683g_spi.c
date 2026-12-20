// SPDX-License-Identifier: GPL-2.0-only
/*
 * Xiaomi Mist FT3610 on GENI SPI. The production module name is ft3683g_spi.
 * Copyright (c) 2012-2020, FocalTech Systems, Ltd., all rights reserved.
 *
 * Adapted from the FocalTech Driver Team's SPI v2 transport (Transsion
 * 4ddc286c5964) and FT3610 reports (LineageOS Sony 13dabf54e796).
 * Xiaomi gesture and FOD protocol reference: tanzanite 1c37f438404c.
 */
#include <linux/completion.h>
#include <linux/crc-ccitt.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/hardware_info.h>
#include <linux/input/mt.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/power_supply.h>
#include <linux/soc/qcom/panel_event_notifier.h>
#include <linux/spi/spi.h>
#include <asm/unaligned.h>

#include "ft3610.h"
#include "mist_touch.h"

#define FTS_ID			0x5572
#define FTS_DATA		0x01
#define FTS_ID_H		0xa3
#define FTS_ID_L		0x9f
#define FTS_FW_VERSION		0xa6
#define FTS_CHARGER		0x8b
#define FTS_PALM		0x9a
#define FTS_PALM_STATE		0x9b
#define FTS_PROXIMITY		0xb0
#define FTS_PRE_RESET		0xb6
#define FTS_POWER		0xa5
#define FTS_SLEEP		0x03
#define FTS_WAKE_MASK		0xcf
#define FTS_WAKE_TAP		BIT(0)
#define FTS_WAKE_FOD		BIT(1)
#define FTS_GESTURE		0xd0
#define FTS_GESTURE_DATA	0xd3
#define FTS_FOD_INACTIVE	100
#define FTS_FOD_DATA		0xe1
#define FTS_FOD_KEY		0x152
#define FTS_READ_CRC		0xa0
#define FTS_STATUS_ERROR	0xa0
#define FTS_DATA_OFFSET		7
#define FTS_FRAME_LEN		(FTS_DATA_OFFSET + FTS_REPORT_LEN + 2)

enum mist_touch_mode {
	MIST_FOD = 10,
	MIST_AOD = 11,
	MIST_DOUBLETAP = 14,
	MIST_NONUI = 17,
	MIST_DISPLAY = 19,
};

struct mist_fts {
	struct spi_device *spi;
	struct input_dev *input;
	struct gpio_desc *avdd, *iovdd, *reset;
	struct drm_panel *panel;
	void *cookie;
	struct notifier_block usb_nb;
	struct completion bus_ready;
	struct work_struct usb_work;
	struct delayed_work panel_work;
	u8 retries;
	unsigned int slots, xmax, ymax;
	int irq, proximity_state;
	bool panel_off, sleeping, gestures, pm_suspended, wake_armed, pm_pending;
	bool proximity, proximity_active, palm, charging, fod_down;
	int doubletap, aod, fod, nonui;
	char info[64];
	/* spi_sync() requires DMA-safe buffers, even for a one-byte read. */
	u8 tx[FTS_FRAME_LEN] ____cacheline_aligned;
	u8 rx[FTS_FRAME_LEN] ____cacheline_aligned;
};

/* The two vendor APIs have no per-callback context. Serialize their lifetime
 * with the panel callback, the IRQ thread and all SPI transactions.
 */
static DEFINE_MUTEX(fts_lock);
static struct mist_fts *primary;

static int fts_transfer(struct mist_fts *ts, u8 reg, u8 *data, size_t len, bool read)
{
	struct spi_transfer xfer = {
		.tx_buf = ts->tx,
		.rx_buf = ts->rx,
		.len = FTS_DATA_OFFSET + len + (read ? 2 : 0),
	};
	u8 *payload = ts->rx + FTS_DATA_OFFSET;
	int ret, i;

	if (!len || len > FTS_REPORT_LEN)
		return -EINVAL;
	memset(ts->tx, 0, xfer.len);
	ts->tx[0] = reg;
	ts->tx[1] = read ? FTS_READ_CRC : 0;
	put_unaligned_be16(len, ts->tx + 2);
	if (!read)
		memcpy(ts->tx + FTS_DATA_OFFSET, data, len);

	for (i = 0; i < 3; i++) {
		ret = spi_sync_transfer(ts->spi, &xfer, 1);
		usleep_range(150, 200);
		if (ret)
			continue;
		if (ts->rx[3] & FTS_STATUS_ERROR) {
			ret = -EIO;
			continue;
		}
		if (!read)
			return 0;
		if (crc_ccitt(0xffff, payload, len) != get_unaligned_le16(payload + len)) {
			ret = -EBADMSG;
			continue;
		}
		memcpy(data, payload, len);
		return 0;
	}
	return ret;
}

static int fts_write(struct mist_fts *ts, u8 reg, u8 value)
{
	return fts_transfer(ts, reg, &value, 1, false);
}

static int fts_read(struct mist_fts *ts, u8 reg, u8 *data, size_t len)
{
	return fts_transfer(ts, reg, data, len, true);
}

static int fts_identify(struct mist_fts *ts)
{
	u8 id[2];
	int i, ret;

	for (i = 0; i < 5; i++) {
		ret = fts_read(ts, FTS_ID_H, id, 1);
		if (!ret)
			ret = fts_read(ts, FTS_ID_L, id + 1, 1);
		if (!ret && get_unaligned_be16(id) == FTS_ID)
			return 0;
		msleep(20);
	}
	return ret ?: -ENODEV;
}

static void fts_fod_key(struct mist_fts *ts, bool pressed)
{
	if (pressed != ts->fod_down) {
		ts->fod_down = pressed;
		input_report_key(ts->input, FTS_FOD_KEY, pressed);
		update_fod_press_status(pressed);
	}
}

static void fts_sync(struct mist_fts *ts)
{
	input_mt_sync_frame(ts->input);
	input_sync(ts->input);
}

static void fts_release(struct mist_fts *ts)
{
	fts_fod_key(ts, false);
	fts_sync(ts);
}

static void fts_contact(struct mist_fts *ts, int slot, const struct fts_contact *p,
			bool fod)
{
	struct input_dev *input = ts->input;

	input_mt_slot(input, slot);
	input_mt_report_slot_state(input, MT_TOOL_FINGER, true);
	input_report_abs(input, ABS_MT_POSITION_X, p->x);
	input_report_abs(input, ABS_MT_POSITION_Y, p->y);
	input_report_abs(input, ABS_MT_TOUCH_MAJOR, p->major);
	input_report_abs(input, ABS_MT_TOUCH_MINOR, p->minor);
	input_report_abs(input, ABS_MT_WIDTH_MAJOR, fod ? 100 : 0);
	input_report_abs(input, ABS_MT_WIDTH_MINOR, fod ? 100 : 0);
}

static bool fts_fod_enabled(struct mist_fts *ts)
{
	return ts->fod > 0 && ts->fod != FTS_FOD_INACTIVE;
}

static void fts_wake_event(struct mist_fts *ts, const u8 *fod)
{
	u8 gesture[26];
	int key;

	if (fts_fod_enabled(ts) && fod[1] == 0x26 && ts->nonui != 2) {
		struct fts_contact p = {
			.x = get_unaligned_be16(fod + 4),
			.y = get_unaligned_be16(fod + 6),
			.major = fod[3],
			.minor = fod[3],
		};

		if (fod[8]) {
			fts_release(ts);
		} else if (fod[0] < ts->slots && p.x <= ts->xmax && p.y <= ts->ymax) {
			fts_contact(ts, fod[0], &p, true);
			fts_fod_key(ts, true);
			fts_sync(ts);
		}
		return;
	}
	if (fts_read(ts, FTS_GESTURE_DATA, gesture, sizeof(gesture)))
		return;
	if (gesture[0] == 0x24 && ts->doubletap)
		key = KEY_WAKEUP;
	else if (gesture[0] == 0x25 && ts->aod)
		key = KEY_GOTO;
	else
		return;
	input_report_key(ts->input, key, 1);
	input_sync(ts->input);
	input_report_key(ts->input, key, 0);
	input_sync(ts->input);
}

static void fts_report_proximity(struct mist_fts *ts, u8 status)
{
	int state;

	/* The first report byte is also the proximity status register. */
	if (!ts->proximity || (status & 15) || status > 0x30)
		return;
	state = status >> 4;
	if ((state == 1 || state == 2) && touch_factory_enable())
		state = 3;
	if (state != ts->proximity_state) {
		update_lct_tp_proximity_data(state);
		ts->proximity_state = state;
	}
}

static bool fts_wake_on_irq(struct mist_fts *ts)
{
	return !ts->sleeping && (ts->gestures || (ts->panel_off && ts->proximity));
}

static irqreturn_t fts_irq(int irq, void *priv)
{
	struct mist_fts *ts = priv;
	struct fts_contact points[FTS_SLOTS];
	u8 report[FTS_REPORT_LEN], fod[9] = {};
	u8 status;
	int active, i, ret;
	bool press;

	mutex_lock(&fts_lock);
	if (primary != ts || ts->sleeping)
		goto done;
	if (fts_wake_on_irq(ts))
		pm_wakeup_event(&ts->spi->dev, 500);
	if (ts->pm_suspended) {
		/* IRQ delivery can precede the SPI controller's resume. */
		mutex_unlock(&fts_lock);
		if (!wait_for_completion_timeout(&ts->bus_ready, msecs_to_jiffies(1000)))
			return IRQ_HANDLED;
		mutex_lock(&fts_lock);
		if (primary != ts || ts->pm_suspended || ts->sleeping)
			goto done;
	}
	if (ts->panel_off && ts->proximity) {
		ret = fts_read(ts, FTS_DATA, &status, 1);
		if (ret)
			goto error;
		fts_report_proximity(ts, status);
		goto done;
	}
	ret = fts_read(ts, FTS_DATA, report, sizeof(report));
	if (ret)
		goto error;
	/* A failed auxiliary read must never suppress normal coordinates. */
	if (fts_read(ts, FTS_FOD_DATA, fod, sizeof(fod)))
		fod[1] = 0;
	if (ts->gestures) {
		fts_wake_event(ts, fod);
		goto done;
	}
	if (get_unaligned_le32(report + 1) == U32_MAX) {
		fts_release(ts);
		mod_delayed_work(system_wq, &ts->panel_work, msecs_to_jiffies(50));
		goto done;
	}
	fts_report_proximity(ts, report[0]);
	if (ts->palm && !fts_read(ts, FTS_PALM_STATE, &status, 1) && status <= 1)
		update_palm_sensor_value(status);
	active = fts_decode(report, sizeof(report), points, ts->slots, ts->xmax, ts->ymax);
	if (active == -ENODATA)
		goto done;
	if (active < 0) {
		ret = active;
		goto error;
	}
	press = fts_fod_enabled(ts) && fod[1] == 0x26 && !fod[8] &&
		fod[0] < ts->slots && (active & BIT(fod[0]));
	for (i = 0; i < ts->slots; i++)
		if (active & BIT(i))
			fts_contact(ts, i, &points[i], press && i == fod[0]);
	fts_fod_key(ts, press);
	fts_sync(ts);
	goto done;
error:
	dev_warn_ratelimited(&ts->spi->dev, "touch report failed: %d\n", ret);
	fts_release(ts);
done:
	mutex_unlock(&fts_lock);
	return IRQ_HANDLED;
}

static int fts_write_proximity(struct mist_fts *ts)
{
	int ret = fts_write(ts, FTS_PROXIMITY, ts->proximity);

	if (!ret)
		ts->proximity_active = ts->proximity;
	return ret;
}

static int fts_restore(struct mist_fts *ts)
{
	int ret;

	ret = fts_write(ts, FTS_CHARGER, ts->charging);
	if (!ret)
		ret = fts_write_proximity(ts);
	if (!ret)
		ret = fts_write(ts, FTS_PALM, ts->palm ? 5 : 0);
	return ret;
}

static int fts_wake_mask(struct mist_fts *ts, u8 mask)
{
	u8 old, value;
	int ret;

	ret = fts_read(ts, FTS_WAKE_MASK, &old, 1);
	if (ret)
		return ret;
	value = (old & ~(FTS_WAKE_TAP | FTS_WAKE_FOD)) | mask;
	return value == old ? 0 : fts_write(ts, FTS_WAKE_MASK, value);
}

static int fts_enable_gestures(struct mist_fts *ts, u8 mask)
{
	static const u8 regs[] = { 0xd1, 0xd2, 0xd5, 0xd6, 0xd7, 0xd8 };
	int ret, i;
	u8 value;

	ret = fts_wake_mask(ts, mask);
	for (i = 0; !ret && i < ARRAY_SIZE(regs); i++)
		ret = fts_write(ts, regs[i], 0xff);
	if (!ret)
		ret = fts_write(ts, FTS_GESTURE, 1);
	if (ret)
		return ret;
	usleep_range(1000, 1500);
	ret = fts_read(ts, FTS_GESTURE, &value, 1);
	if (ret)
		return ret;
	return value == 1 ? 0 : -EIO;
}

/* Both power rails remain enabled when the panel sleeps. */
static int fts_apply_panel(struct mist_fts *ts)
{
	u8 mask = fts_fod_enabled(ts) ? FTS_WAKE_FOD : 0;
	int ret;

	if (ts->pm_suspended) {
		ts->pm_pending = true;
		return 0;
	}
	if (ts->panel_off && (ts->doubletap || ts->aod))
		mask |= FTS_WAKE_TAP;
	if (ts->sleeping && ts->panel_off && !mask && !ts->proximity)
		return 0;

	if (ts->sleeping ||
	    (ts->gestures && (!ts->panel_off || !mask || ts->proximity))) {
		/* FT3610 pre-reset command. Reset even if the sleeping IC is silent. */
		if (fts_write(ts, FTS_PRE_RESET, 1))
			dev_dbg(&ts->spi->dev, "pre-reset command failed\n");
		usleep_range(20000, 22000);
		gpiod_set_value_cansleep(ts->reset, 1);
		usleep_range(2000, 4000);
		gpiod_set_value_cansleep(ts->reset, 0);
		msleep(50);
		ret = fts_identify(ts);
		if (ret)
			return ret;
		if (ts->sleeping)
			enable_irq(ts->irq);
		ts->sleeping = false;
		ts->gestures = false;
		ts->proximity_active = false;
	}
	if (!ts->panel_off) {
		ret = fts_restore(ts);
		return ret ?: fts_wake_mask(ts, mask);
	}

	fts_release(ts);
	if (ts->proximity_active != ts->proximity) {
		ret = fts_write_proximity(ts);
		if (ret)
			return ret;
	}
	if (ts->palm) {
		update_palm_sensor_value(0);
		ret = fts_write(ts, FTS_PALM, 0);
		if (ret)
			return ret;
	}
	/* Keep scanning for Far while proximity has blanked the display. */
	if (ts->proximity)
		return 0;
	if (mask) {
		ret = fts_enable_gestures(ts, mask);
		if (!ret)
			ts->gestures = true;
		return ret;
	}

	ret = fts_wake_mask(ts, 0);
	if (ret)
		return ret;
	/* The threaded IRQ also takes fts_lock. */
	disable_irq_nosync(ts->irq);
	ret = fts_write(ts, FTS_POWER, FTS_SLEEP);
	if (ret)
		enable_irq(ts->irq);
	else
		ts->sleeping = true;
	return ret;
}

static void fts_panel_work(struct work_struct *work)
{
	struct mist_fts *ts = container_of(to_delayed_work(work), struct mist_fts, panel_work);
	int ret;

	mutex_lock(&fts_lock);
	if (primary == ts) {
		ret = fts_apply_panel(ts);
		if (ret && ts->retries < 2) {
			ts->retries++;
			mod_delayed_work(system_wq, &ts->panel_work, msecs_to_jiffies(100));
		} else if (ret) {
			dev_err(&ts->spi->dev, "panel restore failed: %d\n", ret);
		}
	}
	mutex_unlock(&fts_lock);
}

static int fts_display(struct mist_fts *ts, bool off)
{
	int ret;

	if (ts->panel_off == off)
		return 0;
	ts->panel_off = off;
	ts->retries = 0;
	if (!off) {
		/* Keep the long reset and identification delay off the DRM callback. */
		fts_release(ts);
		mod_delayed_work(system_wq, &ts->panel_work, 0);
		return 0;
	}
	cancel_delayed_work(&ts->panel_work);
	ret = fts_apply_panel(ts);
	if (ret) {
		dev_warn(&ts->spi->dev, "panel transition failed: %d\n", ret);
		mod_delayed_work(system_wq, &ts->panel_work, msecs_to_jiffies(100));
	}
	return ret;
}

static void fts_panel_event(enum panel_event_notifier_tag tag,
			    struct panel_event_notification *event, void *priv)
{
	bool off;

	if (tag != PANEL_EVENT_NOTIFICATION_PRIMARY || !event)
		return;
	switch (event->notif_type) {
	case DRM_PANEL_EVENT_BLANK:
		if (!event->notif_data.early_trigger)
			return;
		off = true;
		break;
	case DRM_PANEL_EVENT_BLANK_LP:
	case DRM_PANEL_EVENT_UNBLANK:
		if (event->notif_data.early_trigger)
			return;
		off = event->notif_type == DRM_PANEL_EVENT_BLANK_LP;
		break;
	default:
		return;
	}
	mutex_lock(&fts_lock);
	if (primary && primary == priv && primary->panel == event->panel)
		fts_display(primary, off);
	mutex_unlock(&fts_lock);
}

static void fts_usb_work(struct work_struct *work)
{
	struct mist_fts *ts = container_of(work, struct mist_fts, usb_work);
	union power_supply_propval online;
	struct power_supply *usb;
	int ret;

	usb = power_supply_get_by_name("usb");
	if (!usb)
		return;
	ret = power_supply_get_property(usb, POWER_SUPPLY_PROP_ONLINE, &online);
	power_supply_put(usb);
	if (ret)
		return;
	mutex_lock(&fts_lock);
	if (primary == ts && ts->charging != !!online.intval) {
		if (!ts->panel_off && !ts->sleeping && !ts->gestures && !ts->pm_suspended)
			ret = fts_write(ts, FTS_CHARGER, !!online.intval);
		if (!ret)
			ts->charging = !!online.intval;
	}
	mutex_unlock(&fts_lock);
}

static int fts_usb_changed(struct notifier_block *nb, unsigned long event, void *data)
{
	struct mist_fts *ts = container_of(nb, struct mist_fts, usb_nb);
	struct power_supply *psy = data;

	if (event == PSY_EVENT_PROP_CHANGED && psy && !strcmp(psy->desc->name, "usb"))
		schedule_work(&ts->usb_work);
	return NOTIFY_OK;
}

static int fts_proximity(bool enabled)
{
	struct mist_fts *ts;
	bool previous;
	int ret = -ENODEV;

	mutex_lock(&fts_lock);
	ts = primary;
	if (!ts)
		goto out;

	previous = ts->proximity;
	ts->proximity = enabled;
	if (ts->panel_off || ts->sleeping || ts->gestures || ts->pm_suspended)
		ret = fts_apply_panel(ts);
	else
		ret = fts_write_proximity(ts);
	if (ret) {
		ts->proximity = previous;
		ts->retries = 0;
		mod_delayed_work(system_wq, &ts->panel_work, msecs_to_jiffies(100));
		goto out;
	}
	ts->proximity_state = -1;
	set_lct_tp_proximity_switch_status(enabled);
	if (!enabled)
		update_lct_tp_proximity_data(0);
out:
	mutex_unlock(&fts_lock);
	return ret;
}

static int fts_palm(int value)
{
	struct mist_fts *ts;
	int ret = -ENODEV;

	mutex_lock(&fts_lock);
	ts = primary;
	if (ts) {
		ret = ts->panel_off || ts->sleeping || ts->gestures || ts->pm_suspended ? 0 :
			fts_write(ts, FTS_PALM, value ? 5 : 0);
		if (!ret)
			ts->palm = !!value;
	}
	mutex_unlock(&fts_lock);
	return ret;
}

static int *fts_mode(struct mist_fts *ts, int mode)
{
	switch (mode) {
	case MIST_DOUBLETAP:
		return &ts->doubletap;
	case MIST_AOD:
		return &ts->aod;
	case MIST_FOD:
		return &ts->fod;
	case MIST_NONUI:
		return &ts->nonui;
	default:
		return NULL;
	}
}

static int fts_set_mode(int mode, int value)
{
	struct mist_fts *ts;
	int *setting, old;
	int ret = -ENODEV;

	mutex_lock(&fts_lock);
	ts = primary;
	if (!ts)
		goto out;
	/* Mist reports -1 when FOD is inactive. */
	if (mode == MIST_FOD && value == -1)
		value = 0;
	if (value < 0) {
		ret = -EINVAL;
		goto out;
	}
	if (mode == MIST_DISPLAY) {
		ret = fts_display(ts, !value);
		goto out;
	}
	setting = fts_mode(ts, mode);
	if (!setting) {
		ret = -EOPNOTSUPP;
		goto out;
	}
	old = *setting;
	*setting = value;
	ret = 0;
	if (old != value) {
		if (ts->pm_suspended)
			ts->pm_pending = true;
		else if (ts->panel_off)
			ret = fts_apply_panel(ts);
		else if (mode == MIST_FOD && !ts->sleeping && !ts->gestures)
			ret = fts_wake_mask(ts, fts_fod_enabled(ts) ? FTS_WAKE_FOD : 0);
	}
	if (ret)
		*setting = old;
	else if (mode == MIST_DOUBLETAP)
		set_lct_tp_gesture_status(!!value);
out:
	mutex_unlock(&fts_lock);
	return ret;
}

/*
 * Mist's xiaomi_tp checks getModeValue before dispatching getModeAll.
 * Register these together. The response order is current, default, min, max.
 */
static int fts_get_all(int mode, int *values)
{
	int *setting;
	int ret = -ENODEV;

	if (!values)
		return -EINVAL;
	mutex_lock(&fts_lock);
	if (!primary)
		goto out;

	setting = fts_mode(primary, mode);
	if (!setting && mode != MIST_DISPLAY) {
		ret = -EOPNOTSUPP;
		goto out;
	}
	values[0] = setting ? *setting : !primary->panel_off;
	values[1] = mode == MIST_DISPLAY;
	values[2] = 0;
	if (mode == MIST_FOD)
		values[3] = FTS_FOD_INACTIVE;
	else
		values[3] = mode == MIST_NONUI ? 2 : 1;
	ret = 0;
out:
	mutex_unlock(&fts_lock);
	return ret;
}

static int fts_get_mode(int mode, int type)
{
	int values[4], ret;

	if (type < 0 || type > ARRAY_SIZE(values))
		return -EINVAL;
	ret = fts_get_all(mode, values);
	return ret ?: values[type ? type - 1 : 0];
}

static int fts_doubletap(bool enabled)
{
	return fts_set_mode(MIST_DOUBLETAP, enabled);
}

static struct xiaomi_touch_interface fts_modes = {
	.setModeValue = fts_set_mode,
	.getModeValue = fts_get_mode,
	.getModeAll = fts_get_all,
	.palm_sensor_write = fts_palm,
};

static int fts_find_panel(struct mist_fts *ts)
{
	struct device_node *node = ts->spi->dev.of_node;
	struct device_node *np;
	struct drm_panel *panel;
	const char *args;
	int i, count, err = -ENODEV;

	/* The SPI node is shared with Goodix. Its seven panel phandles
	 * are exactly the FocalTech bootargs allowlist on both Mist DTs.
	 */
	if (!of_chosen || of_property_read_string(of_chosen, "bootargs", &args))
		return -ENODEV;
	count = of_count_phandle_with_args(node, "panel", NULL);
	if (count <= 0)
		return -EINVAL;
	for (i = 0; i < count; i++) {
		np = of_parse_phandle(node, "panel", i);
		if (!np)
			return -EINVAL;
		if (!strstr(args, np->name)) {
			of_node_put(np);
			continue;
		}
		panel = of_drm_find_panel(np);
		of_node_put(np);
		if (!IS_ERR(panel)) {
			ts->panel = panel;
			return 0;
		}
		if (PTR_ERR(panel) == -EPROBE_DEFER)
			err = -EPROBE_DEFER;
	}
	return err;
}

static void fts_power_off(void *arg)
{
	struct mist_fts *ts = arg;

	gpiod_set_value_cansleep(ts->reset, 1);
	usleep_range(1000, 1020);
	gpiod_set_value_cansleep(ts->avdd, 0);
	gpiod_set_value_cansleep(ts->iovdd, 0);
}

static int fts_power_on(struct mist_fts *ts)
{
	struct device *dev = &ts->spi->dev;
	struct gpio_desc *irq;
	struct pinctrl *pins;
	int ret;

	pins = devm_pinctrl_get_select(dev, "pmx_ts_active");
	if (IS_ERR(pins))
		return PTR_ERR(pins);
	irq = devm_gpiod_get(dev, "focaltech,irq", GPIOD_IN);
	if (IS_ERR(irq))
		return PTR_ERR(irq);
	ts->irq = gpiod_to_irq(irq);
	if (ts->irq < 0)
		return ts->irq;
	if (ts->spi->irq > 0 && ts->spi->irq != ts->irq)
		return -EINVAL;

	/* GPIO 12 is active low, so logical 1 asserts physical reset. */
	ts->reset = devm_gpiod_get(dev, "focaltech,reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ts->reset))
		return PTR_ERR(ts->reset);
	ts->avdd = devm_gpiod_get(dev, "focaltech,avdd", GPIOD_ASIS);
	if (IS_ERR(ts->avdd))
		return PTR_ERR(ts->avdd);
	ts->iovdd = devm_gpiod_get(dev, "focaltech,iovdd", GPIOD_ASIS);
	if (IS_ERR(ts->iovdd))
		return PTR_ERR(ts->iovdd);
	usleep_range(1000, 1020);
	ret = gpiod_direction_output(ts->avdd, 1);
	if (ret)
		return ret;
	ret = gpiod_direction_output(ts->iovdd, 1);
	if (ret) {
		gpiod_set_value_cansleep(ts->avdd, 0);
		return ret;
	}
	ret = devm_add_action_or_reset(dev, fts_power_off, ts);
	if (ret)
		return ret;
	usleep_range(15000, 15100);
	gpiod_set_value_cansleep(ts->reset, 0);
	msleep(200);
	return fts_identify(ts);
}

static int fts_input_init(struct mist_fts *ts)
{
	struct device *dev = &ts->spi->dev;
	struct input_dev *input;
	u32 coords[4];
	int ret;

	ret = device_property_read_u32_array(dev, "focaltech,display-coords", coords, 4);
	if (ret || coords[0] || coords[1] || !coords[2] || !coords[3] ||
	    coords[2] > 4095 || coords[3] > 4095)
		return -EINVAL;
	ret = device_property_read_u32(dev, "focaltech,max-touch-number", &ts->slots);
	if (ret || !ts->slots || ts->slots > FTS_SLOTS)
		return -EINVAL;
	ts->xmax = (coords[2] + 1) * 16 - 1;
	ts->ymax = (coords[3] + 1) * 16 - 1;

	input = devm_input_allocate_device(dev);
	if (!input)
		return -ENOMEM;
	ts->input = input;
	input->name = "fts_ts";
	input->id.bustype = BUS_SPI;
	input_set_capability(input, EV_KEY, BTN_TOUCH);
	input_set_capability(input, EV_KEY, FTS_FOD_KEY);
	input_set_capability(input, EV_KEY, KEY_WAKEUP);
	input_set_capability(input, EV_KEY, KEY_GOTO);
	input_set_abs_params(input, ABS_MT_POSITION_X, 0, ts->xmax, 0, 0);
	input_set_abs_params(input, ABS_MT_POSITION_Y, 0, ts->ymax, 0, 0);
	input_set_abs_params(input, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
	input_set_abs_params(input, ABS_MT_TOUCH_MINOR, 0, 255, 0, 0);
	input_set_abs_params(input, ABS_MT_WIDTH_MAJOR, 0, coords[2] - 1, 0, 0);
	input_set_abs_params(input, ABS_MT_WIDTH_MINOR, 0, coords[2] - 1, 0, 0);
	__set_bit(INPUT_PROP_DIRECT, input->propbit);
	ret = input_mt_init_slots(input, ts->slots, INPUT_MT_DROP_UNUSED);
	return ret ?: input_register_device(input);
}

static int fts_suspend(struct device *dev)
{
	struct mist_fts *ts = dev_get_drvdata(dev);
	int ret = 0;

	mutex_lock(&fts_lock);
	if (fts_wake_on_irq(ts) && device_may_wakeup(dev)) {
		ret = enable_irq_wake(ts->irq);
		ts->wake_armed = !ret;
	}
	if (!ret) {
		reinit_completion(&ts->bus_ready);
		ts->pm_suspended = true;
	}
	mutex_unlock(&fts_lock);
	return ret;
}

static int fts_resume(struct device *dev)
{
	struct mist_fts *ts = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&fts_lock);
	if (ts->wake_armed) {
		disable_irq_wake(ts->irq);
		ts->wake_armed = false;
	}
	ts->pm_suspended = false;
	/* Do not re-arm a gesture that woke us before its report is read. */
	ret = ts->pm_pending || !ts->panel_off ? fts_apply_panel(ts) : 0;
	ts->pm_pending = false;
	complete_all(&ts->bus_ready);
	if (ret)
		mod_delayed_work(system_wq, &ts->panel_work, msecs_to_jiffies(100));
	mutex_unlock(&fts_lock);
	return ret;
}

static DEFINE_SIMPLE_DEV_PM_OPS(fts_pm, fts_suspend, fts_resume);

static void fts_stop(struct mist_fts *ts)
{
	mutex_lock(&fts_lock);
	if (primary == ts) {
		primary = NULL;
		complete_all(&ts->bus_ready);
		fts_release(ts);
	}
	mutex_unlock(&fts_lock);
	panel_event_notifier_unregister(ts->cookie);
	power_supply_unreg_notifier(&ts->usb_nb);
	cancel_work_sync(&ts->usb_work);
	cancel_delayed_work_sync(&ts->panel_work);
	device_init_wakeup(&ts->spi->dev, false);
}

static void fts_remove(struct spi_device *spi)
{
	fts_stop(spi_get_drvdata(spi));
	uninit_lct_tp_gesture();
	uninit_lct_tp_proximity_switch();
	uninit_lct_tp_proximity_data();
	uninit_lct_tp_info();
}

static int fts_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct mist_fts *ts;
	char hw[HARDWARE_MAX_ITEM_LONGTH];
	u8 fw;
	int ret;

	if (!dev->of_node || spi_get_chipselect(spi, 0) || !spi->max_speed_hz ||
	    (spi->mode & (SPI_CPOL | SPI_CPHA | SPI_LSB_FIRST | SPI_CS_HIGH)))
		return -EINVAL;
	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;
	ts->spi = spi;
	ts->proximity_state = -1;
	spi_set_drvdata(spi, ts);
	init_completion(&ts->bus_ready);
	INIT_WORK(&ts->usb_work, fts_usb_work);
	INIT_DELAYED_WORK(&ts->panel_work, fts_panel_work);
	ts->usb_nb.notifier_call = fts_usb_changed;

	ret = fts_find_panel(ts);
	if (ret)
		return ret;
	spi->bits_per_word = 8;
	spi->max_speed_hz = min(spi->max_speed_hz, 9600000U);
	ret = spi_setup(spi);
	if (ret)
		return dev_err_probe(dev, ret, "SPI setup failed\n");

	/* Mist shares touch@0 with Goodix. No firmware commands or vendor
	 * registration before the controller has identified itself.
	 */
	ret = fts_power_on(ts);
	if (ret)
		return dev_err_probe(dev, ret, "FT3610 identification failed\n");
	ret = fts_read(ts, FTS_FW_VERSION, &fw, 1);
	if (ret || !fw || fw == 0xff)
		return dev_err_probe(dev, ret ?: -ENODEV, "invalid resident firmware\n");
	scnprintf(ts->info, sizeof(ts->info), "[Vendor]sanxing,[FW]0x%02x,[IC]ft3610", fw);
	ret = fts_input_init(ts);
	if (ret)
		return dev_err_probe(dev, ret, "input registration failed\n");
	ret = devm_request_threaded_irq(dev, ts->irq, NULL, fts_irq,
					IRQF_TRIGGER_FALLING | IRQF_ONESHOT, "fts_ts", ts);
	if (ret)
		return dev_err_probe(dev, ret, "touch IRQ failed\n");
	ret = device_init_wakeup(dev, true);
	if (ret)
		return ret;
	ret = power_supply_reg_notifier(&ts->usb_nb);
	if (ret) {
		device_init_wakeup(dev, false);
		return ret;
	}
	ts->cookie = panel_event_notifier_register(PANEL_EVENT_NOTIFICATION_PRIMARY,
			PANEL_EVENT_NOTIFIER_CLIENT_PRIMARY_TOUCH, ts->panel, fts_panel_event, ts);
	if (IS_ERR(ts->cookie)) {
		ret = PTR_ERR(ts->cookie);
		ts->cookie = NULL;
		goto stop;
	}
	ret = init_lct_tp_info(ts->info);
	if (ret)
		goto stop;
	ret = init_lct_tp_proximity_data();
	if (ret)
		goto remove_info;
	ret = init_lct_tp_proximity_switch(fts_proximity);
	if (ret)
		goto remove_proximity;
	ret = init_lct_tp_gesture(fts_doubletap);
	if (ret)
		goto remove_switch;
	ret = xiaomitouch_register_modedata(0, &fts_modes);
	if (ret)
		goto remove_gesture;
	mutex_lock(&fts_lock);
	primary = ts;
	mutex_unlock(&fts_lock);
	scnprintf(hw, sizeof(hw), "VND:sanxing,FW:0x%02x,IC:FT3610", fw);
	hardwareinfo_set_prop(HARDWARE_TP, hw);
	schedule_work(&ts->usb_work);
	dev_info(dev, "FT3610 id=%#x fw=%#x %u Hz, %u slots, panel=%pOF\n",
		 FTS_ID, fw, spi->max_speed_hz, ts->slots, ts->panel->dev->of_node);
	return 0;

remove_gesture:
	uninit_lct_tp_gesture();
remove_switch:
	uninit_lct_tp_proximity_switch();
remove_proximity:
	uninit_lct_tp_proximity_data();
remove_info:
	uninit_lct_tp_info();
stop:
	fts_stop(ts);
	return dev_err_probe(dev, ret, "touch callback registration failed\n");
}

static const struct of_device_id fts_of_match[] = {
	{ .compatible = "fts_ts" },
	{}
};
MODULE_DEVICE_TABLE(of, fts_of_match);

static struct spi_driver mist_fts_driver = {
	.driver = {
		.name = "fts_ts",
		.of_match_table = fts_of_match,
		.pm = pm_sleep_ptr(&fts_pm),
	},
	.probe = fts_probe,
	.remove = fts_remove,
};

/* xiaomi_tp copies callback pointers and provides no unregister operation.
 * Keep the module text resident. Unbinding still detaches the device.
 */
static int __init mist_fts_init(void)
{
	return spi_register_driver(&mist_fts_driver);
}
module_init(mist_fts_init);

MODULE_DESCRIPTION("FocalTech FT3610 SPI touchscreen for Xiaomi Mist");
MODULE_LICENSE("GPL v2");
