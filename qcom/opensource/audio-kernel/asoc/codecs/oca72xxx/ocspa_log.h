// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021 OCS Technology CO., LTD
 */

#ifndef __OCA72XXX_LOG_H__
#define __OCA72XXX_LOG_H__

#include <linux/kernel.h>


/********************************************
 *
 * print information control
 *
 *******************************************/
#define OCA_LOGI(fmt, ...)\
	pr_info("[OCSLOG] %s:" fmt "\n", __func__, ##__VA_ARGS__)

#ifndef OCS_DEBUG_LOG_ALL
#define OCA_LOGD(fmt, ...)\
	pr_debug("[OCSLOG] %s:" fmt "\n", __func__, ##__VA_ARGS__)
#else
#define OCA_LOGD(fmt, ...)\
	pr_info("[OCSLOG] %s:" fmt "\n", __func__, ##__VA_ARGS__)
#endif

#define OCA_LOGE(fmt, ...)\
	pr_err("[OCSLOG] %s:" fmt "\n", __func__, ##__VA_ARGS__)


#define OCA_DEV_LOGI(dev, fmt, ...)\
	pr_info("[OCSLOG] [%s]%s: " fmt "\n", dev_name(dev), __func__, ##__VA_ARGS__)

#ifndef OCS_DEBUG_LOG_ALL
#define OCA_DEV_LOGD(dev, fmt, ...)\
	pr_debug("[OCSLOG] [%s]%s: " fmt "\n", dev_name(dev), __func__, ##__VA_ARGS__)
#else
#define OCA_DEV_LOGD(dev, fmt, ...)\
	pr_info("[OCSLOG] [%s]%s: " fmt "\n", dev_name(dev), __func__, ##__VA_ARGS__)
#endif

#define OCA_DEV_LOGE(dev, fmt, ...)\
	pr_err("[OCSLOG] [%s]%s: " fmt "\n", dev_name(dev), __func__, ##__VA_ARGS__)

#endif
