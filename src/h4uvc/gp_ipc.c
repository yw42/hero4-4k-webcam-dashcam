// SPDX-License-Identifier: GPL-2.0
#define _GNU_SOURCE
#include "gp_ipc.h"

#include <string.h>

static inline void put_u16_le(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffU);
	p[1] = (uint8_t)((v >> 8) & 0xffU);
}

static inline void put_u32_le(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffU);
	p[1] = (uint8_t)((v >> 8) & 0xffU);
	p[2] = (uint8_t)((v >> 16) & 0xffU);
	p[3] = (uint8_t)((v >> 24) & 0xffU);
}

static inline uint16_t get_u16_le(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t get_u32_le(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline size_t align4(size_t n)
{
	return (n + 3U) & ~3U;
}

static void write_nl_genl_hdr(uint8_t *buf, uint32_t msg_len, uint16_t type, uint16_t flags, uint32_t seq,
			      uint32_t pid, uint8_t cmd, uint8_t ver)
{
	/* struct nlmsghdr (16 bytes) */
	put_u32_le(buf + 0, msg_len);
	put_u16_le(buf + 4, type);
	put_u16_le(buf + 6, flags);
	put_u32_le(buf + 8, seq);
	put_u32_le(buf + 12, pid);
	/* struct genlmsghdr (4 bytes) */
	buf[16] = cmd;
	buf[17] = ver;
	put_u16_le(buf + 18, 0);
}

size_t gp_ipc_build_getfamily(uint8_t *buf, size_t cap, uint32_t seq, uint32_t pid, const char *family_name)
{
	if (!buf || !family_name || !*family_name)
		return 0;
	size_t name_len = strlen(family_name) + 1U;
	if (name_len > 64U)
		return 0;
	size_t attr_len = 4U + name_len;
	size_t total_len = 20U + align4(attr_len);
	if (total_len > cap)
		return 0;
	memset(buf, 0, total_len);
	write_nl_genl_hdr(buf, (uint32_t)total_len, GP_GENL_ID_CTRL, GP_NLM_F_REQUEST, seq, pid,
			  GP_CTRL_CMD_GETFAMILY, GP_IPC_GENL_VERSION);
	put_u16_le(buf + 20, (uint16_t)attr_len);
	put_u16_le(buf + 22, GP_CTRL_ATTR_FAMILY_NAME);
	memcpy(buf + 24, family_name, name_len);
	return total_len;
}

int gp_ipc_parse_ack(const uint8_t *msg, size_t len, uint32_t expected_seq, int32_t *err_out)
{
	if (!msg || len < 20U)
		return 0;
	uint32_t nlmsg_len = get_u32_le(msg + 0);
	uint16_t nlmsg_type = get_u16_le(msg + 4);
	uint32_t nlmsg_seq = get_u32_le(msg + 8);
	if (nlmsg_type != GP_NLMSG_ERROR || nlmsg_seq != expected_seq || nlmsg_len < 20U || nlmsg_len > len)
		return 0;
	if (err_out)
		*err_out = (int32_t)get_u32_le(msg + 16);
	return 1;
}

int gp_ipc_parse_family_id(const uint8_t *msg, size_t len, uint32_t expected_seq, uint16_t *family_id_out)
{
	if (!msg || !family_id_out || len < 20U)
		return -1;
	uint32_t nlmsg_len = get_u32_le(msg + 0);
	uint16_t nlmsg_type = get_u16_le(msg + 4);
	uint32_t nlmsg_seq = get_u32_le(msg + 8);
	if (nlmsg_len < 20U || nlmsg_len > len)
		return -1;
	if (nlmsg_seq != expected_seq)
		return 0;
	if (nlmsg_type == GP_NLMSG_ERROR) {
		int32_t err = (int32_t)get_u32_le(msg + 16);
		return err < 0 ? (int)err : -1;
	}
	if (nlmsg_type != GP_GENL_ID_CTRL)
		return 0;
	size_t off = 20U;
	while (off + 4U <= nlmsg_len) {
		uint16_t alen = get_u16_le(msg + off);
		uint16_t atype = get_u16_le(msg + off + 2U) & 0x3fffU;
		if (alen < 4U || off + alen > nlmsg_len)
			return -1;
		if (atype == GP_CTRL_ATTR_FAMILY_ID && alen >= 6U) {
			uint16_t id = get_u16_le(msg + off + 4U);
			if (id == 0)
				return -1;
			*family_id_out = id;
			return 1;
		}
		size_t step = align4(alen);
		if (step == 0 || off + step > nlmsg_len)
			break;
		off += step;
	}
	return -1;
}

size_t gp_ipc_build_register_pid(uint8_t *buf, size_t cap, uint16_t family_id, uint32_t seq, uint32_t pid,
				 int want_ack)
{
	if (!buf || cap < 20U || family_id == 0)
		return 0;
	uint16_t flags = GP_NLM_F_REQUEST | (want_ack ? GP_NLM_F_ACK : 0);
	write_nl_genl_hdr(buf, 20U, family_id, flags, seq, pid, GP_IPC_GENL_CMD_REG_PID, GP_IPC_GENL_VERSION);
	return 20U;
}

size_t gp_ipc_build_ctrl(uint8_t *buf, size_t cap, uint16_t family_id, uint32_t seq, uint32_t pid, uint32_t cmd)
{
	if (!buf || cap < 28U || family_id == 0)
		return 0;
	write_nl_genl_hdr(buf, 28U, family_id, GP_NLM_F_REQUEST, seq, pid, GP_IPC_GENL_CMD_SEND, GP_IPC_GENL_VERSION);
	/* struct nlattr (4 bytes) + uint32_t cmd (4 bytes) */
	put_u16_le(buf + 20, 8U);
	put_u16_le(buf + 22, GP_IPC_GENL_ATTR_DATA);
	put_u32_le(buf + 24, cmd);
	return 28U;
}

int gp_ipc_parse_stream_pkt(const uint8_t *raw, size_t raw_len, struct gp_ipc_stream_pkt *out)
{
	if (!raw || !out || raw_len < GP_IPC_KERNEL_PREFIX)
		return -1;
	/* Kernel gopro_chan_cb (0x4028d1b4):
	 *   [0..3] = skb->len (typically 1352 = ALIGN(6 + 1344, 4))
	 *   [4..5] = uint16_t ipc_len (1344 = 0x540 for streaming packets)
	 *   [6..6+ipc_len-1] = RTOS streamer_send message
	 * Standard Netlink control/error frames have nlmsg_type (e.g. 2) in [4..5]
	 * and are cleanly skipped when ipc_len != GP_IPC_STREAM_PKT_SIZE. */
	uint16_t ipc_len = get_u16_le(raw + 4U);
	if (ipc_len != GP_IPC_STREAM_PKT_SIZE)
		return 0;
	if (raw_len < GP_IPC_KERNEL_PREFIX + (size_t)ipc_len)
		return -1;

	const uint8_t *p = raw + GP_IPC_KERNEL_PREFIX;
	out->frame_type = get_u32_le(p + 0x00U);
	out->frame_cnt = get_u32_le(p + 0x04U);
	out->ipc_cnt = get_u32_le(p + 0x08U);
	out->gop_cnt = get_u32_le(p + 0x0cU);
	out->eof = get_u32_le(p + 0x10U);
	out->eog = get_u32_le(p + 0x14U);
	out->payload_size = get_u32_le(p + 0x18U);
	out->ts = p + GP_IPC_STREAM_HDR_SIZE;

	if (out->frame_type > GP_IPC_MAX_FRAME_TYPE)
		return -1;
	if (out->payload_size == 0)
		return 1;
	if (out->payload_size > GP_IPC_MAX_TS_PAYLOAD || (out->payload_size % 188U) != 0)
		return -1;
	if (out->ts[0] != 0x47U)
		return -1;
	return 1;
}

uint32_t gp_ipc_seq_update(struct gp_ipc_seq *s, uint32_t ipc_cnt)
{
	if (!s)
		return 0;
	if (!s->initialized) {
		s->initialized = 1;
		s->last_ipc_cnt = ipc_cnt;
		return 0;
	}
	uint32_t expected = s->last_ipc_cnt + 1U;
	s->last_ipc_cnt = ipc_cnt;
	if (ipc_cnt == expected)
		return 0;
	/* Treat small forward jumps as dropped packets; huge wrap/reset counts as 1 gap. */
	uint32_t diff = ipc_cnt - expected;
	return diff <= 100000U ? diff : 1U;
}

#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int send_nl_raw(int fd, const uint8_t *buf, size_t len)
{
	struct sockaddr_nl dst;
	memset(&dst, 0, sizeof(dst));
	dst.nl_family = AF_NETLINK;
	ssize_t n = sendto(fd, buf, len, 0, (struct sockaddr *)&dst, sizeof(dst));
	return (n == (ssize_t)len) ? 0 : -1;
}

static double mono_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int gp_ipc_open(struct gp_ipc_client *c, const char *family_name, int rcvbuf_bytes)
{
	if (!c || !family_name)
		return -1;
	memset(c, 0, sizeof(*c));
	c->fd = -1;

	int fd = socket(AF_NETLINK, SOCK_RAW, NETLINK_GENERIC);
	if (fd < 0)
		return -1;

	/* Raise receive buffer before binding/registering PID so 4K IDR bursts
	 * never overflow Netlink (libgpipc.so hardcoded 131072 bytes). */
	int req = rcvbuf_bytes > 0 ? rcvbuf_bytes : GP_IPC_RCVBUF_TARGET;
#ifdef SO_RCVBUFFORCE
	if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &req, sizeof(req)) < 0)
#endif
		(void)setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &req, sizeof(req));
	socklen_t optlen = sizeof(c->rcvbuf_actual);
	if (getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &c->rcvbuf_actual, &optlen) < 0)
		c->rcvbuf_actual = 0;

	struct sockaddr_nl sa;
	memset(&sa, 0, sizeof(sa));
	sa.nl_family = AF_NETLINK;
	sa.nl_pid = 0; /* kernel autobind assigns a unique non-zero portid */
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0)
		goto fail;
	socklen_t salen = sizeof(sa);
	if (getsockname(fd, (struct sockaddr *)&sa, &salen) < 0 || sa.nl_pid == 0)
		goto fail;
	c->local_pid = sa.nl_pid;
	c->seq = 1U;

	/* Step 1: resolve Generic Netlink family ID via nlctrl. */
	uint8_t reqbuf[128];
	uint32_t fam_seq = c->seq++;
	size_t rlen = gp_ipc_build_getfamily(reqbuf, sizeof(reqbuf), fam_seq, c->local_pid, family_name);
	if (!rlen || send_nl_raw(fd, reqbuf, rlen) < 0)
		goto fail;

	uint8_t rsp[4096];
	double deadline = mono_s() + 3.0;
	int got_fam = 0;
	while (mono_s() < deadline) {
		struct pollfd p = {.fd = fd, .events = POLLIN};
		int prc = poll(&p, 1, 200);
		if (prc < 0) {
			if (errno == EINTR)
				continue;
			goto fail;
		}
		if (prc == 0)
			continue;
		ssize_t n = recv(fd, rsp, sizeof(rsp), 0);
		if (n < 0) {
			if (errno == EINTR || errno == EAGAIN || errno == ENOBUFS)
				continue;
			goto fail;
		}
		int rc = gp_ipc_parse_family_id(rsp, (size_t)n, fam_seq, &c->family_id);
		if (rc == 1) {
			got_fam = 1;
			break;
		}
		if (rc < 0)
			goto fail;
	}
	if (!got_fam)
		goto fail;

	/* Step 2: register our Netlink portid with kernel chan[1].pid (cmd=3)
	 * with NLM_F_ACK so we synchronously confirm registration before streaming. */
	uint32_t reg_seq = c->seq++;
	rlen = gp_ipc_build_register_pid(reqbuf, sizeof(reqbuf), c->family_id, reg_seq, c->local_pid, 1);
	if (!rlen || send_nl_raw(fd, reqbuf, rlen) < 0)
		goto fail;

	deadline = mono_s() + 3.0;
	int got_ack = 0;
	while (mono_s() < deadline) {
		struct pollfd p = {.fd = fd, .events = POLLIN};
		int prc = poll(&p, 1, 200);
		if (prc < 0) {
			if (errno == EINTR)
				continue;
			goto fail;
		}
		if (prc == 0)
			continue;
		ssize_t n = recv(fd, rsp, sizeof(rsp), 0);
		if (n < 0) {
			if (errno == EINTR || errno == EAGAIN || errno == ENOBUFS)
				continue;
			goto fail;
		}
		int32_t err = -1;
		if (gp_ipc_parse_ack(rsp, (size_t)n, reg_seq, &err)) {
			if (err != 0)
				goto fail;
			got_ack = 1;
			break;
		}
		/* Ignore any in-flight 0x540 streaming packets if RTOS was already running. */
	}
	if (!got_ack)
		goto fail;

	int fl = fcntl(fd, F_GETFL, 0);
	if (fl >= 0)
		(void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
	c->fd = fd;
	return 0;

fail:
	close(fd);
	c->fd = -1;
	return -1;
}

int gp_ipc_reregister_pid(struct gp_ipc_client *c)
{
	if (!c || c->fd < 0 || c->family_id == 0)
		return -1;
	uint8_t reqbuf[32];
	size_t rlen = gp_ipc_build_register_pid(reqbuf, sizeof(reqbuf), c->family_id, c->seq++, c->local_pid, 0);
	return rlen ? send_nl_raw(c->fd, reqbuf, rlen) : -1;
}

int gp_ipc_send_ctrl(struct gp_ipc_client *c, uint32_t cmd)
{
	if (!c || c->fd < 0 || c->family_id == 0)
		return -1;
	uint8_t reqbuf[32];
	size_t rlen = gp_ipc_build_ctrl(reqbuf, sizeof(reqbuf), c->family_id, c->seq++, c->local_pid, cmd);
	return rlen ? send_nl_raw(c->fd, reqbuf, rlen) : -1;
}

void gp_ipc_close(struct gp_ipc_client *c)
{
	if (!c)
		return;
	if (c->fd >= 0) {
		close(c->fd);
		c->fd = -1;
	}
}
#endif /* __linux__ */
