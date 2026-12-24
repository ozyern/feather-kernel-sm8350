/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _SYNA_TCM_ONCELL_PROTOCOL_H
#define _SYNA_TCM_ONCELL_PROTOCOL_H

#define S3908_MAX_CONTACTS 10

struct s3908_contact {
	u16 x, y, major;
	u8 slot, classification;
};

/* Decode the explicitly negotiated report: count8 + {index4, class4, x16,
 * y16}. Validate the whole frame before touching input state.
 */
static inline int s3908_decode_contacts(const u8 *data, unsigned int len,
		unsigned int max_objects, u16 max_x, u16 max_y,
		struct s3908_contact *contacts)
{
	unsigned int i, count, used = 0;

	if (!len)
		return -EPROTO;
	count = data[0];
	if (count > max_objects || count > S3908_MAX_CONTACTS || len != 1 + count * 5)
		return -EPROTO;
	for (i = 0; i < count; i++) {
		const u8 *p = data + 1 + i * 5;
		struct s3908_contact *c = &contacts[i];

		c->slot = p[0] & 0xf;
		c->classification = p[0] >> 4;
		c->x = get_unaligned_le16(p + 1);
		c->y = get_unaligned_le16(p + 3);
		if (c->slot >= max_objects || c->slot >= S3908_MAX_CONTACTS ||
		    (used & (1U << c->slot)))
			return -EPROTO;
		/* A contact on the edge may lie just outside. */
		c->x = min(c->x, max_x);
		c->y = min(c->y, max_y);
		used |= 1U << c->slot;
	}
	return count;
}

static inline u32 s3908_bits(const u8 *data, unsigned int offset, unsigned int bits)
{
	unsigned int i;
	u32 value = 0;

	for (i = 0; i < bits && i < 32; i++, offset++)
		value |= (u32)((data[offset / 8] >> (offset % 8)) & 1) << i;
	return value;
}

/* Walk a report by the layout the firmware confirmed: code and size pairs, with
 * the fields between "foreach active" and "foreach end" repeated per contact.
 */
static inline int s3908_decode_layout(const u8 *layout, unsigned int layout_len,
		const u8 *data, unsigned int len, unsigned int max_objects,
		u16 max_x, u16 max_y, struct s3908_contact *contacts)
{
	unsigned int idx = 0, loop = 0, offset = 0, start = 0, total = len * 8;
	unsigned int count = 0, used = 0;
	struct s3908_contact c = { };

	while (idx < layout_len) {
		u8 code = layout[idx++];
		u8 bits;

		if (!code)
			break;
		if (code == 1) {	/* foreach active object */
			loop = idx;
			start = offset;
			continue;
		}
		if (code == 3) {	/* foreach end */
			if (!loop || offset == start)
				return -EPROTO;
			if (c.slot >= max_objects || c.slot >= S3908_MAX_CONTACTS ||
			    (used & (1U << c.slot)))
				return -EPROTO;
			c.x = min(c.x, max_x);
			c.y = min(c.y, max_y);
			used |= 1U << c.slot;
			contacts[count++] = c;
			c.major = 0;
			if (count == S3908_MAX_CONTACTS ||
			    offset + (offset - start) > total)
				break;
			start = offset;
			idx = loop;
			continue;
		}
		if (code == 4) {	/* pad to next byte */
			offset = round_up(offset, 8);
			continue;
		}
		if (idx >= layout_len)
			return -EPROTO;
		bits = layout[idx++];
		if (offset + bits > total)
			return loop ? count : -EPROTO;
		switch (code) {
		case 6:
			c.slot = s3908_bits(data, offset, bits);
			break;
		case 7:
			c.classification = s3908_bits(data, offset, bits);
			break;
		case 8:
			c.x = s3908_bits(data, offset, bits);
			break;
		case 9:
			c.y = s3908_bits(data, offset, bits);
			break;
		case 11:	/* contact width along x and y */
		case 12:
			c.major = max_t(u16, c.major, s3908_bits(data, offset, bits));
			break;
		}
		offset += bits;
	}
	return count;
}
#endif
