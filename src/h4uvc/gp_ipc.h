// SPDX-License-Identifier: GPL-2.0
/*
 * Direct Generic Netlink client for GoPro HERO4 Black's kernel "streaming"
 * RPMSG/gp_ipc channel, bypassing userspace gpStream + libgpipc.so + UDP loopback.
 *
 * Verified against stock v05.00.00 binaries:
 *   - Linux kernel (section_3):
 *       genl_family "streaming" @ 0x404cfbe4 (version=1, maxattr=1, hdrsize=0)
 *       cmd=3 (0x4028cc64): registers info->snd_portid into chan[1].pid
 *       cmd=1 (0x4028d19c -> gopro_chan_send @ 0x4028d0d8): reads first nlattr
 *             immediately after genlmsghdr (attr_type=1) and forwards payload
 *             over RPMSG to RTOS.
 *       gopro_chan_cb (0x4028d1b4): allocates skb without nlmsghdr/genlmsghdr,
 *             reserves nlattr (4 B) + uint16_t ipc_len (2 B) + ipc_payload,
 *             then overwrites bytes [0..3] with total skb->len and delivers via
 *             netlink_unicast(..., MSG_DONTWAIT).
 *   - RTOS (section_1):
 *       streamer_receive (0x03b74c6c): 4-byte LE uint32 0 = enable, 1 = disable.
 *       streamer_send (0x03b74a40..0x03b74b54): sends fixed 0x540 (1344 B)
 *             messages = 28-byte header + up to 1316 B (7 * 188 B) MPEG-TS.
 */
#ifndef H4UVC_GP_IPC_H
#define H4UVC_GP_IPC_H

#include <stddef.h>
#include <stdint.h>

#define GP_IPC_FAMILY_NAME       "streaming"
#define GP_IPC_STREAM_PKT_SIZE   0x540U /* 1344 B: 28 B header + 1316 B max TS */
#define GP_IPC_STREAM_HDR_SIZE   28U
#define GP_IPC_MAX_TS_PAYLOAD    1316U  /* 7 * 188 B */
#define GP_IPC_KERNEL_PREFIX     6U     /* 4 B skb->len + 2 B uint16_t ipc_len */
#define GP_IPC_MAX_FRAME_TYPE    4U

#define GP_IPC_GENL_VERSION      1U
#define GP_IPC_GENL_CMD_SEND     1U
#define GP_IPC_GENL_CMD_REG_PID  3U
#define GP_IPC_GENL_ATTR_DATA    1U

#define GP_IPC_CTRL_START        0U
#define GP_IPC_CTRL_STOP         1U

#define GP_IPC_RCVBUF_TARGET     (4 * 1024 * 1024)

/* Wire-format constants matching Linux <linux/netlink.h> & <linux/genetlink.h>
 * so protocol builders/parsers are portable and testable on non-Linux hosts. */
#define GP_NLMSG_ERROR           2U
#define GP_GENL_ID_CTRL          0x10U
#define GP_NLM_F_REQUEST         0x01U
#define GP_NLM_F_ACK             0x04U
#define GP_CTRL_CMD_GETFAMILY    3U
#define GP_CTRL_ATTR_FAMILY_ID   1U
#define GP_CTRL_ATTR_FAMILY_NAME 2U

struct gp_ipc_stream_pkt {
	uint32_t frame_type;
	uint32_t frame_cnt;
	uint32_t ipc_cnt;
	uint32_t gop_cnt;
	uint32_t eof;
	uint32_t eog;
	uint32_t payload_size;
	const uint8_t *ts; /* points into caller's recv buffer */
};

struct gp_ipc_seq {
	int initialized;
	uint32_t last_ipc_cnt;
};

/* Pure protocol builders/parsers (host-testable with ASan/UBSan). */
size_t gp_ipc_build_getfamily(uint8_t *buf, size_t cap, uint32_t seq, uint32_t pid, const char *family_name);
int gp_ipc_parse_family_id(const uint8_t *msg, size_t len, uint32_t expected_seq, uint16_t *family_id_out);
int gp_ipc_parse_ack(const uint8_t *msg, size_t len, uint32_t expected_seq, int32_t *err_out);

size_t gp_ipc_build_register_pid(uint8_t *buf, size_t cap, uint16_t family_id, uint32_t seq, uint32_t pid,
				 int want_ack);
size_t gp_ipc_build_ctrl(uint8_t *buf, size_t cap, uint16_t family_id, uint32_t seq, uint32_t pid, uint32_t cmd);

/* Parse a raw buffer received from GoPro's kernel gopro_chan_cb.
 * Returns 1 if a valid 0x540 streaming packet was parsed (payload_size may be 0
 * or a positive multiple of 188 <= 1316 starting with 0x47), 0 if a non-stream
 * Netlink message (safe to skip), -1 if malformed. */
int gp_ipc_parse_stream_pkt(const uint8_t *raw, size_t raw_len, struct gp_ipc_stream_pkt *out);

/* Update IPC continuity tracker; returns number of missing ipc_cnt packets (0 if contiguous). */
uint32_t gp_ipc_seq_update(struct gp_ipc_seq *s, uint32_t ipc_cnt);

#ifdef __linux__
struct gp_ipc_client {
	int fd;
	uint16_t family_id;
	uint32_t local_pid;
	uint32_t seq;
	int rcvbuf_actual;
};

int gp_ipc_open(struct gp_ipc_client *c, const char *family_name, int rcvbuf_bytes);
int gp_ipc_reregister_pid(struct gp_ipc_client *c);
int gp_ipc_send_ctrl(struct gp_ipc_client *c, uint32_t cmd);
void gp_ipc_close(struct gp_ipc_client *c);
#endif

#endif /* H4UVC_GP_IPC_H */
