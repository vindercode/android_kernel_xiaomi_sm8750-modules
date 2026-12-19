// SPDX-License-Identifier: GPL-2.0-only
/* Board selection and Longcheer/Xiaomi interfaces for Mist's Berlin D. */
#include <drm/drm_panel.h>
#include "mist.h"

#define GT_BOOT_PANEL "qcom,mdss_dsi_p19a_41_02_0b_video_dphy"
#define GT_DT_PANEL   "qcom,mdss_dsi_p19_41_02_0b_video_dphy"
#define GT_LOCKDOWN_ADDR 0x10030
#define GT_PALM_ADDR 0x10308

/* The providers have no per-device callback argument. */
DEFINE_MUTEX(mist_gt_lock);
static struct goodix_ts_core *primary;

bool mist_gt_selected(void)
{
	const char *args;

	/* The compatible list is identical on FocalTech and Goodix units. */
	return of_chosen && !of_property_read_string(of_chosen, "bootargs", &args) &&
		strstr(args, GT_BOOT_PANEL);
}

struct drm_panel *mist_gt_panel(void)
{
	struct device_node *np;
	struct drm_panel *panel;

	/*
	 * The seven phandles on touch@0 point to Samsung panels. The Goodix
	 * boot token and the display node in Mist's overlays differ by 'a'.
	 * Only accept a registered DRM panel, never the first Samsung entry.
	 */
	np = of_find_node_by_name(NULL, GT_BOOT_PANEL);
	if (!np)
		np = of_find_node_by_name(NULL, GT_DT_PANEL);
	if (!np)
		return ERR_PTR(-ENODEV);
	panel = of_drm_find_panel(np);
	of_node_put(np);
	return panel;
}

int mist_gt_firmware(struct device_node *np, struct goodix_ts_board_data *board,
		     enum mist_panel_variant variant)
{
	const char *fw, *cfg;

	/*
	 * Both Global drivers initialize panel_result to 1. Neither has a
	 * selector for 3. Do not infer it from the sensor ID or panel name.
	 */
	switch (variant) {
	case MIST_PANEL_FIRST:
		if (of_property_read_string(np, "goodix,firmware-name", &fw))
			fw = "goodix_firmware.bin";
		if (of_property_read_string(np, "goodix,config-name", &cfg))
			cfg = "goodix_cfg_group.bin";
		break;
	case MIST_PANEL_THIRD:
		if (of_property_read_string(np, "goodix,3rd-firmware-name", &fw) ||
		    of_property_read_string(np, "goodix,3rd-config-name", &cfg))
			return -ENOENT;
		break;
	default:
		return -EINVAL;
	}
	if (!*fw || !*cfg)
		return -ENOENT;

	if (strscpy(board->fw_name, fw, sizeof(board->fw_name)) < 0 ||
	    strscpy(board->cfg_bin_name, cfg, sizeof(board->cfg_bin_name)) < 0)
		return -ENAMETOOLONG;
	board->panel_variant = variant;
	return 0;
}

void mist_gt_transfer_error(int error)
{
	xiaomi_touch_mievent_report_int(912001001, 0, "TpTransferErr", "goodix", error);
}

void mist_gt_param_error(int error)
{
	xiaomi_touch_mievent_report_int(912001003, 0, "TpParamParseFail", "goodix", error);
}

int lct_goodix_tp_selftest_callback(unsigned char cmd)
{
	int ret = -ENODEV;

	/* All four valid stock commands run the same complete test. */
	if (cmd > 3)
		return 0;

	mutex_lock(&mist_gt_lock);
	if (primary && primary->init_stage == CORE_INIT_STAGE2) {
		if (atomic_read(&primary->suspended) || !get_lct_tp_work_status())
			ret = -EBUSY;
		else
			ret = goodix_run_selftest(primary);
	}
	mutex_unlock(&mist_gt_lock);
	return ret;
}
EXPORT_SYMBOL(lct_goodix_tp_selftest_callback);

int mist_gt_set_gesture(u16 mask, bool enable)
{
	struct goodix_ts_core *cd;
	int ret = -ENODEV;

	mutex_lock(&mist_gt_lock);
	cd = primary;
	if (!cd || cd->init_stage != CORE_INIT_STAGE2)
		goto out;

	/* Leave the armed mask intact until the matching resume. */
	if (enable)
		cd->requested_gestures |= mask;
	else
		cd->requested_gestures &= ~mask;
	if (!atomic_read(&cd->suspended))
		cd->gesture_type = cd->requested_gestures;
	if (mask == GESTURE_DOUBLE_TAP)
		set_lct_tp_gesture_status(enable);
	ret = 0;
out:
	mutex_unlock(&mist_gt_lock);
	return ret;
}

static int mist_gt_double_tap(bool enable)
{
	return mist_gt_set_gesture(GESTURE_DOUBLE_TAP, enable);
}

static int mist_gt_work(bool enable)
{
	int ret = -ENODEV;

	mutex_lock(&mist_gt_lock);
	if (primary && primary->init_stage == CORE_INIT_STAGE2) {
		if (atomic_read(&primary->suspended))
			ret = -EBUSY;
		else if (enable)
			ret = primary->hw_ops->reset(primary, GOODIX_NORMAL_RESET_DELAY_MS);
		else
			ret = primary->hw_ops->suspend(primary);
	}
	mutex_unlock(&mist_gt_lock);
	return ret;
}

void mist_gt_fod(struct goodix_ts_core *cd, bool down)
{
	if (cd->fod_down == down)
		return;
	cd->fod_down = down;
	update_fod_press_status(down);
}

void mist_gt_read_palm(struct goodix_ts_core *cd)
{
	u8 data[8];

	if (!READ_ONCE(cd->palm_enabled) || atomic_read(&cd->suspended))
		return;
	if (!cd->hw_ops->read(cd, GT_PALM_ADDR, data, sizeof(data)) &&
	    !checksum_cmp(data, sizeof(data), CHECKSUM_MODE_U8_LE))
		update_palm_sensor_value(!!(data[2] & BIT(4)));
}

static int mist_gt_palm(struct goodix_ts_core *cd, bool enable)
{
	struct goodix_ts_cmd cmd = { .len = 6, .cmd = 0x70, .data = { enable, 0 } };
	int ret;

	ret = cd->hw_ops->send_cmd(cd, &cmd);
	if (!ret) {
		WRITE_ONCE(cd->palm_enabled, enable);
		update_palm_sensor_value(0);
	}
	return ret;
}

static ssize_t palm_enable_show(struct device *dev, struct device_attribute *attr,
				char *buf)
{
	struct goodix_ts_core *cd = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", READ_ONCE(cd->palm_enabled));
}

static ssize_t palm_enable_store(struct device *dev, struct device_attribute *attr,
				 const char *buf, size_t count)
{
	struct goodix_ts_core *cd = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;
	mutex_lock(&mist_gt_lock);
	if (primary != cd || cd->init_stage != CORE_INIT_STAGE2 ||
	    atomic_read(&cd->suspended))
		ret = -EBUSY;
	else
		ret = mist_gt_palm(cd, enable);
	mutex_unlock(&mist_gt_lock);

	return ret ? ret : count;
}
static DEVICE_ATTR_RW(palm_enable);

void mist_gt_restore(struct goodix_ts_core *cd)
{
	cd->gesture_type = cd->requested_gestures;
	if (cd->palm_enabled && mist_gt_palm(cd, true))
		ts_err("failed to restore palm detection");
	if (!get_lct_tp_work_status() && cd->hw_ops->suspend(cd))
		ts_err("failed to restore touch sleep");
}

static void mist_gt_info(struct goodix_ts_core *cd)
{
	char info[64];
	u8 lockdown[8];

	/* Stock provider has a 64-byte buffer and spells the suffix _frist. */
	scnprintf(info, sizeof(info),
		  "[VENDOR]Visionox,[FW]0x%4phN,[CFG]0x%02x,[IC]GT9916K_%s\n",
		  cd->fw_version.patch_vid, cd->ic_info.version.config_version,
		  cd->board_data.panel_variant == MIST_PANEL_THIRD ? "third" : "frist");
	update_lct_tp_info(info);
	if (!cd->hw_ops->read(cd, GT_LOCKDOWN_ADDR, lockdown, sizeof(lockdown))) {
		scnprintf(info, sizeof(info), "%8phN\n", lockdown);
		update_lct_tp_lockdown_info(info);
	}
}

int mist_gt_attach(struct goodix_ts_core *cd)
{
	int ret;

	mutex_lock(&mist_gt_lock);
	if (primary) {
		mutex_unlock(&mist_gt_lock);
		return -EBUSY;
	}
	primary = cd;
	mutex_unlock(&mist_gt_lock);

	ret = init_lct_tp_selftest(lct_goodix_tp_selftest_callback);
	if (ret < 0)
		goto err_clear;
	ret = init_lct_tp_gesture(mist_gt_double_tap);
	if (ret < 0)
		goto err_test;
	ret = init_lct_tp_info("GT9916K\n");
	if (ret < 0)
		goto err_gesture;
	ret = init_lct_tp_lockdown_info();
	if (ret < 0)
		goto err_info;
	ret = init_lct_tp_work(mist_gt_work);
	if (ret < 0)
		goto err_lockdown;
	ret = device_create_file(&cd->pdev->dev, &dev_attr_palm_enable);
	if (ret)
		goto err_work;

	mist_gt_info(cd);
	return 0;

err_work:
	uninit_lct_tp_work();
err_lockdown:
	uninit_lct_tp_lockdown_info();
err_info:
	uninit_lct_tp_info();
err_gesture:
	uninit_lct_tp_gesture();
err_test:
	uninit_lct_tp_selftest();
err_clear:
	mutex_lock(&mist_gt_lock);
	primary = NULL;
	mutex_unlock(&mist_gt_lock);
	return ret;
}

void mist_gt_detach(struct goodix_ts_core *cd)
{
	mutex_lock(&mist_gt_lock);
	primary = NULL;
	cd->init_stage = CORE_UNINIT;
	mutex_unlock(&mist_gt_lock);

	device_remove_file(&cd->pdev->dev, &dev_attr_palm_enable);
	uninit_lct_tp_work();
	uninit_lct_tp_lockdown_info();
	uninit_lct_tp_info();
	uninit_lct_tp_gesture();
	uninit_lct_tp_selftest();
}
