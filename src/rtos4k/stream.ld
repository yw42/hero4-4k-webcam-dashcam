/* Exact stock RTOS v05.00.00 addresses; see docs/4K30_INVESTIGATION.md
 * and docs/TF_UPDATE_FAILURE_ROOT_CAUSE.md.
 * Placed in retired UART test_btree helper code (0x03a1c6a8..0x03a1cea0)
 * inside RO+X .text (0x03300000..0x03ed5d50), leaving stock record_muxer_open
 * intact for dashcam and normal camera operation. */
ENTRY(nofile_open)
SECTIONS {
    . = 0x03a1c6a8;
    .text : { *(.text.entry) *(.text.gates) *(.text*) *(.rodata*) }
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    ASSERT(SIZEOF(.data) == 0 && SIZEOF(.bss) == 0, "payload must not introduce state")
    ASSERT(. <= 0x03a1cea0, "payload exceeds isolated test_btree code slot")
    /DISCARD/ : { *(.comment) *(.note*) *(.ARM.attributes) *(.ARM.exidx*) *(.ARM.extab*) }
}

/* Volatile 4K mode flag in zero-initialized RW .data tail page (0x040e48ac..0x040e4fff).
 * Verified zero references in stock v05.00.00; zeroed on cold boot & hibernation resume. */
g_4k_mode = 0x040e4f00;

/* Runtime-patched 4K30 Wide RW .data entries (untouched until arm_4k_mode). */
idle_4k30_wide_flag = 0x0402fea0;
bitrate_4k30_std = 0x03eec55c;
bitrate_4k30_pt = 0x03eec580;
gop_n_4k30_std = 0x03eec578;
gop_n_4k30_pt = 0x03eec58c;

/* Stock RTOS data & functions. */
main_time = 0x044a5230;
secondary_time = 0x044a5254;
file_handles = 0x0405412c;
ts_handle = 0x04054138;
sd_account = 0x041cc8c8;
record_state = 0x03ee3f90;
mode_config = 0x039d9888;
protune_enabled = 0x039d9a0c;
ts_create = 0x03b65004;
ts_init = 0x03b652fc;
ts_start = 0x03b65494;
ts_stop = 0x03b655ac;
ts_free = 0x03b651b4;
encoder_start = 0x03a6057c;
encoder_stop = 0x03a608b8;
unregister_handlers = 0x03a5ef90;
wiman_csi_set_num = 0x03a71e8c;

/* Stock function resume points (+4 past prologue push). */
sd_write_sector_resume = 0x039fa7e4;
sd_erase_resume = 0x039fa25c;
sd_write_single_resume = 0x039f75cc;
sd_write_multi_resume = 0x039f7a14;
sd_cmd38_erase_resume = 0x039f8cb0;
record_start_resume = 0x03a60c38;
muxer_open_resume = 0x03a5f190;
stream_stop_resume = 0x03a61624;
