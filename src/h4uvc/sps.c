// SPDX-License-Identifier: GPL-2.0
/*
 * Low-delay SPS rewrite for the HERO4 preview's H.264.
 *
 * The camera's SPS says max_num_reorder_frames = 1 (VUI bitstream_restriction),
 * but the preview has only I and P slices. A decoder that trusts the SPS holds
 * every frame back by one (33 ms at 30 fps) in case it needs reordering. This
 * rewrites the SPS with max_num_reorder_frames = 0 and max_dec_frame_buffering =
 * max_num_ref_frames, everything else bit for bit.
 */
#include "sps.h"

#include <string.h>

struct bits {
	const uint8_t *p;
	size_t len, pos;	/* in bits */
	int err;
};

static unsigned get1(struct bits *b)
{
	if (b->pos >= b->len) {
		b->err = 1;
		return 0;
	}
	unsigned v = (b->p[b->pos >> 3] >> (7 - (b->pos & 7))) & 1;
	b->pos++;
	return v;
}

static unsigned getn(struct bits *b, int n)
{
	unsigned v = 0;
	while (n--)
		v = v << 1 | get1(b);
	return v;
}

static unsigned ue(struct bits *b)
{
	int zeros = 0;
	while (!get1(b) && !b->err && zeros < 32)
		zeros++;
	if (zeros >= 32 || b->err) {
		b->err = 1;
		return 0;
	}
	return ((1u << zeros) - 1) + getn(b, zeros);
}

struct out {
	uint8_t *p;
	size_t cap, pos;	/* in bits */
	int err;
};

static void put1(struct out *o, unsigned v)
{
	if (o->pos >= o->cap * 8) {
		o->err = 1;
		return;
	}
	if (v)
		o->p[o->pos >> 3] |= 0x80 >> (o->pos & 7);
	o->pos++;
}

static void putn(struct out *o, unsigned v, int n)
{
	while (n--)
		put1(o, (v >> n) & 1);
}

static void put_ue(struct out *o, unsigned v)
{
	unsigned x = v + 1;
	int n = 0;
	while (x >> n > 1)
		n++;
	putn(o, 0, n);
	putn(o, x, n + 1);
}

static void hrd(struct bits *b)
{
	unsigned cpb = ue(b);
	getn(b, 8);
	for (unsigned i = 0; i <= cpb && !b->err; i++) {
		ue(b);
		ue(b);
		get1(b);
	}
	getn(b, 20);
}

/* RBSP (no emulation prevention) of an SPS, NAL header byte included. Returns
 * the RBSP length of the rewrite, or 0 if there is nothing to change or the
 * SPS can't be parsed. */
static size_t rewrite_rbsp(const uint8_t *in, size_t len, uint8_t *out, size_t cap)
{
	struct bits b = {in, len * 8, 8, 0};
	unsigned profile = getn(&b, 8);
	getn(&b, 16);
	ue(&b);
	if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 ||
	    profile == 83 || profile == 86 || profile == 118 || profile == 128 || profile == 138 ||
	    profile == 139 || profile == 134 || profile == 135)
		return 0;	/* not the camera's Main profile: leave it alone */
	ue(&b);				/* log2_max_frame_num_minus4 */
	unsigned poc = ue(&b);
	if (poc == 0)
		ue(&b);
	else if (poc == 1)
		return 0;
	unsigned refs = ue(&b);
	get1(&b);
	ue(&b);
	ue(&b);
	if (!get1(&b))			/* frame_mbs_only_flag */
		get1(&b);
	get1(&b);
	if (get1(&b)) {			/* frame_cropping_flag */
		ue(&b);
		ue(&b);
		ue(&b);
		ue(&b);
	}
	if (!get1(&b))			/* vui_parameters_present_flag */
		return 0;
	if (get1(&b) && getn(&b, 8) == 255)
		getn(&b, 32);
	if (get1(&b))
		get1(&b);
	if (get1(&b)) {
		getn(&b, 4);
		if (get1(&b))
			getn(&b, 24);
	}
	if (get1(&b)) {
		ue(&b);
		ue(&b);
	}
	if (get1(&b)) {
		getn(&b, 32);
		getn(&b, 32);
		get1(&b);
	}
	int nal = get1(&b);
	if (nal)
		hrd(&b);
	int vcl = get1(&b);
	if (vcl)
		hrd(&b);
	if (nal || vcl)
		get1(&b);
	get1(&b);			/* pic_struct_present_flag */
	if (!get1(&b))			/* bitstream_restriction_flag */
		return 0;
	get1(&b);
	ue(&b);
	ue(&b);
	ue(&b);
	ue(&b);
	size_t at = b.pos;		/* max_num_reorder_frames starts here */
	unsigned reorder = ue(&b), dpb = ue(&b);
	if (b.err || (reorder == 0 && dpb == refs))
		return 0;

	/* Copy everything before, write the two new values, then the RBSP
	 * trailing bits (nothing follows the VUI in an SPS). */
	struct out o = {out, cap, 0, 0};
	memset(out, 0, cap);
	struct bits c = {in, len * 8, 0, 0};
	while (c.pos < at)
		put1(&o, get1(&c));
	put_ue(&o, 0);
	put_ue(&o, refs ? refs : 1);
	put1(&o, 1);
	while (o.pos & 7)
		put1(&o, 0);
	return o.err ? 0 : o.pos / 8;
}

size_t sps_low_delay(const uint8_t *nal, size_t len, uint8_t *out, size_t cap)
{
	uint8_t rbsp[256], fixed[256];
	size_t n = 0, zeros = 0;

	if (len < 4 || len > sizeof(rbsp) || (nal[0] & 0x1f) != 7)
		return 0;
	for (size_t i = 0; i < len; i++) {	/* drop emulation prevention bytes */
		if (zeros >= 2 && nal[i] == 3) {
			zeros = 0;
			continue;
		}
		zeros = nal[i] ? 0 : zeros + 1;
		rbsp[n++] = nal[i];
	}
	size_t m = rewrite_rbsp(rbsp, n, fixed, sizeof(fixed));
	if (!m)
		return 0;
	size_t o = 0;
	zeros = 0;
	for (size_t i = 0; i < m; i++) {	/* and put them back */
		if (zeros >= 2 && fixed[i] <= 3) {
			if (o >= cap)
				return 0;
			out[o++] = 3;
			zeros = 0;
		}
		if (o >= cap)
			return 0;
		out[o++] = fixed[i];
		zeros = fixed[i] ? 0 : zeros + 1;
	}
	return o;
}

static int64_t se(struct bits *b)
{
	unsigned v = ue(b);
	return v & 1 ? ((int64_t)v + 1) / 2 : -(int64_t)(v / 2);
}

int sps_is_4k30(const uint8_t *nal, size_t len)
{
	uint8_t rbsp[1024];
	size_t n = 0, zeros = 0;
	if (len < 4 || len > sizeof(rbsp) || (nal[0] & 0x9f) != 7)
		return 0;
	for (size_t i = 0; i < len; i++) {
		if (zeros >= 2 && nal[i] == 3) {
			if (i + 1 == len || nal[i + 1] > 3)
				return 0;
			zeros = 0;
			continue;
		}
		zeros = nal[i] ? 0 : zeros + 1;
		rbsp[n++] = nal[i];
	}
	struct bits b = {rbsp, n * 8, 8, 0};
	unsigned profile = getn(&b, 8), chroma = 1, separate = 0;
	getn(&b, 16);
	if (ue(&b) > 31)
		return 0;
	if (profile == 100 || profile == 110 || profile == 122 || profile == 244 || profile == 44 ||
	    profile == 83 || profile == 86 || profile == 118 || profile == 128 || profile == 138 ||
	    profile == 139 || profile == 134 || profile == 135) {
		chroma = ue(&b);
		if (chroma > 3)
			return 0;
		if (chroma == 3)
			separate = get1(&b);
		unsigned depth_luma = ue(&b), depth_chroma = ue(&b);
		if (depth_luma > 6 || depth_chroma > 6)
			return 0;
		get1(&b);
		if (get1(&b)) {
			for (unsigned i = 0; i < (chroma == 3 ? 12u : 8u); i++) {
				if (!get1(&b))
					continue;
				int last = 8, next = 8;
				for (unsigned j = 0; j < (i < 6 ? 16u : 64u); j++) {
					if (next)
						next = (int)((last + se(&b) + 256) & 255);
					if (next)
						last = next;
				}
			}
		}
	} else if (profile != 66 && profile != 77 && profile != 88) {
		return 0;
	}
	if (ue(&b) > 12)
		return 0;
	unsigned poc = ue(&b);
	if (poc == 0) {
		if (ue(&b) > 12)
			return 0;
	} else if (poc == 1) {
		get1(&b);
		se(&b);
		se(&b);
		unsigned cycle = ue(&b);
		if (cycle > 255)
			return 0;
		while (cycle--)
			se(&b);
	} else if (poc != 2) {
		return 0;
	}
	ue(&b);
	get1(&b);
	uint64_t width = ((uint64_t)ue(&b) + 1) * 16;
	uint64_t height = ((uint64_t)ue(&b) + 1) * 16;
	if (!get1(&b)) /* Only progressive frames, not field/MBAFF coding. */
		return 0;
	get1(&b);
	if (get1(&b)) {
		uint64_t left = ue(&b), right = ue(&b), top = ue(&b), bottom = ue(&b);
		unsigned c = separate ? 0 : chroma;
		uint64_t crop_x = (left + right) * (c == 1 || c == 2 ? 2 : 1);
		uint64_t crop_y = (top + bottom) * (c == 1 ? 2 : 1);
		if (crop_x >= width || crop_y >= height)
			return 0;
		width -= crop_x;
		height -= crop_y;
	}
	if (width != 3840 || height != 2160 || !get1(&b))
		return 0;
	if (get1(&b) && getn(&b, 8) == 255)
		getn(&b, 32);
	if (get1(&b))
		get1(&b);
	if (get1(&b)) {
		getn(&b, 4);
		if (get1(&b))
			getn(&b, 24);
	}
	if (get1(&b)) {
		ue(&b);
		ue(&b);
	}
	if (!get1(&b))
		return 0;
	uint64_t tick = getn(&b, 32), scale = getn(&b, 32);
	get1(&b); /* PTS validation below also works without fixed_frame_rate_flag. */
	return !b.err && tick && scale * 1001 == tick * 60000;
}

int h264_4k_accept(struct h264_4k_guard *g, const uint8_t *au, size_t len, int64_t pts)
{
	int picture = 0;
	for (size_t i = 0; i + 3 < len; i++) {
		if (au[i] || au[i + 1] || au[i + 2] != 1)
			continue;
		size_t start = i + 3, end = start;
		while (end + 2 < len && (au[end] || au[end + 1] || au[end + 2] != 1))
			end++;
		if (end + 2 >= len)
			end = len;
		if ((au[start] & 31) == 7) {
			g->valid_sps = sps_is_4k30(au + start, end - start);
			if (!g->valid_sps) {
				g->have_pts = 0;
				return 0;
			}
		}
		if ((au[start] & 31) == 1 || (au[start] & 31) == 5)
			picture = 1;
		i = end - 1;
	}
	if (!picture || !g->valid_sps || pts < 0 || pts >= (INT64_C(1) << 33))
		return 0;
	if (g->have_pts) {
		int64_t delta = pts - g->pts;
		if (delta < -(INT64_C(1) << 32))
			delta += INT64_C(1) << 33;
		if (delta > (INT64_C(1) << 32))
			delta -= INT64_C(1) << 33;
		/* Decode order can move either way on the 90 kHz / 3003 grid. */
		if (!delta || delta % 3003) {
			memset(g, 0, sizeof(*g));
			return 0;
		}
	}
	g->pts = pts;
	g->have_pts = 1;
	return 1;
}
