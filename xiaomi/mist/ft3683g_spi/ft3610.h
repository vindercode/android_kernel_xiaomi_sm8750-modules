/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * FocalTech FT3610 high-resolution reports.
 * Copyright (c) 2012-2020, FocalTech Systems, Ltd., all rights reserved.
 * Based on the FocalTech Driver Team's focaltech_touch_ft3610
 * (LineageOS/android_kernel_sony_sm6475-modules, 13dabf54e796).
 */
#ifndef _MIST_FT3610_H
#define _MIST_FT3610_H

#include <linux/errno.h>
#include <linux/types.h>

#define FTS_SLOTS	10
#define FTS_REPORT_LEN	(4 + 8 * FTS_SLOTS)

struct fts_contact {
	u16 x, y;
	u8 major, minor;
};

/* Validate the entire report before changing any input slots. The older
 * format counts active fingers, whereas protocol 2 counts records including
 * lifts. Both carry the fractional position nibbles in the fifth byte.
 */
static inline int fts_decode(const u8 *buf, size_t len, struct fts_contact *points,
			     unsigned int slots, unsigned int xmax, unsigned int ymax)
{
	unsigned int seen = 0, active = 0, fingers = 0;
	unsigned int count, type, stride, offset, records, i;

	if (len < 2 || !slots || slots > FTS_SLOTS)
		return -EINVAL;
	type = buf[1] >> 4;
	count = buf[1] & 15;
	if (type == 0xe)
		return -ENODATA;
	if (count > slots || (type != 0 && type != 2))
		return -EPROTO;

	offset = type == 2 ? 4 : 2;
	stride = type == 2 ? 8 : 6;
	records = type == 2 ? count : slots;
	if (len < offset + records * stride)
		return -EMSGSIZE;

	for (i = 0; i < records; i++) {
		const u8 *p = buf + offset + i * stride;
		unsigned int id = p[2] >> 4, event = p[0] >> 6;
		struct fts_contact *point;

		if (!type && id == 15)
			break;
		if (id >= slots || event == 3 || (seen & (1U << id)))
			return -EPROTO;
		seen |= 1U << id;
		if (event == 1)
			continue;

		point = &points[id];
		point->x = ((p[0] & 15) << 12) | (p[1] << 4) | (p[4] >> 4);
		point->y = ((p[2] & 15) << 12) | (p[3] << 4) | (p[4] & 15);
		if (point->x > xmax || point->y > ymax)
			return -ERANGE;
		point->major = p[5] ? p[5] : 9;
		point->minor = type == 2 && p[6] ? p[6] : point->major;
		active |= 1U << id;
		fingers++;
	}
	if (!type && fingers != count)
		return -EPROTO;
	return active;
}

#endif
