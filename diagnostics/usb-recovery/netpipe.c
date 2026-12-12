/* SPDX-License-Identifier: GPL-2.0 */
/* Minimal fixed-purpose TCP file/stream helper for RAM recovery (no shell). */
#define _FILE_OFFSET_BITS 64
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int listen_port(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        perror("socket");
        return -1;
    }
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(s);
        return -1;
    }
    if (listen(s, 4) < 0) {
        perror("listen");
        close(s);
        return -1;
    }
    return s;
}

static int write_all(int fd, const unsigned char *buf, size_t n) {
    while (n > 0) {
        ssize_t w = write(fd, buf, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        buf += w;
        n -= (size_t)w;
    }
    return 0;
}

static int pump(int src, int dst) {
    static unsigned char buf[65536];
    for (;;) {
        ssize_t r = read(src, buf, sizeof(buf));
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) return -1;
        if (r == 0) return 0;
        if (write_all(dst, buf, (size_t)r) < 0) return -1;
    }
}

static int cmd_serve_log(int port, const char *path) {
    int srv = listen_port(port);
    if (srv < 0) return 1;
    for (;;) {
        int cli = accept(srv, NULL, NULL);
        if (cli < 0) {
            if (errno == EINTR) continue;
            usleep(100000);
            continue;
        }
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            pump(fd, cli);
            close(fd);
        }
        shutdown(cli, SHUT_WR);
        close(cli);
    }
}

static int cmd_send_stdin(int port) {
    int srv = listen_port(port);
    if (srv < 0) return 1;
    int cli = -1;
    while (cli < 0) {
        cli = accept(srv, NULL, NULL);
        if (cli < 0 && errno != EINTR) {
            perror("accept");
            close(srv);
            return 1;
        }
    }
    int rc = pump(STDIN_FILENO, cli);
    shutdown(cli, SHUT_WR);
    close(cli);
    close(srv);
    return rc == 0 ? 0 : 1;
}

static int cmd_recv_file(int port, const char *path) {
    int srv = listen_port(port);
    if (srv < 0) return 1;
    int cli = -1;
    while (cli < 0) {
        cli = accept(srv, NULL, NULL);
        if (cli < 0 && errno != EINTR) {
            perror("accept");
            close(srv);
            return 1;
        }
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        perror("open");
        close(cli);
        close(srv);
        return 1;
    }
    int rc = pump(cli, fd);
    if (rc == 0 && fsync(fd) < 0) rc = -1;
    close(fd);
    close(cli);
    close(srv);
    return rc == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    if (argc == 4 && strcmp(argv[1], "serve-log") == 0) {
        return cmd_serve_log(atoi(argv[2]), argv[3]);
    }
    if (argc == 3 && strcmp(argv[1], "send-stdin") == 0) {
        return cmd_send_stdin(atoi(argv[2]));
    }
    if (argc == 4 && strcmp(argv[1], "recv-file") == 0) {
        return cmd_recv_file(atoi(argv[2]), argv[3]);
    }
    fprintf(stderr, "usage: netpipe serve-log PORT FILE | send-stdin PORT | recv-file PORT FILE\n");
    return 2;
}
