// SPDX-License-Identifier: GPL-2.0
/*
 * h4uvc: camera-side server for the h4cam UVC gadget (HERO4 Black, Linux 3.8).
 *
 * Takes gpStream's preview locally (MPEG-TS in UDP datagrams, see
 * docs/findings.md), keeps it alive, demuxes the H.264 stream and queues one
 * access unit per V4L2 output buffer on the UVC gadget's video device. Answers
 * the host's UVC probe/commit requests and starts streaming on commit (bulk
 * mode has no alternate setting to signal it).
 *
 *   h4uvc [/dev/video0]
 *
 * gpStream sends to the address that issued the HTTP restart (REMOTE_ADDR) on
 * port 8554, where it also listens for keep-alives on 0.0.0.0:8554. So the HTTP
 * requests go out from 127.0.0.2, and the stream to 127.0.0.2:8554 is picked up
 * with a raw UDP socket: binding 8554 ourselves would make every new gpStream
 * fail with "bind error".
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usb/video.h>
#include <linux/videodev2.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "gp_ipc.h"
#include "sps.h"
#include "ts-demux.h"
#include "../h4dash/json.h"

/* --- UVC gadget userspace API (drivers/usb/gadget/uvc.h) ------------------ */
#define UVC_EVENT_CONNECT (V4L2_EVENT_PRIVATE_START + 0)
#define UVC_EVENT_DISCONNECT (V4L2_EVENT_PRIVATE_START + 1)
#define UVC_EVENT_STREAMON (V4L2_EVENT_PRIVATE_START + 2)
#define UVC_EVENT_STREAMOFF (V4L2_EVENT_PRIVATE_START + 3)
#define UVC_EVENT_SETUP (V4L2_EVENT_PRIVATE_START + 4)
#define UVC_EVENT_DATA (V4L2_EVENT_PRIVATE_START + 5)

struct uvc_request_data {
	int32_t length;
	uint8_t data[60];
};

struct uvc_event {
	union {
		enum usb_device_speed speed;
		struct usb_ctrlrequest req;
		struct uvc_request_data data;
	};
};

#define UVCIOC_SEND_RESPONSE _IOW('U', 1, struct uvc_request_data)

/* --- configuration ---------------------------------------------------------- */
#define CAMERA "127.0.0.1"
#define LOCAL "127.0.0.2"
#define STREAM_PORT 8554
#define KEEP_ALIVE "_GPHD_:0:0:2:0.000000\n"
/* UVC frame index (h4cam.c) → size, and the preview window (setting 64) that
 * gives it on the --idle1080 firmware: 0 keeps the mode's own 1920x1080, 7 asks
 * for 1280x720. Switching needs only a stream restart, no mode rebuild. */
static struct {
	int width, height, window;
} frames[] = {{0, 0, 0}, {1920, 1080, 0}, {1280, 720, 7}};
static int g_fourk;
static int g_use_gpstream; /* 0 = direct Generic Netlink "streaming" (default), 1 = legacy gpStream UDP */
static int g_nframes = 2;
static size_t g_max_frame = 512 * 1024;
static int g_window; /* setting 64 asked for last */
static volatile double g_last_restart;
static volatile int g_shutting_down;
static volatile sig_atomic_t g_stop_signal;
static struct gp_ipc_client g_ipc = {.fd = -1};
static pthread_mutex_t g_ipc_lock = PTHREAD_MUTEX_INITIALIZER;
static struct gp_ipc_seq g_ipc_seq;
static unsigned long g_ipc_gaps;
static unsigned long g_nl_enobufs;
static unsigned long g_ipc_bad;
#define FRAME_INTERVAL 333667 /* 100 ns units, 29.97 fps */
#define BULK_PAYLOAD 16384    /* h4cam bulk_payload */
#define NBUFS 4
#define HDR_END_OF_FRAME 0x02
#define H4UVC_EXIT_POWEROFF 42
#define UNPLUG_POWEROFF_SECS 3.0

/* Ambarella A9 hardware USB VBUS status: VIC_RAW_STA_REG bit 0 (USBVBUS_IRQ).
 * Same physical address verified on hardware in h4dash (-r4). Stays 1 whenever
 * 5V USB VBUS is present (unaffected by USB reset or Selective Suspend) and
 * drops immediately to 0 on cable unplug. */
#define AMBA_VIC_PHYS_PAGE  0x60003000UL
#define AMBA_VIC_RAW_STA    0x08U

static volatile uint32_t *g_vic_page;
static int g_vic_err;

struct webcam_power {
	int seen_vbus;
	double lost_at;
};

static void vbus_init(void)
{
	int fd = open("/dev/mem", O_RDONLY | O_SYNC);
	if (fd < 0) {
		g_vic_err = errno;
		return;
	}
	void *p = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, (off_t)AMBA_VIC_PHYS_PAGE);
	if (p == MAP_FAILED) {
		g_vic_err = errno;
		close(fd);
		return;
	}
	close(fd);
	g_vic_page = (volatile uint32_t *)p;
}

static int vbus_now(void)
{
	if (!g_vic_page)
		return -1;
	return (g_vic_page[AMBA_VIC_RAW_STA / 4] & 1u) ? 1 : 0;
}

static int webcam_power_step(struct webcam_power *pw, int vbus, double now)
{
	if (vbus == 1) {
		pw->seen_vbus = 1;
		pw->lost_at = -1.0;
		return 0;
	}
	if (vbus != 0 || !pw->seen_vbus) {
		pw->lost_at = -1.0;
		return 0;
	}
	if (pw->lost_at < 0.0) {
		pw->lost_at = now;
		return 0;
	}
	return (now - pw->lost_at >= UNPLUG_POWEROFF_SECS) ? 1 : 0;
}

static double now_s(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

/* The launcher sends diagnostics to RAM (/tmp). */
static void say(const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	fprintf(stderr, "[%9.3f] ", now_s());
	vfprintf(stderr, fmt, a);
	fputc('\n', stderr);
	va_end(a);
	fflush(stderr);
}

/* --- camera HTTP API ------------------------------------------------------- */

/* GET /gp/gpControl<path> from LOCAL; returns the HTTP status, 0 on failure. */
static int api(const char *path, char *body, size_t body_size)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0), status = 0;
	struct sockaddr_in src = {.sin_family = AF_INET}, dst = {.sin_family = AF_INET, .sin_port = htons(80)};
	struct timeval tv = {.tv_sec = 8};
	inet_pton(AF_INET, LOCAL, &src.sin_addr);
	inet_pton(AF_INET, CAMERA, &dst.sin_addr);
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (bind(fd, (struct sockaddr *)&src, sizeof(src)) < 0 || connect(fd, (struct sockaddr *)&dst, sizeof(dst)) < 0)
		goto out;
	char req[256], buf[16384];
	int n = snprintf(req, sizeof(req), "GET /gp/gpControl%s HTTP/1.0\r\nHost: " CAMERA "\r\n\r\n", path);
	if (send(fd, req, n, 0) != n)
		goto out;
	size_t got = 0;
	ssize_t r;
	while (got < sizeof(buf) - 1 && (r = recv(fd, buf + got, sizeof(buf) - 1 - got, 0)) > 0)
		got += r;
	buf[got] = 0;
	if (sscanf(buf, "HTTP/%*s %d", &status) != 1)
		status = 0;
	if (body) {
		/* The camera's server ends its last header with a bare \n, then \r\n. */
		char *b = buf;
		while ((b = strchr(b, '\n')) && b[1] != '\n' && !(b[1] == '\r' && b[2] == '\n'))
			b++;
		snprintf(body, body_size, "%s", b ? b + (b[1] == '\n' ? 2 : 3) : "");
	}
out:
	close(fd);
	return status;
}

/* A field of the "status" object, or of "settings" with settings != 0. */
static int json_field(const char *json, const char *key, int settings)
{
	char k[16];
	const char *start = settings ? strstr(json, "\"settings\"") : json;
	if (!start)
		return -1;
	snprintf(k, sizeof(k), "\"%s\":", key);
	const char *p = strstr(start, k);
	return p ? atoi(p + strlen(k)) : -1;
}

/* Idle preview: 2.7K SuperView 30, then a photo → video rebuild (the preview
 * only picks up settings on a rebuild). Its idle preview is entry 62 in stock
 * firmware, the same as 1080 SuperView 30 (1080p on --idle1080); --idlefull
 * points it at entry 63, the same framing read from the full sensor.
 * H4UVC_RES overrides the resolution setting (8 = 1080 SuperView, binned).
 * gpStream keeps up with 8 Mbps at nice -20; H4UVC_BITRATE overrides it. */
/* Log every preset request. The mode change below is what moves the RTOS out of
 * its own USB mode, and a non-200 here used to leave no trace at all on the
 * card, which made "the host never saw us" impossible to explain away. */
static void preset_call(const char *path)
{
	say("preset %s -> %d", path, api(path, NULL, 0));
}

/* Upstream documents the failure this guards against: once the RTOS leaves its
 * own USB mode (any mode command) with Wi-Fi idle, it suspends Linux and "the
 * USB link stays active but nothing answers"; CSI key 0x43 asks it not to.
 * h4.sh sets it once at startup, but the RTOS looks like it drops the flag when
 * it enters USB mode itself, so re-assert it around every mode command.
 * Fire and forget: h4csi blocks when the gpNet mailbox is missing, and this
 * runs on the thread that also feeds the stream. */
static void sleep_guard(const char *when)
{
	const char *csi = getenv("H4CSI");
	char cmd[512];

	if (!csi || !*csi) {
		say("sleep guard %s: H4CSI unset, skipped", when);
		return;
	}
	say("sleep guard %s: h4csi set 0x43 1", when);
	snprintf(cmd, sizeof(cmd), "%s set 0x43 1 >/dev/null 2>&1 &", csi);
	if (system(cmd) != 0)
		say("sleep guard %s: could not run %s", when, csi);
}

static int apply_preset(void)
{
	if (g_fourk) {
		/* Unified/4K firmware supplies an 8 Mbps primary stream; setting 62
		 * controls only the unused secondary encoder. Mode 1 -> 0 rebuilds
		 * the DSP idle graph after runtime arming updated 0x0402fea0. */
		const char *settings[] = {
			"/command/sub_mode?mode=0&sub_mode=0",
			"/setting/57/0",
			"/setting/2/1",
			"/setting/3/8",
			"/setting/4/0",
			"/command/mode?p=1",
			"/command/mode?p=0",
		};
		for (size_t i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) {
			char body[4096];
			struct json reply;
			int status = api(settings[i], body, sizeof(body));
			if (status != 200 || parse(&reply, body) != 0 || !command_accepted(&reply)) {
				say("4K preset %s failed: http=%d body=%.80s", settings[i], status, status ? body : "");
				return -1;
			}
			say("4K preset %s -> %d ok", settings[i], status);
			if (i >= 5)
				sleep(3);
		}
		/* Readback verification: confirm 4K / 30(29.97) / Wide / NTSC / Video mode. */
		char stbuf[16384];
		struct json stj;
		if (api("/status", stbuf, sizeof(stbuf)) != 200 || parse(&stj, stbuf) != 0) {
			say("4K preset readback failed: /status unavailable or invalid JSON");
			return -1;
		}
		int sto = member(&stj, 0, "status");
		int seo = member(&stj, 0, "settings");
		int mode = field(&stj, sto, "43");
		int ntsc = field(&stj, seo, "57");
		int res = field(&stj, seo, "2");
		int fps = field(&stj, seo, "3");
		int fov = field(&stj, seo, "4");
		say("4K preset readback: mode=%d ntsc=%d res=%d fps=%d fov=%d", mode, ntsc, res, fps, fov);
		if (mode != 0 || ntsc != 0 || res != 1 || fps != 8 || fov != 0) {
			say("4K preset readback mismatch: expected mode=0 ntsc=0 res=1 fps=8 fov=0");
			return -1;
		}
		say("4K main-stream preset applied and verified; waiting for verified SPS and PTS");
		return 0;
	}
	char path[48], window[24], res[24];
	const char *br = getenv("H4UVC_BITRATE"), *r = getenv("H4UVC_RES");
	snprintf(path, sizeof(path), "/setting/62/%d", br ? atoi(br) : 8000000);
	snprintf(window, sizeof(window), "/setting/64/%d", g_window);
	snprintf(res, sizeof(res), "/setting/2/%d", r ? atoi(r) : 8);
	say("preset %s 30 fps, %s, %s", res, window, path);
	preset_call(res);
	preset_call("/setting/3/8");
	preset_call("/setting/4/0");
	preset_call("/command/mode?p=1");
	sleep(3);
	preset_call("/command/mode?p=0");
	sleep(3);
	preset_call(window);
	preset_call(path);
	return 0;
}

/* gpStream reads the preview from the RTOS over IPC. On the single Linux core,
 * with the UVC path busy too, it falls behind and the RTOS drops the tail of
 * frames (5-11 losses per 10 s). At nice -20 that drops to ~0.4 per 10 s, the
 * same as without webcam mode. It is a new process after every restart, so
 * check on every poll. */
static void on_stop_signal(int sig)
{
	(void)sig;
	g_stop_signal = 1;
}

/* Stop any pre-existing stock gpStream process before taking direct ownership of
 * the kernel Generic Netlink "streaming" channel, so it cannot later send a stray
 * stop(1) control message on exit. */
static void stop_stray_gpstream(void)
{
	int killed = 0;
	DIR *proc = opendir("/proc");
	struct dirent *e;
	if (!proc)
		return;
	while ((e = readdir(proc))) {
		char path[64], comm[32] = "";
		int pid = atoi(e->d_name);
		if (pid <= 0)
			continue;
		snprintf(path, sizeof(path), "/proc/%d/comm", pid);
		FILE *f = fopen(path, "r");
		if (!f)
			continue;
		if (fgets(comm, sizeof(comm), f) && !strncmp(comm, "gpStream", 8)) {
			if (kill(pid, SIGINT) == 0) {
				say("direct ipc: sent SIGINT to stray gpStream %d", pid);
				killed = 1;
			}
		}
		fclose(f);
	}
	closedir(proc);
	if (killed)
		usleep(250000);
}

static void boost_gpstream(void)
{
	if (!g_use_gpstream)
		return;
	DIR *proc = opendir("/proc");
	struct dirent *e;
	if (!proc)
		return;
	while ((e = readdir(proc))) {
		char path[64], comm[32] = "";
		int pid = atoi(e->d_name);
		if (pid <= 0)
			continue;
		snprintf(path, sizeof(path), "/proc/%d/comm", pid);
		FILE *f = fopen(path, "r");
		if (!f)
			continue;
		if (fgets(comm, sizeof(comm), f) && !strncmp(comm, "gpStream", 8) &&
		    getpriority(PRIO_PROCESS, pid) != -20) {
			setpriority(PRIO_PROCESS, pid, -20);
			say("gpStream %d: nice -20", pid);
		}
		fclose(f);
	}
	closedir(proc);
}

/* Keep kernel messages off the serial console (they still reach dmesg).
 * GoPro's gpStream driver logs "received 500 packets" at KERN_ERR every
 * ~0.6 s; at 115200 baud each line holds the CPU ~4 ms with interrupts off,
 * the microphone misses 3-4 USB frames and macOS replays 250 ms old audio.
 * Checked on every poll: GoPro's init (S65gopro2) sets "dmesg -n6" after the
 * card hook has run. */
static void quiet_console(void)
{
	char level[64] = "";
	FILE *f = fopen("/proc/sys/kernel/printk", "r+");
	if (!f)
		return;
	if (fgets(level, sizeof(level), f) && atoi(level) > 1) {
		rewind(f);
		fputs("1", f);
		say("console loglevel %d -> 1", atoi(level));
	}
	fclose(f);
}

static void stop_stream_direct(void)
{
	if (g_use_gpstream)
		return;
	pthread_mutex_lock(&g_ipc_lock);
	if (g_ipc.fd >= 0) {
		int rc = gp_ipc_send_ctrl(&g_ipc, GP_IPC_CTRL_STOP);
		say("stop stream (direct netlink) -> %d", rc);
	}
	pthread_mutex_unlock(&g_ipc_lock);
}

static void restart_stream(void)
{
	if (!g_use_gpstream) {
		pthread_mutex_lock(&g_ipc_lock);
		int rc = -1;
		if (g_ipc.fd >= 0) {
			(void)gp_ipc_reregister_pid(&g_ipc);
			(void)gp_ipc_send_ctrl(&g_ipc, GP_IPC_CTRL_STOP);
			usleep(100000);
			rc = gp_ipc_send_ctrl(&g_ipc, GP_IPC_CTRL_START);
		}
		pthread_mutex_unlock(&g_ipc_lock);
		say("restart stream (direct netlink) -> %d", rc);
		return;
	}
	int s = api("/execute?p1=gpStream&a1=proto_v2&c1=restart", NULL, 0);
	say("restart stream -> %d", s);
}

/* --- UVC ------------------------------------------------------------------- */
struct uvc {
	int fd;
	int streaming;
	void *mem[NBUFS];
	size_t len[NBUFS];
	int queued[NBUFS];
	struct uvc_streaming_control probe, commit;
	int control; /* 1 = probe, 2 = commit: the SET_CUR whose data comes next */
	int need_idr;
	struct h264_4k_guard guard;
	unsigned long frames, dropped;
	/* Counted before the streaming check: with no host commit the frames are
	 * parsed and thrown away, and the card could not distinguish "the encoder
	 * produced nothing" from "h4uvc never received anything". */
	unsigned long seen;
	unsigned long long seen_bytes;
	double last_300_t;
	unsigned long long last_300_bytes;
};

static void fill_control(struct uvc_streaming_control *c)
{
	memset(c, 0, sizeof(*c));
	c->bmHint = 1;
	c->bFormatIndex = 1;
	c->bFrameIndex = 1;
	c->dwFrameInterval = FRAME_INTERVAL;
	c->dwMaxVideoFrameSize = g_max_frame;
	c->dwMaxPayloadTransferSize = BULK_PAYLOAD;
	c->dwClockFrequency = 48000000;
	c->bmFramingInfo = 3; /* FID required, EOF present */
	c->bPreferedVersion = 1;
	c->bMinVersion = 1;
	c->bMaxVersion = 1;
}

static void stream_off(struct uvc *u)
{
	int type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
	if (u->streaming)
		ioctl(u->fd, VIDIOC_STREAMOFF, &type);
	for (int i = 0; i < NBUFS; i++)
		if (u->mem[i])
			munmap(u->mem[i], u->len[i]);
	memset(u->mem, 0, sizeof(u->mem));
	struct v4l2_requestbuffers rb = {.count = 0, .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP};
	ioctl(u->fd, VIDIOC_REQBUFS, &rb);
	u->streaming = 0;
	say("stream off");
}

static int stream_on(struct uvc *u)
{
	stream_off(u);
	struct v4l2_format fmt = {.type = V4L2_BUF_TYPE_VIDEO_OUTPUT};
	int f = u->commit.bFrameIndex;
	fmt.fmt.pix.width = frames[f].width;
	fmt.fmt.pix.height = frames[f].height;
	fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_H264;
	fmt.fmt.pix.field = V4L2_FIELD_NONE;
	fmt.fmt.pix.sizeimage = g_max_frame;
	if (ioctl(u->fd, VIDIOC_S_FMT, &fmt) < 0) {
		say("S_FMT: %s", strerror(errno));
		goto fail;
	}
	struct v4l2_requestbuffers rb = {.count = NBUFS, .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP};
	if (ioctl(u->fd, VIDIOC_REQBUFS, &rb) < 0 || rb.count < NBUFS) {
		say("REQBUFS: %s (%u)", strerror(errno), rb.count);
		goto fail;
	}
	for (int i = 0; i < NBUFS; i++) {
		struct v4l2_buffer b = {.index = i, .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP};
		if (ioctl(u->fd, VIDIOC_QUERYBUF, &b) < 0) {
			say("QUERYBUF: %s", strerror(errno));
			goto fail;
		}
		u->len[i] = b.length;
		u->mem[i] = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, u->fd, b.m.offset);
		if (u->mem[i] == MAP_FAILED) {
			u->mem[i] = NULL;
			say("mmap: %s", strerror(errno));
			goto fail;
		}
		u->queued[i] = 0;
	}
	int type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
	if (ioctl(u->fd, VIDIOC_STREAMON, &type) < 0) {
		say("STREAMON: %s", strerror(errno));
		goto fail;
	}
	u->streaming = 1;
	u->need_idr = 1;
	memset(&u->guard, 0, sizeof(u->guard));
	u->frames = u->dropped = 0;
	say("stream on: H.264 %dx%d, %d buffers of %zu bytes", frames[f].width, frames[f].height, NBUFS, u->len[0]);
	return 0;
fail:
	stream_off(u);
	return -1;
}

static void respond(struct uvc *u, const void *data, int len)
{
	/* data == NULL with len > 0 accepts a SET_CUR data phase. */
	struct uvc_request_data r = {.length = len};
	if (data && len > 0)
		memcpy(r.data, data, len > 60 ? 60 : len);
	if (ioctl(u->fd, UVCIOC_SEND_RESPONSE, &r) < 0)
		say("SEND_RESPONSE: %s", strerror(errno));
}

static void handle_setup(struct uvc *u, const struct usb_ctrlrequest *req)
{
	int cs = req->wValue >> 8, entity = req->wIndex >> 8, intf = req->wIndex & 0xff;
	int len = req->wLength;
	u->control = 0;
	struct uvc_streaming_control c;

	say("setup %02x %02x value %04x index %04x length %d", req->bRequestType, req->bRequest, req->wValue,
	    req->wIndex, len);

	/* Probe/commit live on the streaming interface (the second UVC one; ECM
	 * takes the first two interface numbers). Anything else: stall. */
	if ((req->bRequestType & USB_TYPE_MASK) != USB_TYPE_CLASS || entity != 0 || intf != 3 ||
	    (cs != UVC_VS_PROBE_CONTROL && cs != UVC_VS_COMMIT_CONTROL)) {
		respond(u, NULL, -1);
		return;
	}
	int size = len < (int)sizeof(c) ? len : (int)sizeof(c);
	switch (req->bRequest) {
	case UVC_SET_CUR:
		if (len < 26 || len > (int)sizeof(c)) {
			u->control = 0;
			respond(u, NULL, -1);
			break;
		}
		u->control = cs;
		respond(u, NULL, len); /* accept the data phase; it arrives as UVC_EVENT_DATA */
		break;
	case UVC_GET_CUR:
		respond(u, cs == UVC_VS_PROBE_CONTROL ? &u->probe : &u->commit, size);
		break;
	case UVC_GET_MIN:
	case UVC_GET_MAX:
	case UVC_GET_DEF:
		fill_control(&c);
		respond(u, &c, size);
		break;
	case UVC_GET_RES:
		memset(&c, 0, sizeof(c));
		respond(u, &c, size);
		break;
	case UVC_GET_LEN: {
		uint8_t l[2] = {sizeof(c) & 0xff, sizeof(c) >> 8};
		respond(u, l, 2);
		break;
	}
	case UVC_GET_INFO: {
		uint8_t info = 3; /* GET and SET supported */
		respond(u, &info, 1);
		break;
	}
	default:
		respond(u, NULL, -1);
	}
}

static void handle_data(struct uvc *u, const struct uvc_request_data *d)
{
	if (d->length < 26 || d->length > (int)sizeof(struct uvc_streaming_control) ||
	    (u->control != UVC_VS_PROBE_CONTROL && u->control != UVC_VS_COMMIT_CONTROL)) {
		u->control = 0;
		respond(u, NULL, -1);
		return;
	}
	struct uvc_streaming_control c;
	fill_control(&c);
	/* One format, two frame sizes, one interval; take what the host sent for
	 * the rest but keep our limits. */
	memcpy(&c, d->data, d->length < (int)sizeof(c) ? d->length : (int)sizeof(c));
	if (g_fourk && u->control == UVC_VS_COMMIT_CONTROL &&
	    (c.bFormatIndex != 1 || c.bFrameIndex != 1 || c.dwFrameInterval != FRAME_INTERVAL)) {
		u->control = 0;
		respond(u, NULL, -1);
		return;
	}
	c.bFormatIndex = 1;
	if (c.bFrameIndex < 1 || c.bFrameIndex > g_nframes)
		c.bFrameIndex = 1;
	c.dwFrameInterval = FRAME_INTERVAL;
	c.dwMaxVideoFrameSize = g_max_frame;
	c.dwMaxPayloadTransferSize = BULK_PAYLOAD;
	if (u->control == UVC_VS_PROBE_CONTROL) {
		u->probe = c;
		say("probe set");
	} else if (u->control == UVC_VS_COMMIT_CONTROL) {
		u->commit = c;
		say("commit: starting stream, frame %d", c.bFrameIndex);
		if (!g_fourk && frames[c.bFrameIndex].window != g_window) {
			char path[24];
			g_window = frames[c.bFrameIndex].window;
			snprintf(path, sizeof(path), "/setting/64/%d", g_window);
			say("window %s -> %d", path, api(path, NULL, 0));
			restart_stream();
			g_last_restart = now_s();
		}
		stream_on(u);
	}
	u->control = 0;
}

static void handle_event(struct uvc *u)
{
	struct v4l2_event ev;
	if (ioctl(u->fd, VIDIOC_DQEVENT, &ev) < 0)
		return;
	struct uvc_event *e = (void *)&ev.u.data;
	switch (ev.type) {
	case UVC_EVENT_CONNECT:
		say("host connected (speed %d)", e->speed);
		break;
	case UVC_EVENT_DISCONNECT:
		say("host disconnected");
		stream_off(u);
		break;
	case UVC_EVENT_SETUP:
		handle_setup(u, &e->req);
		break;
	case UVC_EVENT_DATA:
		handle_data(u, &e->data);
		break;
	case UVC_EVENT_STREAMOFF:
		/* h4cam posts this when the host re-selects alt 0: the app closed the camera. */
		say("host stopped streaming");
		stream_off(u);
		break;
	case UVC_EVENT_STREAMON:
		break;
	}
}

/* Give finished buffers back to the free pool. */
static void reclaim(struct uvc *u)
{
	for (;;) {
		struct v4l2_buffer b = {.type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP};
		if (ioctl(u->fd, VIDIOC_DQBUF, &b) < 0)
			return;
		if (b.index < NBUFS)
			u->queued[b.index] = 0;
	}
}

/* Copy an Annex B access unit, rewriting its SPS for low delay (sps.c: the
 * camera's says one reorder frame, so decoders held every frame back by one).
 * Returns the bytes written, 0 if it doesn't fit. */
static size_t copy_au(uint8_t *dst, size_t cap, const uint8_t *es, size_t len)
{
	if (g_fourk) {
		if (len > cap)
			return 0;
		memcpy(dst, es, len);
		return len;
	}
	size_t o = 0, i = 0;
	while (i < len) {
		/* NAL starts after a 00 00 01; ends at the next start code. */
		size_t s = i;
		while (s + 2 < len && !(es[s] == 0 && es[s + 1] == 0 && es[s + 2] == 1))
			s++;
		if (s + 2 >= len)
			s = len;
		size_t h = s < len ? s + 3 : len, e = h;
		while (e + 2 < len && !(es[e] == 0 && es[e + 1] == 0 && es[e + 2] == 1))
			e++;
		if (e + 2 >= len)
			e = len;
		size_t end = e;
		while (end > h && end < len && es[end - 1] == 0)	/* zero byte of the next 4-byte start code */
			end--;
		uint8_t sps[300];
		size_t n = h < end && (es[h] & 0x1f) == 7 ? sps_low_delay(es + h, end - h, sps, sizeof(sps)) : 0;
		if (n) {
			if (o + (h - i) + n + (e - end) > cap)
				return 0;
			memcpy(dst + o, es + i, h - i);
			o += h - i;
			memcpy(dst + o, sps, n);
			o += n;
			memcpy(dst + o, es + end, e - end);
			o += e - end;
		} else {
			if (o + (e - i) > cap)
				return 0;
			memcpy(dst + o, es + i, e - i);
			o += e - i;
		}
		i = e;
	}
	return o;
}

static void queue_frame(struct uvc *u, const uint8_t *es, size_t len, int64_t pts, int damaged)
{
	u->seen++;
	u->seen_bytes += len;
	/* Every 300 access units is ~10 s at 29.97 fps. */
	if ((u->seen % 300) == 0) {
		double t = now_s();
		if (u->last_300_t > 0.0 && t > u->last_300_t) {
			double dt = t - u->last_300_t;
			double fps = 300.0 / dt;
			double mbps = (double)(u->seen_bytes - u->last_300_bytes) * 8.0 / (dt * 1e6);
			say("received %lu access units, %llu MB (%.2f fps, %.2f Mbps), streaming=%d, dropped=%lu, ipc_gaps=%lu, enobufs=%lu",
			    u->seen, u->seen_bytes >> 20, fps, mbps, u->streaming, u->dropped, g_ipc_gaps, g_nl_enobufs);
		} else {
			say("received %lu access units, %llu MB, streaming=%d, dropped=%lu, ipc_gaps=%lu, enobufs=%lu",
			    u->seen, u->seen_bytes >> 20, u->streaming, u->dropped, g_ipc_gaps, g_nl_enobufs);
		}
		u->last_300_t = t;
		u->last_300_bytes = u->seen_bytes;
	}
	if (!u->streaming)
		return;
	reclaim(u);
	if (g_fourk) {
		if (damaged)
			memset(&u->guard, 0, sizeof(u->guard));
		if (damaged || !h264_4k_accept(&u->guard, es, len, pts)) {
			if (!u->dropped)
				say("4K source rejected: need intact 3840x2160p29.97 SPS and 3003-tick PTS");
			u->need_idr = 1;
			u->dropped++;
			return;
		}
	}

	/* A frame is an IDR if it holds a NAL unit of type 5. */
	int idr = 0;
	for (size_t i = 0; i + 3 < len && !idr; i++)
		if (!es[i] && !es[i + 1] && es[i + 2] == 1 && (es[i + 3] & 0x1f) == 5)
			idr = 1;

	/* After a loss, a full queue or a fresh start, skip to the next IDR so the
	 * host's decoder never sees a frame with a missing reference. */
	if (damaged)
		u->need_idr = 1;
	if (u->need_idr && (!idr || damaged)) {
		u->dropped++;
		return;
	}
	int slot = -1;
	for (int i = 0; i < NBUFS; i++)
		if (!u->queued[i] && u->mem[i]) {
			slot = i;
			break;
		}
	if (slot < 0 || !(len = copy_au(u->mem[slot], u->len[slot], es, len))) {
		u->need_idr = 1;
		u->dropped++;
		return;
	}
	struct v4l2_buffer b = {.index = slot, .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP,
				.bytesused = len};
	if (ioctl(u->fd, VIDIOC_QBUF, &b) < 0) {
		say("QBUF: %s", strerror(errno));
		u->need_idr = 1;
		return;
	}
	u->queued[slot] = 1;
	u->need_idr = 0;
	u->frames++;
}

/* --- main loop ------------------------------------------------------------- */
static struct uvc g_uvc;

static void on_pes(void *opaque, enum ts_stream st, const uint8_t *es, size_t len, uint64_t t, int64_t pts,
		   bool damaged)
{
	if (st == TS_VIDEO)
		queue_frame(opaque, es, len, pts, damaged);
}

/* Camera status poll, on its own thread: an HTTP request takes up to ~200 ms,
 * and in the receive loop it held up the stream for that long every 3 s (the
 * microphone's buffer ran dry). The RTOS stops feeding the preview ~50 s after
 * the last HTTP request, so keep asking. */
static int g_preset;

static void *poll_thread(void *arg)
{
	char status[16384];
	int last_mode = -1, reactions = 0;
	double last_reaction = 0;
	for (;;) {
		if (g_shutting_down)
			break;
		boost_gpstream();
		quiet_console();
		if (g_shutting_down)
			break;
		if (api("/status", status, sizeof(status)) == 200) {
			if (g_shutting_down)
				break;
			int mode = json_field(status, "43", 0);
			/* Logged on every change. Whether the camera really leaves its own
			 * USB mode is what decides whether the host can see our gadget, and
			 * the card had no record of it before. */
			if (mode != last_mode) {
				say("camera status 43 = %d (7 = its own USB mode)", mode);
				last_mode = mode;
			}
			/* React to every entry into USB mode, not just the first: the RTOS
			 * made that transition when the host attached, and a latch would
			 * leave the second one unanswered. The floor and the cap keep a
			 * camera that flaps between modes from being preset to death. */
			if (mode == 7 && g_preset && reactions < 8 &&
			    now_s() - last_reaction >= 20) {
				reactions++;
				last_reaction = now_s();
				say("camera in USB mode (%d/8): leaving it, no preview until then",
				    reactions);
				sleep_guard("before preset");
				if (apply_preset() < 0)
					exit(1);
				sleep_guard("after preset");
				restart_stream();
				g_last_restart = now_s();
			}
		}
		sleep(3);
	}
	return NULL;
}

/* Read-only log access over the CDC ECM link.
 *
 * The strict 4K firmware must not write to the SD card at all, so the one
 * observation channel we have had so far - a log file in the card root - is not
 * available there. Webcam mode also has no shell. This serves the camera's own
 * logs over the USB Ethernet interface instead: plain HTTP on port 2324, no
 * writes anywhere, and it reads straight from /tmp so it works while the RTOS
 * owns the card.
 *
 *   curl http://169.254.77.1:2324/diag
 */
static void serve_file(int c, const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) {
		dprintf(c, "HTTP/1.0 404 Not Found\r\n\r\n%s: %s\n", path, strerror(errno));
		return;
	}
	dprintf(c, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nConnection: close\r\n\r\n");
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
		ssize_t off = 0;
		while (off < (ssize_t)n) {
			ssize_t w = write(c, buf + off, n - off);
			if (w <= 0)
				goto out;
			off += w;
		}
	}
out:
	fclose(f);
}

static void *log_server(void *arg)
{
	(void)arg;
	int s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0) {
		say("log server: socket failed: %s", strerror(errno));
		return NULL;
	}
	int one = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a;
	memset(&a, 0, sizeof(a));
	a.sin_family = AF_INET;
	a.sin_port = htons(2324);
	a.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
		say("log server: bind :2324 failed: %s", strerror(errno));
		close(s);
		return NULL;
	}
	listen(s, 4);
	say("log server on :2324 (/diag, /log, /udc)");
	for (;;) {
		int c = accept(s, NULL, NULL);
		if (c < 0) {
			usleep(200000);
			continue;
		}
		char req[256];
		ssize_t n = read(c, req, sizeof(req) - 1);
		if (n > 0) {
			req[n] = 0;
			if (!strncmp(req, "GET ", 4)) {
				const char *p = req + 4;
				if (!strncmp(p, "/diag", 5))
					serve_file(c, "/tmp/hero4-diag.log");
				else if (!strncmp(p, "/log", 4))
					serve_file(c, "/tmp/hero4-webcam.log");
				else if (!strncmp(p, "/udc", 4))
					serve_file(c, "/proc/ambarella/udc");
				else
					serve_file(c, "/tmp/hero4-diag.log");
			}
		}
		close(c);
	}
	return NULL;
}

static int clear_keep_awake_sync(void)
{
	const char *csi = getenv("H4CSI");
	char cmd[512];
	if (!csi || !*csi || access(csi, X_OK) != 0) {
		say("unplug shutdown: H4CSI unavailable");
		return -1;
	}
	int n = snprintf(cmd, sizeof(cmd), "%s set 0x43 0 >/dev/null 2>&1", csi);
	if (n < 0 || (size_t)n >= sizeof(cmd))
		return -1;
	int rc = system(cmd);
	if (rc != -1 && WIFEXITED(rc) && WEXITSTATUS(rc) == 0)
		return 0;
	say("unplug shutdown: h4csi set 0x43 0 failed (rc=%d)", rc);
	return -1;
}

static int shutdown_on_unplug(struct uvc *u)
{
	say("USB VBUS lost for >= %.0fs: shutting down safely (no SD sync)", UNPLUG_POWEROFF_SECS);
	g_shutting_down = 1;
	stream_off(u);
	stop_stream_direct();
	if (u->fd >= 0) {
		close(u->fd);
		u->fd = -1;
	}
	for (int attempt = 0; attempt < 5; attempt++) {
		if (vbus_now() == 1) {
			say("USB VBUS returned during shutdown teardown; aborting power-off");
			return 0;
		}
		if (clear_keep_awake_sync() == 0) {
			char body[4096];
			struct json reply;
			int status = api("/command/system/sleep", body, sizeof(body));
			if (status == 200 && parse(&reply, body) == 0 && command_accepted(&reply)) {
				say("unplug shutdown: /command/system/sleep accepted, exiting rc=%d", H4UVC_EXIT_POWEROFF);
				return 1;
			}
			say("unplug shutdown: sleep rejected (attempt %d, http=%d)", attempt + 1, status);
		}
		sleep(1);
	}
	say("unplug shutdown: sleep failed after retries");
	return 0;
}

int main(int argc, char **argv)
{
	/* -p: apply the preset (photo → video rebuild) before opening the device.
	 * Off by default: right after a mode switch the RTOS may suspend Linux. */
	int preset = 0;
	const char *dev = "/dev/video0";
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-p"))
			preset = 1;
		else if (!strcmp(argv[i], "--4k"))
			g_fourk = 1;
		else if (!strcmp(argv[i], "--gpstream"))
			g_use_gpstream = 1;
		else if (argv[i][0] != '-' && !strcmp(dev, "/dev/video0"))
			dev = argv[i];
		else {
			fprintf(stderr, "usage: h4uvc [--4k] [--gpstream] [-p] [/dev/video0]\n");
			return 1;
		}
	}
	if (!g_use_gpstream) {
		const char *tr = getenv("H4UVC_TRANSPORT");
		if (tr && !strcmp(tr, "gpstream"))
			g_use_gpstream = 1;
	}
	if (g_fourk) {
		char marker[4] = {0}, unified[4] = {0};
		FILE *fu = fopen("/tmp/hero4-fw-unified", "r");
		if (!fu || fread(unified, 1, sizeof(unified), fu) != 2 || memcmp(unified, "1\n", 2)) {
			if (fu) fclose(fu);
			fprintf(stderr, "--4k requires unified TF-safe firmware (/tmp/hero4-fw-unified)\n");
			return 1;
		}
		fclose(fu);
		FILE *f = fopen("/tmp/hero4-4k-no-sd", "r");
		if (!f || fread(marker, 1, sizeof(marker), f) != 2 || memcmp(marker, "1\n", 2)) {
			if (f) fclose(f);
			fprintf(stderr, "--4k requires armed runtime no-SD-write mode (/tmp/hero4-4k-no-sd)\n");
			return 1;
		}
		fclose(f);
		/* Belt-and-suspenders: require H4CSI and verify exact RTOS ACK
		 * CSI 0x4d == 13387 (4-byte uint32) before any HTTP API call. */
		const char *csi = getenv("H4CSI");
		if (!csi || !*csi || access(csi, X_OK) != 0) {
			fprintf(stderr, "--4k refused: H4CSI missing or not executable\n");
			return 1;
		}
		char cmd[512];
		int n = snprintf(cmd, sizeof(cmd), "%s check-num 0x4d 13387 >/dev/null 2>&1", csi);
		if (n < 0 || (size_t)n >= sizeof(cmd)) {
			fprintf(stderr, "--4k refused: H4CSI path too long\n");
			return 1;
		}
		int rc = system(cmd);
		if (!(rc != -1 && WIFEXITED(rc) && WEXITSTATUS(rc) == 0)) {
			fprintf(stderr, "--4k refused: RTOS CSI 0x4d exact ACK 13387 failed (rc=%d)\n", rc);
			return 1;
		}
		g_nframes = 1;
		g_max_frame = 2 * 1024 * 1024;
		frames[1].width = 3840;
		frames[1].height = 2160;
	}
	/* Detached on purpose: the log must be readable whether or not a host ever
	 * streams, and a failure here must never stop the feeder. */
	pthread_t logthread;
	if (pthread_create(&logthread, NULL, log_server, NULL) == 0)
		pthread_detach(logthread);
	else
		say("log server: thread creation failed");

	struct uvc *u = &g_uvc;
	vbus_init();
	int init_vbus = vbus_now();
	say("hardware vbus_init mmap=%s err=%d vbus=%d",
	    g_vic_page ? "ok" : "unavailable", g_vic_err, init_vbus);
	struct webcam_power pw = {
		.seen_vbus = (init_vbus == 1 || (g_fourk && init_vbus >= 0)),
		.lost_at = -1.0,
	};

	/* The preset blocks for ~6 s, so do it before opening the device. */
	char status[16384];
	if (api("/status", status, sizeof(status)) == 200)
		say("camera mode %d, video %d/%d/%d", json_field(status, "43", 0), json_field(status, "2", 1),
		    json_field(status, "3", 1), json_field(status, "4", 1));
	if (preset) {
		sleep_guard("boot preset");
		if (apply_preset() < 0)
			return 1;
	}

	/* Linux 3.8's gadget core connects right after binding, overriding the UVC
	 * function's "stay off the bus until the device is opened": the host
	 * enumerated the camera ~7 s before we could answer it, and after a cold
	 * boot OBS got a black picture and a stalled microphone. Opening and
	 * closing the device turns the pullup on and off (uvc_function_connect /
	 * _disconnect), so reconnect now that we're ready. 0.5 s off the bus was
	 * too short: macOS kept its stale audio device and the mic stayed silent. */
	u->fd = open(dev, O_RDWR | O_NONBLOCK);
	if (u->fd >= 0) {
		close(u->fd);
		sleep(3);
		u->fd = open(dev, O_RDWR | O_NONBLOCK);
	}
	if (u->fd < 0) {
		say("open %s: %s", dev, strerror(errno));
		return 1;
	}
	fill_control(&u->probe);
	fill_control(&u->commit);
	unsigned types[] = {UVC_EVENT_CONNECT, UVC_EVENT_DISCONNECT, UVC_EVENT_SETUP,
			    UVC_EVENT_DATA,    UVC_EVENT_STREAMON,   UVC_EVENT_STREAMOFF};
	for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
		struct v4l2_event_subscription sub = {.type = types[i]};
		if (ioctl(u->fd, VIDIOC_SUBSCRIBE_EVENT, &sub) < 0)
			say("SUBSCRIBE_EVENT %u: %s", i, strerror(errno));
	}
	say("%s open, waiting for the host", dev);

	signal(SIGINT, on_stop_signal);
	signal(SIGTERM, on_stop_signal);

	int rx = -1;
	int ka = -1;
	struct in_addr local;
	inet_pton(AF_INET, LOCAL, &local);
	struct sockaddr_in cam = {.sin_family = AF_INET, .sin_port = htons(STREAM_PORT)};
	inet_pton(AF_INET, CAMERA, &cam.sin_addr);

	if (!g_use_gpstream) {
		if (setpriority(PRIO_PROCESS, 0, -20) == 0)
			say("h4uvc: nice -20");
		else
			say("h4uvc: setpriority(-20) failed: %s", strerror(errno));
		stop_stray_gpstream();
		if (gp_ipc_open(&g_ipc, GP_IPC_FAMILY_NAME, GP_IPC_RCVBUF_TARGET) < 0) {
			say("direct gp_ipc_open(%s) failed: %s", GP_IPC_FAMILY_NAME, strerror(errno));
			close(u->fd);
			return 1;
		}
		rx = g_ipc.fd;
		say("direct gp_ipc netlink ready: family=%u pid=%u rcvbuf=%d",
		    (unsigned)g_ipc.family_id, (unsigned)g_ipc.local_pid, g_ipc.rcvbuf_actual);
	} else {
		/* Legacy fallback: raw socket sees gpStream's UDP loopback datagrams. */
		rx = socket(AF_INET, SOCK_RAW, IPPROTO_UDP);
		int rcvbuf = 2 << 20;
		if (rx < 0) {
			say("raw socket: %s", strerror(errno));
			close(u->fd);
			return 1;
		}
		setsockopt(rx, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
		ka = socket(AF_INET, SOCK_DGRAM, 0);
		say("legacy gpStream UDP transport enabled");
	}

	struct ts_demux demux;
	ts_demux_init(&demux, on_pes, u);

	restart_stream();
	g_last_restart = now_s();
	g_preset = preset;
	pthread_t poller;
	pthread_create(&poller, NULL, poll_thread, NULL);

	double next_keep_alive = 0, next_stats = now_s() + 10, last_rx = now_s();
	unsigned long datagrams = 0, last_gaps = 0, last_enobufs = 0, last_bad = 0;
	static uint8_t d[65536];

	for (;;) {
		if (g_stop_signal) {
			say("received stop signal, shutting down stream cleanly");
			g_shutting_down = 1;
			stream_off(u);
			stop_stream_direct();
			gp_ipc_close(&g_ipc);
			if (u->fd >= 0)
				close(u->fd);
			return 0;
		}
		double t = now_s();
		if (webcam_power_step(&pw, vbus_now(), t)) {
			int rc = shutdown_on_unplug(u) ? H4UVC_EXIT_POWEROFF : 1;
			gp_ipc_close(&g_ipc);
			return rc;
		}
		if (g_use_gpstream && ka >= 0 && t >= next_keep_alive) {
			sendto(ka, KEEP_ALIVE, sizeof(KEEP_ALIVE) - 1, 0, (struct sockaddr *)&cam, sizeof(cam));
			next_keep_alive = t + 2.5;
		}
		if (t - last_rx > 5 && t - g_last_restart > 10) {
			say("no stream for %.0f s", t - last_rx);
			g_last_restart = now_s();
			restart_stream();
			ts_demux_reset(&demux);
			memset(&g_ipc_seq, 0, sizeof(g_ipc_seq));
			memset(&u->guard, 0, sizeof(u->guard));
			u->need_idr = 1;
		}
		if (t >= next_stats) {
			unsigned long dgaps = g_ipc_gaps - last_gaps;
			unsigned long denob = g_nl_enobufs - last_enobufs;
			unsigned long dbad = g_ipc_bad - last_bad;
			last_gaps = g_ipc_gaps;
			last_enobufs = g_nl_enobufs;
			last_bad = g_ipc_bad;
			if (u->streaming || datagrams == 0 || dgaps || denob)
				say("%lu pkts, %lu frames queued, %lu dropped, %llu ts_lost, %lu ipc_gaps, %lu enobufs, %lu bad%s",
				    datagrams, u->frames, u->dropped, (unsigned long long)demux.s[TS_VIDEO].lost,
				    dgaps, denob, dbad, u->streaming ? "" : " (not streaming)");
			datagrams = 0;
			u->frames = u->dropped = 0;
			demux.s[TS_VIDEO].lost = 0;
			next_stats = t + 10;
		}

		struct pollfd p[2] = {{.fd = u->fd, .events = POLLPRI}, {.fd = rx, .events = POLLIN}};
		if (poll(p, 2, 200) <= 0)
			continue;
		if (p[0].revents & POLLPRI)
			handle_event(u);
		if (!(p[1].revents & POLLIN))
			continue;

		if (!g_use_gpstream) {
			/* Non-blocking batch drain: up to 64 Netlink packets per poll wakeup
			 * to minimize syscall and timer overhead at 16-30 Mbps while keeping
			 * EP0 control latency <1 ms. */
			int got_any = 0;
			for (int burst = 0; burst < 64; burst++) {
				ssize_t got = recv(rx, d, sizeof(d), MSG_DONTWAIT);
				if (got < 0) {
					if (errno == EAGAIN || errno == EWOULDBLOCK)
						break;
					if (errno == ENOBUFS) {
						g_nl_enobufs++;
						continue;
					}
					if (errno == EINTR)
						continue;
					break;
				}
				struct gp_ipc_stream_pkt pkt;
				int prc = gp_ipc_parse_stream_pkt(d, (size_t)got, &pkt);
				if (prc < 0) {
					g_ipc_bad++;
					continue;
				}
				if (prc == 0)
					continue;
				g_ipc_gaps += gp_ipc_seq_update(&g_ipc_seq, pkt.ipc_cnt);
				got_any = 1;
				if (pkt.payload_size == 0)
					continue;
				datagrams++;
				bool in[TS_STREAMS] = {false};
				for (size_t i = 0; i < pkt.payload_size; i += 188) {
					int st = ts_demux_packet(&demux, pkt.ts + i, 0);
					if (st >= 0)
						in[st] = true;
				}
				if (pkt.eof & 1U)
					for (int st = 0; st < TS_STREAMS; st++)
						if (in[st])
							ts_demux_flush(&demux, st);
			}
			if (got_any)
				last_rx = now_s();
			continue;
		}

		ssize_t got = recv(rx, d, sizeof(d), 0);
		/* IP header (to LOCAL), UDP header (to STREAM_PORT), then gpStream's datagram. */
		if (got < 28)
			continue;
		size_t ihl = (size_t)(d[0] & 0x0f) * 4;
		if ((size_t)got < ihl + 8 || memcmp(d + 16, &local, 4) || (d[ihl + 2] << 8 | d[ihl + 3]) != STREAM_PORT)
			continue;
		uint8_t *g = d + ihl + 8;
		ssize_t len = got - (ssize_t)(ihl + 8);
		size_t n = len >= 12 ? ((size_t)g[10] << 8 | g[11]) : 0;
		if (!(n && n % 188 == 0 && 12 + n <= (size_t)len && g[12] == 0x47))
			continue;
		datagrams++;
		last_rx = now_s();
		bool in[TS_STREAMS] = {false};
		for (size_t i = 0; i < n; i += 188) {
			int st = ts_demux_packet(&demux, g + 12 + i, 0);
			if (st >= 0)
				in[st] = true;
		}
		if (g[0] & HDR_END_OF_FRAME)
			for (int st = 0; st < TS_STREAMS; st++)
				if (in[st])
					ts_demux_flush(&demux, st);
	}
}
