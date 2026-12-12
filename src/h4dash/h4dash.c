// SPDX-License-Identifier: GPL-2.0
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include "json.h"
#include "state.h"

int csi_get(uint8_t, uint32_t, uint32_t *, void *);
int csi_set(uint8_t, const void *, uint32_t);

static double monotonic(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void dash_log(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "[%8.2f] ", monotonic());
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
    (void)fsync(STDERR_FILENO);
}

/* Probe the gpNet POSIX message queue safely BEFORE touching libcsi.so.
 * Calling libcsi.so when /to_gpnet does not exist yet causes gpMbox_txopen()
 * to assert and kill the entire process group (hardware verified). */
static int gpnet_ready(void)
{
    mqd_t mq = mq_open("/to_gpnet", O_WRONLY | O_NONBLOCK);
    if (mq == (mqd_t)-1)
        return 0;
    mq_close(mq);
    return 1;
}

static int wait_gpnet(int max_seconds)
{
    double deadline = monotonic() + max_seconds;
    while (monotonic() < deadline) {
        if (gpnet_ready())
            return 1;
        usleep(500000);
    }
    return gpnet_ready();
}

static int set_keep_awake(int on)
{
    if (!gpnet_ready())
        return -1;
    uint32_t v = on ? 1u : 0u;
    return csi_set(0x43, &v, sizeof(v));
}

static int csi_power_raw(int *raw_rc, uint32_t *raw_len, uint8_t *raw_b0)
{
    uint8_t b[4] = {0};
    uint32_t n = 0;
    if (raw_rc) *raw_rc = -2;
    if (raw_len) *raw_len = 0;
    if (raw_b0) *raw_b0 = 0;
    if (!gpnet_ready())
        return -1;
    int rc = csi_get(0x3d, sizeof(b), &n, b);
    if (raw_rc) *raw_rc = rc;
    if (raw_len) *raw_len = n;
    if (raw_b0) *raw_b0 = b[0];
    if (rc || !n || n > 4)
        return -1;
    for (uint32_t i = 1; i < n; i++)
        if (b[i])
            return -1;
    return b[0] <= 1 ? b[0] : -1;
}

/* Ambarella A9 hardware USB VBUS status: VIC_RAW_STA_REG bit 0 (USBVBUS_IRQ).
 * Kernel config has CONFIG_PLAT_AMBARELLA_AHB_APB_HIGH unset and VMSPLIT_1G,
 * so AHB_PHYS_BASE=0x60000000, VIC_OFFSET=0x3000, VIC_RAW_STA_OFFSET=0x08.
 * Verified against ambarella_udc_h4.ko's ambarella_vbus_timer() disassembly.
 * Unlike /status["2"] (charging pauses during recording) and CSI 0x3d (not
 * initialized by RTOS at boot), hardware VBUS stays 1 whenever 5V is present. */
#define AMBA_VIC_PHYS_PAGE  0x60003000UL
#define AMBA_VIC_RAW_STA    0x08U

static volatile uint32_t *g_vic_page;
static int g_vic_err;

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

static int api(const char *path, char *body, size_t size);

static int power_now(void)
{
    int vbus = vbus_now();
    if (vbus == 1)
        return 1;
    int csi = csi_power_raw(NULL, NULL, NULL);
    if (csi == 1)
        return 1;
    char body[16384];
    struct json j;
    if (api("/status", body, sizeof(body)) == 200 && parse(&j, body) == 0) {
        int st = member(&j, 0, "status");
        int lvl = field(&j, st, "2");
        if (lvl == 4)
            return 1;
        if (lvl >= 0 && lvl <= 3)
            return 0;
    }
    return vbus >= 0 ? vbus : csi;
}

static int api(const char *path, char *body, size_t size)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0), status = 0;
    if (fd < 0)
        return 0;
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(80);
    struct timeval timeout = {.tv_sec = 2};
    inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    if (connect(fd, (struct sockaddr *)&dst, sizeof(dst)))
        goto out;
    char request[256], buf[16384];
    int n = snprintf(request, sizeof(request),
                     "GET /gp/gpControl%s HTTP/1.0\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n",
                     path);
    if (n < 0 || (size_t)n >= sizeof(request))
        goto out;
    for (int sent = 0; sent < n;) {
        ssize_t r = send(fd, request + sent, (size_t)(n - sent), 0);
        if (r <= 0)
            goto out;
        sent += (int)r;
    }
    size_t got = 0;
    ssize_t r = 0;
    while (got < sizeof(buf) - 1 && (r = recv(fd, buf + got, sizeof(buf) - 1 - got, 0)) > 0)
        got += (size_t)r;
    if (r < 0 || got == sizeof(buf) - 1)
        goto out;
    buf[got] = 0;
    if (sscanf(buf, "HTTP/%*s %d", &status) != 1) {
        status = 0;
        goto out;
    }
    char *b = buf;
    while ((b = strchr(b, '\n')) && b[1] != '\n' && !(b[1] == '\r' && b[2] == '\n'))
        b++;
    if (!b) {
        status = 0;
        goto out;
    }
    b += b[1] == '\n' ? 2 : 3;
    if (strlen(b) >= size) {
        status = 0;
        goto out;
    }
    memcpy(body, b, strlen(b) + 1);
out:
    close(fd);
    return status;
}

static int command(const char *path)
{
    char body[4096];
    struct json j;
    int http = api(path, body, sizeof(body));
    int ok = http == 200 && parse(&j, body) == 0 && command_accepted(&j);
    if (ok)
        dash_log("command %s: accepted", path);
    else
        dash_log("command %s: failed (http=%d body=%.80s)", path, http, http ? body : "");
    return ok;
}

static struct sample sample(void)
{
    struct sample v = {
        .power = -1, .recording = -1, .busy = -1,
        .sd = -1, .battery = -1, .hot = -1,
        .mode = -1, .sub_mode = -1,
        .vbus = -1, .bat_level = -1, .csi_power = -1, .http_status = 0,
    };
    char body[16384];
    struct json j;
    v.http_status = api("/status", body, sizeof(body));
    if (v.http_status == 200 && parse(&j, body) == 0) {
        int st = member(&j, 0, "status");
        v.recording = field(&j, st, "10");
        v.busy = field(&j, st, "8");
        v.sd = field(&j, st, "33");
        v.battery = field(&j, st, "1");
        v.bat_level = field(&j, st, "2");
        v.hot = field(&j, st, "6");
        v.mode = field(&j, st, "43");
        v.sub_mode = field(&j, st, "44");
        if (v.recording > 1) v.recording = -1;
        if (v.busy > 1) v.busy = -1;
    }
    /* Prefer direct Ambarella A9 hardware USB VBUS bit (stays 1 during
     * recording even though HERO4 pauses battery charging). Fall back to
     * CSI 0x3d / /status["2"] only if /dev/mem is unavailable. */
    v.vbus = vbus_now();
    v.csi_power = csi_power_raw(NULL, NULL, NULL);
    if (v.vbus >= 0) {
        v.power = (v.vbus == 1 || v.csi_power == 1 || v.bat_level == 4) ? 1 : 0;
    } else if (v.csi_power == 1 || v.bat_level == 4) {
        v.power = 1;
    } else if (v.bat_level >= 0 && v.bat_level <= 3) {
        v.power = 0;
    } else if (v.csi_power == 0) {
        v.power = 0;
    } else {
        v.power = -1;
    }
    return v;
}

static int configure(int was_usb_mode)
{
    /* Native 5-minute loop window (mode=0, sub_mode=3, setting 6=1 per stock
     * v05.00.00 settings.json), disable auto power off (setting 59=0);
     * preserve resolution/fps/FOV and clips. */
    const char *paths[] = {
        "/setting/59/0",
        "/command/sub_mode?mode=0&sub_mode=3",
        "/setting/6/1",
    };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        if (power_now() != 1 || !command(paths[i]))
            return 0;
        if (i == 1 && was_usb_mode)
            sleep(2); /* allow RTOS to leave USB mode cleanly */
    }
    set_keep_awake(1);

    /* Readback verification against /status. */
    char body[16384];
    struct json j;
    if (api("/status", body, sizeof(body)) != 200 || parse(&j, body) != 0)
        return 0;
    int st = member(&j, 0, "status");
    int se = member(&j, 0, "settings");
    int mode = field(&j, st, "43");
    int sub = field(&j, st, "44");
    int auto_off = field(&j, se, "59");
    int loop_iv = field(&j, se, "6");
    if (mode != 0 || sub != 3 || auto_off != 0 || loop_iv != 1) {
        dash_log("dashcam: configure readback mismatch (mode=%d sub=%d auto_off=%d loop=%d)",
                 mode, sub, auto_off, loop_iv);
        return 0;
    }
    dash_log("dashcam: configured video looping (5m, auto_off=never)");
    return 1;
}

static int fourk_armed(void)
{
    return access("/tmp/hero4-4k-no-sd", F_OK) == 0 || access("/tmp/hero4-4k-arming", F_OK) == 0;
}

static int prepare_webcam(void)
{
    double ready_at = -1, deadline = monotonic() + 60;
    int stopped = 0;
    if (!wait_gpnet(15))
        dash_log("prepare-webcam: /to_gpnet not ready yet; continuing with HTTP checks");
    while (monotonic() < deadline) {
        struct sample v = sample();
        if (v.hot > 0) {
            dash_log("prepare-webcam: camera overheating (hot=%d)", v.hot);
            return 1;
        }
        if (v.recording == 1) {
            stopped = 1;
            command("/command/shutter?p=0");
        }
        if (v.recording == 0 && v.busy == 0 && v.hot == 0) {
            if (ready_at < 0)
                ready_at = monotonic();
            if (monotonic() - ready_at >= 2) {
                /* Only sync if we actually stopped a recording and 4K no-SD mode is not active. */
                if (stopped && !fourk_armed())
                    sync();
                return 0;
            }
        } else {
            ready_at = -1;
        }
        sleep(1);
    }
    dash_log("prepare-webcam: timed out waiting for idle state");
    return 1;
}

static int has_vbus_cmd(void)
{
    vbus_init();
    int v = vbus_now();
    if (v >= 0) {
        dash_log("has-vbus: hw vbus=%d", v);
        return v == 1 ? 0 : 1;
    }
    int p = power_now();
    dash_log("has-vbus: /dev/mem unavailable (err=%d), fallback power=%d", g_vic_err, p);
    return p == 1 ? 0 : 1;
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (argc == 2 && !strcmp(argv[1], "--prepare-webcam"))
        return prepare_webcam();
    if (argc == 2 && !strcmp(argv[1], "--has-vbus"))
        return has_vbus_cmd();
    if (argc != 1)
        return 2;

    dash_log("dashcam: controller started (waiting for /to_gpnet)");
    vbus_init();
    dash_log("dashcam: hardware vbus_init mmap=%s err=%d vbus=%d",
             g_vic_page ? "ok" : "unavailable", g_vic_err, vbus_now());
    if (!wait_gpnet(30)) {
        dash_log("dashcam: /to_gpnet still absent after 30s; will keep polling safely");
    } else {
        int rc = set_keep_awake(1);
        int raw_rc = 0; uint32_t raw_len = 0; uint8_t raw_b0 = 0;
        int csi_p = csi_power_raw(&raw_rc, &raw_len, &raw_b0);
        dash_log("dashcam: /to_gpnet ready; CSI 0x43=1 rc=%d; CSI 0x3d rc=%d len=%u b0=%u pwr=%d vbus=%d",
                 rc, raw_rc, raw_len, raw_b0, csi_p, vbus_now());
    }

    struct state s = {.lost_at = -1, .idle_at = -1, .retry_at = 0};
    int configured = 0;
    double next_keepalive = monotonic() + 20;
    struct sample prev = {
        .power = -2, .recording = -2, .busy = -2,
        .sd = -2, .battery = -2, .hot = -2,
        .mode = -2, .sub_mode = -2,
        .vbus = -2, .bat_level = -2, .csi_power = -2, .http_status = -2,
    };

    for (;;) {
        struct sample v = sample();
        double now = monotonic();
        if (v.power != prev.power || v.recording != prev.recording ||
            v.busy != prev.busy || v.sd != prev.sd || v.battery != prev.battery ||
            v.hot != prev.hot || v.mode != prev.mode || v.sub_mode != prev.sub_mode ||
            v.vbus != prev.vbus || v.bat_level != prev.bat_level ||
            v.csi_power != prev.csi_power || v.http_status != prev.http_status) {
            dash_log("dashcam: state http=%d pwr=%d(vbus=%d,csi=%d,lvl=%d) rec=%d busy=%d sd=%d bat=%d hot=%d mode=%d/%d seen=%d mstop=%d",
                     v.http_status, v.power, v.vbus, v.csi_power, v.bat_level, v.recording, v.busy, v.sd,
                     v.battery, v.hot, v.mode, v.sub_mode, s.seen_power, s.manual_stop);
            prev = v;
        }
        if (now >= next_keepalive && (v.power == 1 || v.recording == 1)) {
            set_keep_awake(1);
            next_keepalive = now + 20;
        }
        enum action a = advance(&s, v, now);
        if (a == START) {
            if (!configured || v.mode == 7 || v.mode != 0 || v.sub_mode != 3)
                configured = configure(v.mode == 7);
            v = sample();
            if (configured && v.power == 1 && v.sd == 0 && v.recording == 0 &&
                v.busy == 0 && v.battery == 1 && v.hot == 0 && v.mode == 0 && v.sub_mode == 3) {
                command("/command/shutter?p=1");
            }
        } else if (a == STOP) {
            command("/command/shutter?p=0");
        } else if (a == POWER_OFF) {
            dash_log("dashcam: power-off sequence (sync + recheck)");
            sync();
            v = sample();
            // Recheck after sync and HTTP: power can return while the RTOS closes the clip.
            if (v.power == 0 && v.recording == 0 && v.busy == 0) {
                if (set_keep_awake(0) == 0 && command("/command/system/sleep")) {
                    dash_log("dashcam: sleep accepted, exiting cleanly");
                    return 0;
                }
                set_keep_awake(1);
                s.idle_at = -1;
            } else {
                advance(&s, v, monotonic());
            }
        }
        sleep(1);
    }
}
