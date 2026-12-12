// SPDX-License-Identifier: GPL-2.0
/*
 * Read or write a CSI key (the camera's Linux<->RTOS status store) through
 * GoPro's own /usr/lib/libcsi.so, with safe POSIX mqueue pre-check so missing
 * /to_gpnet never triggers libcsi.so's fatal gpMbox_txopen() assertion.
 *
 *   h4csi ready                      exits 0 if /to_gpnet exists, 1 otherwise
 *   h4csi wait [seconds]             waits up to N seconds (default 30) for /to_gpnet
 *   h4csi get <key>                  prints the value as a number and as hex bytes
 *   h4csi check-num <key> <number>   exits 0 iff len==4 and uint32 value == number
 *   h4csi set <key> <number>         stores a 32-bit little-endian number
 *
 * Signatures recovered from libcsi.so (v05.00.00):
 *   int csi_set(uint8_t key, const void *val, uint32_t len);
 *   int csi_get(uint8_t key, uint32_t max, uint32_t *len, void *val);
 * Keys are 0..0x59; e.g. 0x3d = CSI_BATTERY_EXTERNAL_POWER,
 * 0x43 = CSI_PREVENT_RTOS_DEEP_SLEEP (75 = arm runtime 4K no-SD mode),
 * 0x4d = CSI_DEBUG_TESTFLAGS (13387 = RTOS 4K arming ACK).
 */
#define _DEFAULT_SOURCE
#include <fcntl.h>
#include <mqueue.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int csi_set(uint8_t key, const void *val, uint32_t len);
int csi_get(uint8_t key, uint32_t max, uint32_t *len, void *val);

static int gpnet_ready(void)
{
	mqd_t mq = mq_open("/to_gpnet", O_WRONLY | O_NONBLOCK);
	if (mq == (mqd_t)-1)
		return 0;
	mq_close(mq);
	return 1;
}

static int usage(void)
{
	fprintf(stderr, "usage: h4csi ready | h4csi wait [sec] | h4csi get <key> | "
	                "h4csi check-num <key> <u32> | h4csi set <key> <number>\n");
	return 2;
}

int main(int argc, char **argv)
{
	unsigned char buf[1500];
	uint32_t len = 0, i;
	int32_t num;
	int key, rc;
	char *end = NULL;

	if (argc < 2)
		return usage();

	if (!strcmp(argv[1], "ready"))
		return gpnet_ready() ? 0 : 1;

	if (!strcmp(argv[1], "wait")) {
		int secs = argc >= 3 ? atoi(argv[2]) : 30;
		if (secs < 1)
			secs = 1;
		if (secs > 120)
			secs = 120;
		for (int step = 0; step < secs * 2; step++) {
			if (gpnet_ready())
				return 0;
			usleep(500000);
		}
		if (gpnet_ready())
			return 0;
		fprintf(stderr, "h4csi: /to_gpnet not ready after %ds\n", secs);
		return 1;
	}

	if (argc < 3)
		return usage();
	key = (int)strtol(argv[2], &end, 0);
	if (!argv[2][0] || (end && *end) || key < 0 || key > 0x59)
		return usage();

	if (!gpnet_ready()) {
		fprintf(stderr, "h4csi: /to_gpnet not ready\n");
		return 1;
	}

	if (!strcmp(argv[1], "get") && argc == 3) {
		rc = csi_get((uint8_t)key, sizeof(buf), &len, buf);
		if (rc != 0) {
			printf("csi_get(0x%02x) rc=%d\n", key, rc);
			return 1;
		}
		num = 0;
		for (i = 0; i < len && i < 4; i++)
			num |= (int32_t)buf[i] << (8 * i);
		printf("key 0x%02x len %u num %d hex", key, len, num);
		for (i = 0; i < len; i++)
			printf(" %02x", buf[i]);
		printf("\n");
		return 0;
	}

	if (!strcmp(argv[1], "check-num") && argc == 4) {
		unsigned long want = strtoul(argv[3], &end, 0);
		if (!argv[3][0] || (end && *end) || want > 0xffffffffUL)
			return usage();
		rc = csi_get((uint8_t)key, sizeof(buf), &len, buf);
		if (rc != 0) {
			printf("csi_get(0x%02x) rc=%d\n", key, rc);
			return 1;
		}
		uint32_t unum = 0;
		for (i = 0; i < len && i < 4; i++)
			unum |= (uint32_t)buf[i] << (8 * i);
		int ok = (len == 4 && unum == (uint32_t)want);
		printf("key 0x%02x len %u num %u expected %lu %s\n",
		       key, len, unum, want, ok ? "ok" : "mismatch");
		return ok ? 0 : 1;
	}

	if (!strcmp(argv[1], "set") && argc == 4) {
		num = (int32_t)strtol(argv[3], &end, 0);
		if (!argv[3][0] || (end && *end))
			return usage();
		rc = csi_set((uint8_t)key, &num, sizeof(num));
		printf("csi_set(0x%02x, %d) rc=%d\n", key, num, rc);
		return rc != 0;
	}
	return usage();
}
