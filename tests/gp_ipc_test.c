// SPDX-License-Identifier: GPL-2.0
/* Host ASan/UBSan unit tests for GoPro HERO4 Black direct Generic Netlink
 * "streaming" IPC protocol framing/parsing (src/h4uvc/gp_ipc.c). */
#include "../src/h4uvc/gp_ipc.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffU);
	p[1] = (uint8_t)((v >> 8) & 0xffU);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffU);
	p[1] = (uint8_t)((v >> 8) & 0xffU);
	p[2] = (uint8_t)((v >> 16) & 0xffU);
	p[3] = (uint8_t)((v >> 24) & 0xffU);
}

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void test_getfamily_build_and_parse(void)
{
	uint8_t buf[64];
	assert(gp_ipc_build_getfamily(buf, 10, 1, 1234, "streaming") == 0);
	assert(gp_ipc_build_getfamily(buf, sizeof(buf), 1, 1234, "") == 0);

	size_t n = gp_ipc_build_getfamily(buf, sizeof(buf), 7, 4242, GP_IPC_FAMILY_NAME);
	/* 16 (nlmsghdr) + 4 (genlmsghdr) + align4(4 + 10) = 36 bytes */
	assert(n == 36U);
	assert(get32(buf + 0) == 36U);
	assert(get16(buf + 4) == GP_GENL_ID_CTRL);
	assert(get16(buf + 6) == GP_NLM_F_REQUEST);
	assert(get32(buf + 8) == 7U);
	assert(get32(buf + 12) == 4242U);
	assert(buf[16] == GP_CTRL_CMD_GETFAMILY);
	assert(buf[17] == GP_IPC_GENL_VERSION);
	assert(get16(buf + 20) == 14U); /* 4 + strlen("streaming") + 1 */
	assert(get16(buf + 22) == GP_CTRL_ATTR_FAMILY_NAME);
	assert(memcmp(buf + 24, "streaming\0", 10) == 0);
	assert(buf[34] == 0 && buf[35] == 0);

	/* Synthetic CTRL_CMD_NEWFAMILY reply: FAMILY_NAME attr followed by FAMILY_ID attr. */
	uint8_t rsp[64];
	memset(rsp, 0, sizeof(rsp));
	put32(rsp + 0, 44U);
	put16(rsp + 4, GP_GENL_ID_CTRL);
	put32(rsp + 8, 7U);
	rsp[16] = 1U; /* CTRL_CMD_NEWFAMILY */
	rsp[17] = 1U;
	put16(rsp + 20, 14U);
	put16(rsp + 22, GP_CTRL_ATTR_FAMILY_NAME);
	memcpy(rsp + 24, "streaming\0", 10);
	put16(rsp + 36, 6U);
	put16(rsp + 38, GP_CTRL_ATTR_FAMILY_ID);
	put16(rsp + 40, 0x19U);

	uint16_t fid = 0;
	assert(gp_ipc_parse_family_id(rsp, 44U, 7U, &fid) == 1 && fid == 0x19U);
	/* Wrong seq is skipped (0), not an error. */
	assert(gp_ipc_parse_family_id(rsp, 44U, 8U, &fid) == 0);
	/* Zero family ID rejected. */
	put16(rsp + 40, 0U);
	assert(gp_ipc_parse_family_id(rsp, 44U, 7U, &fid) == -1);
	/* Truncated message rejected. */
	assert(gp_ipc_parse_family_id(rsp, 20U, 7U, &fid) == -1);

	/* NLMSG_ERROR (-ENOENT = -2) returns negative error. */
	uint8_t err_msg[36];
	memset(err_msg, 0, sizeof(err_msg));
	put32(err_msg + 0, 36U);
	put16(err_msg + 4, GP_NLMSG_ERROR);
	put32(err_msg + 8, 7U);
	put32(err_msg + 16, (uint32_t)(-2));
	assert(gp_ipc_parse_family_id(err_msg, sizeof(err_msg), 7U, &fid) == -2);
}

static void test_register_ctrl_and_ack(void)
{
	uint8_t buf[64];
	/* Register PID: 20 bytes matching kernel 0x4028cc64 (cmd=3, version=1). */
	assert(gp_ipc_build_register_pid(buf, 19, 0x19, 2, 999, 1) == 0);
	assert(gp_ipc_build_register_pid(buf, sizeof(buf), 0, 2, 999, 1) == 0);
	size_t n = gp_ipc_build_register_pid(buf, sizeof(buf), 0x19, 2, 999, 1);
	assert(n == 20U);
	assert(get32(buf + 0) == 20U);
	assert(get16(buf + 4) == 0x19U);
	assert(get16(buf + 6) == (GP_NLM_F_REQUEST | GP_NLM_F_ACK));
	assert(get32(buf + 8) == 2U);
	assert(get32(buf + 12) == 999U);
	assert(buf[16] == GP_IPC_GENL_CMD_REG_PID && buf[17] == GP_IPC_GENL_VERSION);

	n = gp_ipc_build_register_pid(buf, sizeof(buf), 0x19, 3, 999, 0);
	assert(n == 20U && get16(buf + 6) == GP_NLM_F_REQUEST);

	/* Control message: 28 bytes matching kernel gopro_chan_send (0x4028d0d8):
	 * genlhdr at +16 (cmd=1, ver=1), nlattr at +20 (len=8, type=1), u32 cmd at +24. */
	assert(gp_ipc_build_ctrl(buf, 27, 0x19, 4, 999, GP_IPC_CTRL_START) == 0);
	n = gp_ipc_build_ctrl(buf, sizeof(buf), 0x19, 4, 999, GP_IPC_CTRL_STOP);
	assert(n == 28U);
	assert(get32(buf + 0) == 28U);
	assert(get16(buf + 4) == 0x19U);
	assert(get16(buf + 6) == GP_NLM_F_REQUEST);
	assert(buf[16] == GP_IPC_GENL_CMD_SEND && buf[17] == GP_IPC_GENL_VERSION);
	assert(get16(buf + 20) == 8U && get16(buf + 22) == GP_IPC_GENL_ATTR_DATA);
	assert(get32(buf + 24) == GP_IPC_CTRL_STOP);

	/* Parse ACK. */
	uint8_t ack[36];
	memset(ack, 0, sizeof(ack));
	put32(ack + 0, 36U);
	put16(ack + 4, GP_NLMSG_ERROR);
	put32(ack + 8, 2U);
	put32(ack + 16, 0U);
	int32_t err = -99;
	assert(gp_ipc_parse_ack(ack, sizeof(ack), 2U, &err) == 1 && err == 0);
	assert(gp_ipc_parse_ack(ack, sizeof(ack), 3U, &err) == 0);
	put32(ack + 16, (uint32_t)(-22));
	assert(gp_ipc_parse_ack(ack, sizeof(ack), 2U, &err) == 1 && err == -22);
}

static void test_stream_pkt_parse_and_seq(void)
{
	/* Build an exact 1352-byte kernel gopro_chan_cb packet (0x4028d1b4). */
	uint8_t raw[1352];
	memset(raw, 0, sizeof(raw));
	put32(raw + 0, 1352U);                  /* skb->len overwritten by gopro_chan_cb */
	put16(raw + 4, GP_IPC_STREAM_PKT_SIZE); /* uint16_t ipc_len = 0x540 */
	uint8_t *ipc = raw + GP_IPC_KERNEL_PREFIX;
	put32(ipc + 0x00, 1U);     /* frame_type = 1 (video) */
	put32(ipc + 0x04, 42U);    /* frame_cnt */
	put32(ipc + 0x08, 1001U);  /* ipc_cnt */
	put32(ipc + 0x0c, 3U);     /* gop_cnt */
	put32(ipc + 0x10, 1U);     /* eof = 1 */
	put32(ipc + 0x14, 0U);     /* eog = 0 */
	put32(ipc + 0x18, 1316U);  /* payload_size = 7 * 188 */
	for (size_t i = 0; i < 1316U; i += 188U)
		ipc[GP_IPC_STREAM_HDR_SIZE + i] = 0x47U;

	struct gp_ipc_stream_pkt pkt;
	assert(gp_ipc_parse_stream_pkt(raw, sizeof(raw), &pkt) == 1);
	assert(pkt.frame_type == 1U && pkt.frame_cnt == 42U && pkt.ipc_cnt == 1001U);
	assert(pkt.gop_cnt == 3U && pkt.eof == 1U && pkt.eog == 0U && pkt.payload_size == 1316U);
	assert(pkt.ts == ipc + GP_IPC_STREAM_HDR_SIZE && pkt.ts[0] == 0x47U);
	/* Must NOT be misread as an NLMSG_ERROR ACK even if seq happens to match. */
	assert(gp_ipc_parse_ack(raw, sizeof(raw), get32(raw + 8), NULL) == 0);

	/* Empty valid payload_size == 0 still returns 1 so ipc_cnt stays tracked. */
	put32(ipc + 0x18, 0U);
	assert(gp_ipc_parse_stream_pkt(raw, sizeof(raw), &pkt) == 1 && pkt.payload_size == 0U);

	/* Valid 1-TS-packet payload (188 B). */
	put32(ipc + 0x18, 188U);
	assert(gp_ipc_parse_stream_pkt(raw, sizeof(raw), &pkt) == 1 && pkt.payload_size == 188U);

	/* Standard Netlink control/error message (nlmsg_type=2 in [4..5]) returns 0 (skip). */
	uint8_t nlerr[36];
	memset(nlerr, 0, sizeof(nlerr));
	put32(nlerr + 0, 36U);
	put16(nlerr + 4, GP_NLMSG_ERROR);
	assert(gp_ipc_parse_stream_pkt(nlerr, sizeof(nlerr), &pkt) == 0);

	/* Malformed payloads return -1. */
	assert(gp_ipc_parse_stream_pkt(raw, 5U, &pkt) == -1);
	assert(gp_ipc_parse_stream_pkt(raw, 1349U, &pkt) == -1); /* truncated 0x540 */
	put32(ipc + 0x18, 189U); /* not multiple of 188 */
	assert(gp_ipc_parse_stream_pkt(raw, sizeof(raw), &pkt) == -1);
	put32(ipc + 0x18, 1316U + 188U); /* > 1316 */
	assert(gp_ipc_parse_stream_pkt(raw, sizeof(raw), &pkt) == -1);
	put32(ipc + 0x18, 188U);
	put32(ipc + 0x00, 5U); /* invalid frame_type > 4 */
	assert(gp_ipc_parse_stream_pkt(raw, sizeof(raw), &pkt) == -1);
	put32(ipc + 0x00, 1U);
	ipc[GP_IPC_STREAM_HDR_SIZE] = 0x46U; /* bad TS sync byte */
	assert(gp_ipc_parse_stream_pkt(raw, sizeof(raw), &pkt) == -1);

	/* Sequence continuity tracker. */
	struct gp_ipc_seq seq;
	memset(&seq, 0, sizeof(seq));
	assert(gp_ipc_seq_update(&seq, 100U) == 0U);
	assert(gp_ipc_seq_update(&seq, 101U) == 0U);
	assert(gp_ipc_seq_update(&seq, 102U) == 0U);
	assert(gp_ipc_seq_update(&seq, 104U) == 1U);  /* 103 dropped */
	assert(gp_ipc_seq_update(&seq, 114U) == 9U);  /* 105..113 dropped */
	seq.last_ipc_cnt = 0xffffffffU;
	assert(gp_ipc_seq_update(&seq, 0U) == 0U);    /* clean 32-bit wrap */
	assert(gp_ipc_seq_update(&seq, 500000U) == 1U); /* huge jump / RTOS reset capped at 1 */
}

int main(void)
{
	test_getfamily_build_and_parse();
	test_register_ctrl_and_ack();
	test_stream_pkt_parse_and_seq();
	puts("gp_ipc Generic Netlink protocol and stream parser tests passed");
	return 0;
}
