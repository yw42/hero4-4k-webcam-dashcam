// SPDX-License-Identifier: GPL-2.0
/* v05.00.00 only. Linked into retired UART test_btree helper body
 * (0x03a1c6a8..0x03a1cea0) inside RO+X .text, keeping stock record_muxer_open
 * intact for dashcam and normal operation.
 * ABI addresses and observed call contracts are in stream.ld and the REA ledger. */
typedef unsigned int u32;
extern volatile u32 g_4k_mode;
extern volatile unsigned char idle_4k30_wide_flag;
extern volatile u32 bitrate_4k30_std, bitrate_4k30_pt;
extern volatile u32 gop_n_4k30_std, gop_n_4k30_pt;
extern volatile u32 main_time[9], secondary_time[9], sd_account[2];
extern volatile short file_handles[4], ts_handle;
extern volatile unsigned char record_state[];
extern u32 *mode_config(int);
extern int protune_enabled(void);
extern int ts_create(void), ts_init(int), ts_start(int), ts_stop(int), ts_free(int);
extern int encoder_start(u32, u32, u32), encoder_stop(u32);
extern void unregister_handlers(void);
extern int wiman_csi_set_num(u32 key, u32 val);

#define H4_CSI_ACK_KEY 0x4du  /* CSI_DEBUG_TESTFLAGS (numeric, non-persistent) */
#define H4_CSI_ACK_VAL 0x344bu /* 13387 ('4K') */

static int close_ts(void)
{
    int handle = ts_handle;
    if (handle < 0) return 0;
    /* An initialized but unstarted muxer rejects stop; free still checks its
     * active flag and refuses to free a running muxer. */
    ts_stop(handle);
    if (ts_free(handle) != 0) return -1;
    ts_handle = -1;
    return 0;
}

static void init_time(volatile u32 *t, u32 scale, u32 ticks, u32 m)
{
    unsigned i;
    for (i = 0; i < 9; i++) t[i] = 0;
    t[0] = scale;
    t[1] = ticks;
    t[2] = ticks * (m - 1);
}

/* Armed once per boot by Linux webcam mode via CSI 0x43 = 75..81:
 *   75 (0x4b) ->  8 Mbps (legacy compatible)
 *   76 (0x4c) -> 16 Mbps
 *   77 (0x4d) -> 24 Mbps
 *   78 (0x4e) -> 30 Mbps (default in -r15+ webcam.sh; optimal sweet spot)
 *   79 (0x4f) -> 40 Mbps (experimental; exceeds 38.38 Mbps RPMSG ceiling)
 *   80 (0x50) -> 45 Mbps (experimental; exceeds 38.38 Mbps RPMSG ceiling)
 *   81 (0x51) -> 60 Mbps (experimental; exceeds 38.38 Mbps RPMSG ceiling)
 * Also raises 4K30 GOP N from stock 15 to 30 (with IDR period 30 -> IdrInterval=1),
 * eliminating the redundant half-GOP non-IDR I-frame at frame 15 while keeping
 * 1.0 s IDR lock-on. Mutates only volatile RAM (.data); cleared automatically on
 * reboot/power-off, so TF-card updates and dashcam mode run 100% stock at boot. */
int arm_4k_mode(int code)
{
    u32 bps;
    switch (code) {
    case 0x4b: bps = 8000000u; break;
    case 0x4c: bps = 16000000u; break;
    case 0x4d: bps = 24000000u; break;
    case 0x4e: bps = 30000000u; break;
    case 0x4f: bps = 40000000u; break;
    case 0x50: bps = 45000000u; break;
    case 0x51: bps = 60000000u; break;
    default:   return 0;
    }
    idle_4k30_wide_flag = 0x00u;
    bitrate_4k30_std = bps;
    bitrate_4k30_pt = bps;
    gop_n_4k30_std = 30u;
    gop_n_4k30_pt = 30u;
#ifndef H4_RTOS_HOST
    __asm__ volatile("dmb sy" ::: "memory");
#endif
    g_4k_mode = 1u;
#ifndef H4_RTOS_HOST
    __asm__ volatile("dmb sy" ::: "memory");
#endif
    (void)wiman_csi_set_num(H4_CSI_ACK_KEY, H4_CSI_ACK_VAL);
    return 1;
}

#ifndef H4_RTOS_HOST
__attribute__((section(".text.entry")))
#endif
int nofile_open(int stream, unsigned flags)
{
    u32 *cfg;
    int h;
    if (!g_4k_mode) return -1;
    /* All MRV/LRV/chapter requests are rejected before any file operation. */
    if (stream != 1 || flags != 2) return -1;
    cfg = mode_config(6);
    if (!cfg || cfg[0] != 3840 || cfg[1] != 2160 ||
        cfg[4] != 90000 || cfg[5] != 3003 ||
        cfg[15] != 432 || cfg[16] != 240 ||
        cfg[19] != 90000 || cfg[20] != 3003 ||
        cfg[protune_enabled() ? 13 : 8] != 1 || cfg[23] != 1 ||
        file_handles[0] != -1 || file_handles[2] != -1 || ts_handle != -1) {
        unregister_handlers();
        return -1;
    }
    init_time(main_time, cfg[4], cfg[5], 1);
    init_time(secondary_time, cfg[19], cfg[20], 1);
    /* A memory stream has no file-space budget or loop/chapter rollover. */
    sd_account[0] = sd_account[1] = 0;
    record_state[0x41] = 0;
    h = ts_create();
    if (h >= 0) {
        ts_handle = (short)h;
        /* These two stock functions have DIFFERENT success conventions. */
        if (ts_init(h) == 1 && ts_start(h) == 0) return 0;
        close_ts();
    }
    unregister_handlers();
    return -1;
}

int start_checked(u32 buffer, u32 size, u32 mask)
{
    int rc = encoder_start(buffer, size, mask);
    if (rc == 0) return 0;
    /* The stock driver reports failure before submitting the encoders. */
    close_ts();
    unregister_handlers();
    record_state[0x25b5] = 0;
    record_state[0x68] = 2;
    return -1;
}

int hook_start_checked(u32 buffer, u32 size, u32 mask)
{
    if (!g_4k_mode) {
        /* Stock frw_mft_video_stream_start ignores encoder_start's return. */
        (void)encoder_start(buffer, size, mask);
        return 0;
    }
    return start_checked(buffer, size, mask);
}

int stop_checked(volatile unsigned char *state)
{
    if (state[0x25b6]) return -1;
    if (!state[0x25b5]) return 0;
    if (state[0x68] != 2) {
        if (encoder_stop(3) != 0) return -1;
        state[0x68] = 2;
    }
    /* On EOS timeout keep the muxer/callbacks alive; never recycle an active
     * encoder's buffers. A failed close can be retried without another EOS. */
    if (close_ts() != 0) return -1;
    unregister_handlers();
    state[0x25b5] = 0;
    return 0;
}
