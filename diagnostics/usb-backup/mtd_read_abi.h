/* SPDX-License-Identifier: GPL-2.0 */
/* Read-only subset of Linux v3.8 include/uapi/mtd/mtd-abi.h.
 * No erase, write, unlock or bad-block-marking ioctl is defined here. */
#include <stdint.h>
#include <sys/ioctl.h>
struct mtd_info_user {
    uint8_t type;
    uint32_t flags, size, erasesize, writesize, oobsize;
    uint64_t padding;
};
struct mtd_ecc_stats { uint32_t corrected, failed, badblocks, bbtblocks; };
struct mtd_oob_buf64 {
    uint64_t start;
    uint32_t pad, length;
    uint64_t usr_ptr;
};
#define MEMGETINFO _IOR('M', 1, struct mtd_info_user)
#define MEMGETBADBLOCK _IOW('M', 11, int64_t)
#define ECCGETSTATS _IOR('M', 18, struct mtd_ecc_stats)
#define MTDFILEMODE _IO('M', 19)
#define MEMREADOOB64 _IOWR('M', 22, struct mtd_oob_buf64)
#define MTD_WRITEABLE 0x400
#define MTD_FILE_MODE_RAW 3
_Static_assert(sizeof(struct mtd_info_user) == 32, "MTD info ABI");
_Static_assert(sizeof(struct mtd_oob_buf64) == 24, "MTD OOB ABI");
