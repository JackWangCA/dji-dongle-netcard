/*
 * netcard-relay: lend this computer's internet to the dongle for eSIM downloads.
 *
 * Double-click it (or run it in a terminal) while you add an eSIM from the
 * dongle's page, and close the window when the download is done.
 *
 * It's an HTTPS-only relay (HTTP CONNECT to port 443). It listens only on the
 * USB connection to the dongle (192.168.225.x) and accepts only the dongle
 * (192.168.225.1). The dongle's page finds it by asking for /netcard-relay.
 * The traffic is the carrier's own end-to-end encrypted HTTPS; the relay
 * can't read it. Same behaviour as tools/relay.py, with nothing to install.
 *
 * Builds for macOS, Linux and Windows from this one file (see build.sh).
 * SPDX-License-Identifier: MIT
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
typedef SOCKET sock_t;
#define CLOSESOCK closesocket
#define BADSOCK INVALID_SOCKET
#define sleep_s(n) Sleep((n) * 1000)
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define CLOSESOCK close
#define BADSOCK (-1)
#define sleep_s(n) sleep(n)
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PORT 8118
#define DONGLE "192.168.225.1"

static void say(const char *fmt, const char *arg) {
    printf(fmt, arg);
    fflush(stdout);
}

/* This computer's address on the dongle's USB network, or 0 if not connected. */
static int usb_address(char *out, size_t n) {
    sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == BADSOCK) return 0;
    struct sockaddr_in to = {0}, me = {0};
    to.sin_family = AF_INET;
    to.sin_port = htons(80);
    inet_pton(AF_INET, DONGLE, &to.sin_addr);
    socklen_t len = sizeof me;
    int ok = connect(s, (struct sockaddr *)&to, sizeof to) == 0 &&
             getsockname(s, (struct sockaddr *)&me, &len) == 0;
    CLOSESOCK(s);
    if (!ok) return 0;
    inet_ntop(AF_INET, &me.sin_addr, out, (socklen_t)n);
    return strncmp(out, "192.168.225.", 12) == 0 && strcmp(out, DONGLE) != 0;
}

static int send_all(sock_t s, const char *p, int n) {
    while (n > 0) {
        int k = send(s, p, n, 0);
        if (k <= 0) return -1;
        p += k;
        n -= k;
    }
    return 0;
}

static void reply(sock_t s, const char *text) { send_all(s, text, (int)strlen(text)); }

static sock_t dial(const char *host) {
    struct addrinfo hints = {0}, *res, *r;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, "443", &hints, &res) != 0) return BADSOCK;
    sock_t s = BADSOCK;
    for (r = res; r; r = r->ai_next) {
        s = socket(r->ai_family, r->ai_socktype, r->ai_protocol);
        if (s == BADSOCK) continue;
        if (connect(s, r->ai_addr, (int)r->ai_addrlen) == 0) break;
        CLOSESOCK(s);
        s = BADSOCK;
    }
    freeaddrinfo(res);
    return s;
}

static void pipe_both(sock_t a, sock_t b) {
    char buf[16384];
    for (;;) {
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(a, &rd);
        FD_SET(b, &rd);
        struct timeval tv = {120, 0};
        int maxfd = (int)(a > b ? a : b) + 1;
        if (select(maxfd, &rd, NULL, NULL, &tv) <= 0) return;
        sock_t from[2] = {a, b}, to[2] = {b, a};
        for (int i = 0; i < 2; i++) {
            if (!FD_ISSET(from[i], &rd)) continue;
            int k = recv(from[i], buf, sizeof buf, 0);
            if (k <= 0 || send_all(to[i], buf, k) < 0) return;
        }
    }
}

static void handle(sock_t c) {
    char head[8192];
    int n = 0;
    while (n < (int)sizeof head - 1) {
        int k = recv(c, head + n, (int)sizeof head - 1 - n, 0);
        if (k <= 0) goto done;
        n += k;
        head[n] = 0;
        if (strstr(head, "\r\n\r\n")) break;
    }
    head[n] = 0;
    if (strncmp(head, "GET /netcard-relay ", 19) == 0) {
        reply(c, "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nnetcard-relay\n");
        goto done;
    }
    char host[300];
    unsigned port = 0;
    if (sscanf(head, "CONNECT %299[^: ]:%u ", host, &port) != 2) {
        reply(c, "HTTP/1.0 405 Only CONNECT\r\n\r\n");
        goto done;
    }
    if (port != 443) {
        reply(c, "HTTP/1.0 403 Only HTTPS\r\n\r\n");
        goto done;
    }
    sock_t u = dial(host);
    if (u == BADSOCK) {
        reply(c, "HTTP/1.0 502 Cannot reach host\r\n\r\n");
        goto done;
    }
    reply(c, "HTTP/1.0 200 Connection established\r\n\r\n");
    say("  relaying to %s\n", host);
    pipe_both(c, u);
    CLOSESOCK(u);
done:
    CLOSESOCK(c);
}

#ifdef _WIN32
static unsigned __stdcall worker(void *p) { handle((sock_t)(uintptr_t)p); return 0; }
#else
static void *worker(void *p) { handle((sock_t)(intptr_t)p); return NULL; }
#endif

int main(void) {
#ifdef _WIN32
    WSADATA w;
    WSAStartup(MAKEWORD(2, 2), &w);
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    printf("netcard-relay: lends this computer's internet to the dongle for eSIM downloads.\n\n");
    char ip[64];
    int waited = 0;
    while (!usb_address(ip, sizeof ip)) {
        if (!waited++) say("%s", "Waiting for the dongle... plug it in and make sure its network adapter is on.\n");
        sleep_s(3);
    }
    sock_t srv = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons(PORT);
    inet_pton(AF_INET, ip, &a.sin_addr);
    if (bind(srv, (struct sockaddr *)&a, sizeof a) != 0 || listen(srv, 16) != 0) {
        say("Couldn't listen on %s:8118. Is another relay already open?\n", ip);
        say("%s", "Press Enter to close.\n");
        getchar();
        return 1;
    }
    say("Relay on %s:8118.\n", ip);
    say("%s", "Now press Download on the dongle's page. Close this window when it's done.\n\n");
    for (;;) {
        struct sockaddr_in from;
        socklen_t len = sizeof from;
        sock_t c = accept(srv, (struct sockaddr *)&from, &len);
        if (c == BADSOCK) continue;
        char who[64];
        inet_ntop(AF_INET, &from.sin_addr, who, sizeof who);
        if (strcmp(who, DONGLE) != 0) {
            CLOSESOCK(c);
            continue;
        }
#ifdef _WIN32
        HANDLE t = (HANDLE)_beginthreadex(NULL, 0, worker, (void *)(uintptr_t)c, 0, NULL);
        if (t) CloseHandle(t); else CLOSESOCK(c);
#else
        pthread_t t;
        if (pthread_create(&t, NULL, worker, (void *)(intptr_t)c) == 0) pthread_detach(t);
        else CLOSESOCK(c);
#endif
    }
}
