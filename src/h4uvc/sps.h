// SPDX-License-Identifier: GPL-2.0
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Rewrite an H.264 SPS NAL unit (header byte first, no start code) so that the
 * decoder doesn't hold frames for reordering: max_num_reorder_frames = 0,
 * max_dec_frame_buffering = max_num_ref_frames. Returns the new NAL's length in
 * out, or 0 if it can't be parsed or needs no change. */
size_t sps_low_delay(const uint8_t *nal, size_t len, uint8_t *out, size_t cap);

/* Read the SPS without changing profile or reference-picture ordering. */
int sps_is_4k30(const uint8_t *nal, size_t len);
struct h264_4k_guard {
	int valid_sps, have_pts;
	int64_t pts;
};
/* Accept only verified 4K progressive 30000/1001 access units. Reset to zero
 * after a transport loss or restart. PTS may go backwards for B pictures. */
int h264_4k_accept(struct h264_4k_guard *g, const uint8_t *au, size_t len, int64_t pts);
