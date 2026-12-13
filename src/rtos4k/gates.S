/* SPDX-License-Identifier: GPL-2.0 */
/* Runtime-gated dual-mode trampolines for HERO4 Black v05.00.00 RTOS.
 *
 * When g_4k_mode (0x040e4f00, zero at boot and on hibernation resume) == 0:
 *   - All 5 SD write/erase primitives, frw_mft_video_record_start,
 *     record_muxer_open, frw_mft_video_stream_start/stop and
 *     write_frame_to_muxer execute their exact stock instructions.
 *   - TF-card UPDATE/ flashing, dashcam loop recording, photos, and in-camera
 *     delete behave identically to stock v05.00.00.
 *
 * When Linux webcam mode sends CSI 0x43 = 0x4b (75):
 *   - hook_csi_deep_sleep calls arm_4k_mode(), which updates the 4K30 Wide
 *     idle mapping + 8 Mbps bitrate entries in RW .data, latches g_4k_mode = 1
 *     with DMB barriers, sends CSI 0x4d = 0x344b (13387) ACK back to Linux,
 *     and returns 1 so wiman_csi_deep_sleep_prevent_cb prevents RTOS sleep.
 *   - Once latched (until power-off/reboot), all 5 SD write/erase entries and
 *     frw_mft_video_record_start immediately return -1, and the streaming
 *     pipeline routes native 4K30 Wide primary H.264 -> memory TS only.
 *
 * Register discipline: function-entry gates clobber only ip (r12, AAPCS
 * intra-call scratch) and preserve r0-r11, sp, and lr identically to stock.
 */
    .syntax unified
    .arm
    .section .text.gates, "ax", %progbits

.macro LOAD_4K_FLAG reg
    movw \reg, #:lower16:g_4k_mode
    movt \reg, #:upper16:g_4k_mode
    ldr  \reg, [\reg]
.endm

/* CSI 0x43 (CSI_PREVENT_RTOS_DEEP_SLEEP) hook at 0x03a6f304.
 * Replaces: ldrsb r0, [r4] (r4 = p_val, already asserted non-NULL).
 * Values 0x4b..0x51 (75..81) arm 4K no-SD mode with selectable bitrate and N=30 GOP:
 *   75 (0x4b) ->  8 Mbps (legacy compatible)
 *   76 (0x4c) -> 16 Mbps
 *   77 (0x4d) -> 24 Mbps
 *   78 (0x4e) -> 30 Mbps (default in -r15+ webcam.sh; optimal sweet spot)
 *   79 (0x4f) -> 40 Mbps (experimental; exceeds 38.38 Mbps RPMSG ceiling)
 *   80 (0x50) -> 45 Mbps (experimental; exceeds 38.38 Mbps RPMSG ceiling)
 *   81 (0x51) -> 60 Mbps (experimental; exceeds 38.38 Mbps RPMSG ceiling)
 * All other values (0, 1, etc.) pass through unchanged to stock. */
    .global hook_csi_deep_sleep
hook_csi_deep_sleep:
    ldrsb r0, [r4]
    cmp   r0, #0x4b
    bxlt  lr
    cmp   r0, #0x51
    bxgt  lr
    b     arm_4k_mode

/* Five RTOS SD write/erase gates: reject (-1) when armed, else stock. */
    .global gate_sd_write_sector
gate_sd_write_sector:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    mvnne r0, #0
    bxne  lr
    push  {r0, r2, r3, r4, r5, r6, r7, r8, r9, r10, r11, lr}
    b     sd_write_sector_resume

    .global gate_sd_erase
gate_sd_erase:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    mvnne r0, #0
    bxne  lr
    push  {r3, r4, r5, r6, r7, r8, r9, r10, r11, lr}
    b     sd_erase_resume

    .global gate_sd_write_single
gate_sd_write_single:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    mvnne r0, #0
    bxne  lr
    push  {r4, r5, r6, r7, r8, r9, r10, r11, lr}
    b     sd_write_single_resume

    .global gate_sd_write_multi
gate_sd_write_multi:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    mvnne r0, #0
    bxne  lr
    push  {r3, r4, r5, r6, r7, r8, r9, r10, r11, lr}
    b     sd_write_multi_resume

    .global gate_sd_cmd38_erase
gate_sd_cmd38_erase:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    mvnne r0, #0
    bxne  lr
    push  {r4, r5, r6, r7, r8, r9, r10, r11, lr}
    b     sd_cmd38_erase_resume

/* frw_mft_video_record_start (0x03a60c34): reject recording when armed. */
    .global gate_record_start
gate_record_start:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    mvnne r0, #0
    bxne  lr
    push  {r4, r5, r6, lr}
    b     record_start_resume

/* record_muxer_open (0x03a5f18c): memory TS when armed, stock file muxer else. */
    .global gate_muxer_open
gate_muxer_open:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    bne   nofile_open
    push  {r4, r5, r6, r7, r8, r9, r10, r11, lr}
    b     muxer_open_resume

/* frw_mft_video_stream_stop (0x03a61620): stop_checked when armed, stock else. */
    .global gate_stream_stop
gate_stream_stop:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    bne   stop_checked
    push  {r4, lr}
    b     stream_stop_resume

/* frw_mft_video_stream_start inline hooks (lr saved by caller). */
    .global hook_stream_queue
hook_stream_queue:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    movne r1, #1
    moveq r1, #0
    bx    lr

    .global hook_stream_enc_mask
hook_stream_enc_mask:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    movne r2, #3
    moveq r2, #2
    bx    lr

/* write_frame_to_muxer inline hooks (lr saved by caller). */
    .global hook_ts_stream_cmp
hook_ts_stream_cmp:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    movne ip, #0
    moveq ip, #1
    cmp   r5, ip
    bx    lr

    .global hook_load_ts_r0
hook_load_ts_r0:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    ldrne r0, [r2, #0x10]
    ldreq r0, [r2, #0x4c]
    bx    lr

    .global hook_load_ts_r1
hook_load_ts_r1:
    LOAD_4K_FLAG ip
    cmp   ip, #0
    ldrne r1, [r2, #0x10]
    ldreq r1, [r2, #0x4c]
    bx    lr
