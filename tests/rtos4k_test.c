// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define H4_RTOS_HOST
#include "../src/rtos4k/stream.c"
volatile u32 g_4k_mode;
volatile unsigned char idle_4k30_wide_flag;
volatile u32 bitrate_4k30_std, bitrate_4k30_pt;
volatile u32 gop_n_4k30_std, gop_n_4k30_pt;
volatile u32 main_time[9], secondary_time[9], sd_account[2];
volatile short file_handles[4], ts_handle;
volatile unsigned char record_state[0x2800];
static u32 cfg[25];
static int alloc_rc, init_rc, start_rc, free_rc, driver_rc, stop_rc;
static int allocated, running, callbacks, stops, frees, unregisters, calls;
static int csi_calls;
static u32 csi_last_key, csi_last_val;
static u32 enc_start_calls, enc_start_last_mask;

u32 *mode_config(int n) { assert(n == 6); return cfg; }
int protune_enabled(void) { return 0; }
int ts_create(void) { calls++; allocated = alloc_rc >= 0; return alloc_rc; }
int ts_init(int h) { assert(h == 0 && allocated); return init_rc; }
int ts_start(int h) { assert(h == 0 && allocated); running = start_rc == 0; return start_rc; }
int ts_stop(int h) { assert(h == 0 && allocated); running = 0; return 0; }
int ts_free(int h) { assert(h == 0 && !running); frees++; if (!free_rc) allocated = 0; return free_rc; }
void unregister_handlers(void) { callbacks = 0; unregisters++; }
int encoder_start(u32 b, u32 n, u32 m) {
    assert(b == 123 && n == 456);
    enc_start_calls++;
    enc_start_last_mask = m;
    return driver_rc;
}
int encoder_stop(u32 m) { assert(m == 3 && callbacks && allocated); stops++; return stop_rc; }
int wiman_csi_set_num(u32 key, u32 val) {
    csi_calls++;
    csi_last_key = key;
    csi_last_val = val;
    return 0;
}

static void reset(void) {
    g_4k_mode = 0;
    idle_4k30_wide_flag = 0x52;
    bitrate_4k30_std = 60000000u;
    bitrate_4k30_pt = 60000000u;
    gop_n_4k30_std = 15u;
    gop_n_4k30_pt = 15u;
    memset(cfg, 0, sizeof(cfg));
    memset((void *)record_state, 0, sizeof(record_state));
    memset((void *)main_time, 0xa5, sizeof(main_time));
    memset((void *)secondary_time, 0xa5, sizeof(secondary_time));
    cfg[0] = 3840; cfg[1] = 2160; cfg[4] = cfg[19] = 90000; cfg[5] = cfg[20] = 3003;
    cfg[8] = cfg[13] = cfg[23] = 1; cfg[15] = 432; cfg[16] = 240;
    file_handles[0] = file_handles[2] = ts_handle = -1;
    alloc_rc = start_rc = free_rc = driver_rc = stop_rc = 0; init_rc = 1;
    allocated = running = stops = frees = unregisters = calls = 0; callbacks = 1;
    csi_calls = 0; csi_last_key = csi_last_val = 0;
    enc_start_calls = 0; enc_start_last_mask = 0;
    sd_account[0] = sd_account[1] = ~0u; record_state[0x41] = 5;
}

int main(void) {
    /* 1. Unarmed (boot / TF-update / dashcam) state: tables stock, nofile_open refuses,
     * hook_start_checked delegates to stock encoder_start and ignores rc like stock. */
    reset();
    assert(g_4k_mode == 0 && idle_4k30_wide_flag == 0x52);
    assert(bitrate_4k30_std == 60000000u && bitrate_4k30_pt == 60000000u);
    assert(gop_n_4k30_std == 15u && gop_n_4k30_pt == 15u);
    assert(nofile_open(1, 2) == -1 && !calls);
    driver_rc = -1;
    assert(hook_start_checked(123, 456, 2) == 0 && enc_start_calls == 1 && enc_start_last_mask == 2);
    assert(callbacks && !unregisters);

    /* 2. Runtime arming via arm_4k_mode(code): supports 75..81 (8/16/24/30/40/45/60 Mbps),
     * raises 4K30 GOP N from 15 to 30 (IdrInterval = 30/30 = 1), rejects unknown codes
     * without mutating RAM or arming, sends CSI 0x4d = 0x344b (13387) ACK,
     * and returns 1 for deep-sleep prevention. */
    reset();
    assert(arm_4k_mode(74) == 0 && g_4k_mode == 0 && bitrate_4k30_std == 60000000u && gop_n_4k30_std == 15u && !csi_calls);
    assert(arm_4k_mode(82) == 0 && g_4k_mode == 0 && bitrate_4k30_std == 60000000u && gop_n_4k30_std == 15u && !csi_calls);
    assert(arm_4k_mode(1) == 0 && g_4k_mode == 0 && bitrate_4k30_std == 60000000u && gop_n_4k30_std == 15u && !csi_calls);
    {
        const struct { int code; u32 bps; } tiers[] = {
            { 75, 8000000u },
            { 76, 16000000u },
            { 77, 24000000u },
            { 78, 30000000u },
            { 79, 40000000u },
            { 80, 45000000u },
            { 81, 60000000u },
        };
        for (unsigned i = 0; i < sizeof(tiers) / sizeof(tiers[0]); i++) {
            reset();
            assert(arm_4k_mode(tiers[i].code) == 1);
            assert(g_4k_mode == 1u);
            assert(idle_4k30_wide_flag == 0x00u);
            assert(bitrate_4k30_std == tiers[i].bps && bitrate_4k30_pt == tiers[i].bps);
            assert(gop_n_4k30_std == 30u && gop_n_4k30_pt == 30u);
            assert(csi_calls == 1 && csi_last_key == 0x4du && csi_last_val == 0x344bu);
        }
    }
    /* Re-arming is idempotent and re-emits ACK. */
    assert(arm_4k_mode(76) == 1 && csi_calls == 2 && g_4k_mode == 1u && bitrate_4k30_std == 16000000u);

    /* 3. Armed 4K no-file mux lifecycle checks (strict zero-SD-write). */
    reset(); arm_4k_mode(76); assert(nofile_open(0, 1) == -1 && !calls); assert(nofile_open(1, 3) == -1 && !calls);
    reset(); arm_4k_mode(76); cfg[0] = 1920; assert(nofile_open(1, 2) == -1 && !calls && !callbacks);
    reset(); arm_4k_mode(76); cfg[5] = 3600; assert(nofile_open(1, 2) == -1 && !calls);
    reset(); arm_4k_mode(76); cfg[15] = 3840; assert(nofile_open(1, 2) == -1 && !calls);
    reset(); arm_4k_mode(76); file_handles[0] = 0; assert(nofile_open(1, 2) == -1 && !calls);
    reset(); arm_4k_mode(76); ts_handle = 0; assert(nofile_open(1, 2) == -1 && !calls);
    reset(); arm_4k_mode(76); alloc_rc = -1; assert(nofile_open(1, 2) == -1 && !callbacks && !frees);
    reset(); arm_4k_mode(76); init_rc = 0; assert(nofile_open(1, 2) == -1 && !callbacks && frees == 1 && ts_handle == -1);
    reset(); arm_4k_mode(76); start_rc = -1; assert(nofile_open(1, 2) == -1 && !callbacks && frees == 1);

    reset(); arm_4k_mode(76);
    assert(nofile_open(1, 2) == 0 && callbacks && running && ts_handle == 0);
    assert(main_time[0] == 90000 && main_time[1] == 3003 && main_time[2] == 0 && main_time[4] == 0);
    assert(secondary_time[0] == 90000 && secondary_time[1] == 3003 && secondary_time[4] == 0);
    assert(sd_account[0] == 0 && sd_account[1] == 0 && record_state[0x41] == 0);
    assert(hook_start_checked(123, 456, 3) == 0 && enc_start_last_mask == 3 && callbacks);
    record_state[0x25b5] = 1; record_state[0x68] = 3;
    stop_rc = -1; assert(stop_checked(record_state) == -1 && callbacks && running && !frees && record_state[0x25b5]);
    stop_rc = 0; free_rc = -1; assert(stop_checked(record_state) == -1 && callbacks && record_state[0x25b5]);
    assert(record_state[0x68] == 2 && stops == 2);
    free_rc = 0; assert(stop_checked(record_state) == 0 && !callbacks && ts_handle == -1 && stops == 2);
    assert(stop_checked(record_state) == 0 && stops == 2);

    reset(); arm_4k_mode(76); assert(nofile_open(1, 2) == 0); driver_rc = -1;
    assert(hook_start_checked(123, 456, 3) == -1 && !callbacks && ts_handle == -1 && !record_state[0x25b5]);

    puts("RTOS dual-mode & no-file 4K mux lifecycle checks passed");
}
