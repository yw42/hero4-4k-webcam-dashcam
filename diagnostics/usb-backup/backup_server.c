/* SPDX-License-Identifier: GPL-2.0 */
/* RAM-only, fixed read endpoints. No shell execution or NAND write operations. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include "mtd_read_abi.h"

#define CHUNK (4u * 1024u * 1024u)
static const char *device = "/dev/mtd0";
static struct mtd_info_user geometry;
static int geometry_ok;
static int geometry_errno;

static int send_all(int fd, const void *data, size_t len) {
    const unsigned char *p = data;
    while (len) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n; len -= (size_t)n;
    }
    return 0;
}
static void reply(int fd, int status, const void *data, size_t len) {
    char h[256];
    int n = snprintf(h, sizeof(h), "HTTP/1.0 %d %s\r\nContent-Type: application/octet-stream\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
        status, status == 200 ? "OK" : "Error", len);
    if (send_all(fd, h, (size_t)n) == 0) send_all(fd, data, len);
}
static void failure(int fd, const char *message) {
    char b[256];
    int n = snprintf(b, sizeof(b), "%s; errno=%d\n", message, errno);
    reply(fd, 500, b, (size_t)n);
}
static int bad_block(int fd, uint32_t offset) {
#ifdef HOST_TEST
    (void)fd; (void)offset;
    return 0;
#else
    int64_t pos = offset;
    return ioctl(fd, MEMGETBADBLOCK, &pos);
#endif
}
static int ecc_stats(int fd, struct mtd_ecc_stats *s) {
#ifdef HOST_TEST
    (void)fd; memset(s, 0, sizeof(*s)); return 0;
#else
    return ioctl(fd, ECCGETSTATS, s);
#endif
}
static int read_exact(int fd, void *buf, size_t len, uint32_t off) {
    unsigned char *p = buf;
    while (len) {
        ssize_t n = pread(fd, p, len, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { if (!n) errno = EIO; return -1; }
        p += n; len -= (size_t)n; off += (uint32_t)n;
    }
    return 0;
}
static void metadata(int client) {
    if (!geometry_ok) { errno = geometry_errno; failure(client, "MTD not verified read-only"); return; }
    int fd = open(device, O_RDONLY);
    if (fd < 0) { failure(client, "open MTD"); return; }
    struct mtd_ecc_stats s;
    if (ecc_stats(fd, &s) < 0) { failure(client, "ECCGETSTATS"); close(fd); return; }
    close(fd);
    char b[640];
    int n = snprintf(b, sizeof(b), "{\"schema\":1,\"size\":%u,\"erase_size\":%u,\"page_size\":%u,\"oob_size\":%u,\"flags\":%u,\"read_only\":true,\"chunk_size\":%u,\"corrected\":%u,\"failed\":%u,\"badblocks\":%u,\"bbtblocks\":%u,\"data_bad_block_policy\":\"pad_ff_preserve_offsets\",\"raw_layout\":\"page_then_oob_including_bad_blocks\"}\n",
        geometry.size, geometry.erasesize, geometry.writesize, geometry.oobsize,
        geometry.flags, CHUNK, s.corrected, s.failed, s.badblocks, s.bbtblocks);
    reply(client, 200, b, (size_t)n);
}
static void block_map(int client) {
    if (!geometry_ok) { errno = geometry_errno; failure(client, "MTD not verified read-only"); return; }
    int fd = open(device, O_RDONLY);
    if (fd < 0) { failure(client, "open MTD"); return; }
    size_t cap = ((size_t)geometry.size / geometry.erasesize) * 24 + 32;
    char *b = malloc(cap);
    if (!b) { failure(client, "allocate map"); close(fd); return; }
    size_t used = 0;
    for (uint32_t off = 0; off < geometry.size; off += geometry.erasesize) {
        int bad = bad_block(fd, off);
        if (bad < 0) { failure(client, "bad block map ioctl"); goto done; }
        used += (size_t)snprintf(b + used, cap - used, "%u %d\n", off, bad);
    }
    reply(client, 200, b, used);
done:
    free(b); close(fd);
}
static void chunk(int client, uint32_t index, int raw) {
    if (!geometry_ok) { errno = geometry_errno; failure(client, "MTD not verified read-only"); return; }
    uint64_t start = (uint64_t)index * CHUNK;
    if (start >= geometry.size) { reply(client, 404, "range\n", 6); return; }
    uint32_t len = geometry.size - (uint32_t)start;
    if (len > CHUNK) len = CHUNK;
    size_t outlen = len;
    if (raw) outlen += (size_t)(len / geometry.writesize) * geometry.oobsize;
    unsigned char *buf = malloc(outlen);
    if (!buf) { failure(client, "allocate chunk"); return; }
    int fd = open(device, O_RDONLY);
    if (fd < 0) { failure(client, "open MTD"); free(buf); return; }
    struct mtd_ecc_stats before, after;
    if (ecc_stats(fd, &before) < 0) { failure(client, "ECC before read"); goto done; }
    if (raw) {
#ifndef HOST_TEST
        if (ioctl(fd, MTDFILEMODE, MTD_FILE_MODE_RAW) < 0) {
            failure(client, "raw mode unavailable"); goto done;
        }
#endif
        size_t cursor = 0;
        for (uint32_t pos = 0; pos < len; pos += geometry.writesize) {
            uint32_t off = (uint32_t)start + pos;
            if (read_exact(fd, buf + cursor, geometry.writesize, off) < 0) {
                failure(client, "raw page read"); goto done;
            }
            cursor += geometry.writesize;
#ifdef HOST_TEST
            memset(buf + cursor, 0xff, geometry.oobsize);
#else
            struct mtd_oob_buf64 o = { .start = off, .length = geometry.oobsize,
                .usr_ptr = (uint64_t)(uintptr_t)(buf + cursor) };
            if (ioctl(fd, MEMREADOOB64, &o) < 0 || o.length != geometry.oobsize) {
                failure(client, "raw OOB read"); goto done;
            }
#endif
            cursor += geometry.oobsize;
        }
    } else {
        for (uint32_t pos = 0; pos < len; pos += geometry.erasesize) {
            uint32_t off = (uint32_t)start + pos;
            int bad = bad_block(fd, off);
            if (bad < 0) { failure(client, "bad block query"); goto done; }
            if (bad) memset(buf + pos, 0xff, geometry.erasesize);
            else if (read_exact(fd, buf + pos, geometry.erasesize, off) < 0) {
                failure(client, "ECC-corrected block read"); goto done;
            }
        }
        if (ecc_stats(fd, &after) < 0 || after.failed != before.failed) {
            failure(client, "uncorrectable ECC or statistics failure"); goto done;
        }
    }
    reply(client, 200, buf, outlen);
done:
    close(fd); free(buf);
}
static void fixed_file(int client, const char *path) {
#ifdef HOST_TEST
    const char *fixture = !strcmp(path, "/proc/mtd") ? "mtd0: 00800000 00020000 \"nand_full\"\n" :
        !strcmp(path, "/proc/cmdline") ? "mtdparts=fixture:-(nand_full)ro\n" : "fixture boot log\n";
    reply(client, 200, fixture, strlen(fixture));
    return;
#endif
    unsigned char b[65536]; size_t used = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) { failure(client, "metadata file unavailable"); return; }
    while (used < sizeof(b)) {
        ssize_t n = read(fd, b + used, sizeof(b) - used);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { failure(client, "metadata read"); close(fd); return; }
        if (!n) break;
        used += (size_t)n;
    }
    close(fd);
    if (used == sizeof(b)) reply(client, 500, "metadata too long\n", 18);
    else reply(client, 200, b, used);
}
static void handle(int fd) {
    char request[2048]; size_t used = 0;
    while (used < sizeof(request) - 1) {
        ssize_t n = recv(fd, request + used, sizeof(request) - 1 - used, 0);
        if (n <= 0) return;
        used += (size_t)n; request[used] = 0;
        if (strstr(request, "\r\n\r\n")) break;
    }
    char method[8], path[64], version[16];
    if (!strstr(request, "\r\n\r\n") || sscanf(request, "%7s %63s %15s", method, path, version) != 3 ||
        strcmp(method, "GET") || (strcmp(version, "HTTP/1.0") && strcmp(version, "HTTP/1.1"))) {
        reply(fd, 400, "GET only\n", 9); return;
    }
    if (!strcmp(path, "/info")) metadata(fd);
    else if (!strcmp(path, "/map")) block_map(fd);
    else if (!strcmp(path, "/mtd")) fixed_file(fd, "/proc/mtd");
    else if (!strcmp(path, "/cmdline")) fixed_file(fd, "/proc/cmdline");
    else if (!strcmp(path, "/boot")) fixed_file(fd, "/tmp/backup-boot.log");
    else if (!strncmp(path, "/data/", 6) || !strncmp(path, "/raw/", 5)) {
        int raw = !strncmp(path, "/raw/", 5);
        const char *s = path + (raw ? 5 : 6);
        uint32_t index = 0;
        if (!*s || strlen(s) > 4) { reply(fd, 400, "index\n", 6); return; }
        for (; *s; ++s) {
            if (*s < '0' || *s > '9') { reply(fd, 400, "index\n", 6); return; }
            index = index * 10 + (uint32_t)(*s - '0');
        }
        chunk(fd, index, raw);
    } else reply(fd, 404, "not found\n", 10);
}
int main(int argc, char **argv) {
    const char *bind_ip = "10.9.9.1";
#ifdef HOST_TEST
    if (argc != 2) return 2;
    device = argv[1]; bind_ip = "127.0.0.1";
#else
    (void)argv;
    if (argc != 1) return 2;
#endif
    signal(SIGPIPE, SIG_IGN);
    int fd = open(device, O_RDONLY);
    if (fd >= 0) {
#ifdef HOST_TEST
        struct stat st;
        if (fstat(fd, &st) == 0) {
            geometry.type = 4; geometry.size = (uint32_t)st.st_size;
            geometry.erasesize = 131072; geometry.writesize = 2048; geometry.oobsize = 64;
            geometry_ok = 1;
        }
#else
        geometry_ok = ioctl(fd, MEMGETINFO, &geometry) == 0;
#endif
        close(fd);
    }
    geometry_errno = errno;
    if (geometry_ok && (geometry.flags & MTD_WRITEABLE || geometry.type != 4 ||
        !geometry.size || geometry.size > 1073741824u ||
        geometry.erasesize < 16384 || geometry.erasesize > CHUNK ||
        !geometry.writesize || geometry.writesize > 16384 ||
        !geometry.oobsize || geometry.oobsize > 2048 ||
        CHUNK % geometry.erasesize || geometry.size % geometry.erasesize ||
        geometry.erasesize % geometry.writesize)) {
        geometry_ok = 0; geometry_errno = EINVAL;
    }
    int server = socket(AF_INET, SOCK_STREAM, 0), yes = 1;
    if (server < 0) return 3;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(2324) };
    if (inet_pton(AF_INET, bind_ip, &addr.sin_addr) != 1 ||
        bind(server, (struct sockaddr *)&addr, sizeof(addr)) || listen(server, 4)) {
        perror("backup server bind"); return 4;
    }
    fprintf(stderr, "read-only backup endpoints at %s:2324; geometry_ok=%d\n", bind_ip, geometry_ok);
    for (;;) {
        int client = accept(server, NULL, NULL);
        if (client < 0) { if (errno == EINTR) continue; return 5; }
        struct timeval timeout = { .tv_sec = 60, .tv_usec = 0 };
        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        handle(client); close(client);
    }
}
