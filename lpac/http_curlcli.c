// SPDX-License-Identifier: AGPL-3.0-only
// Part of a static build of lpac (https://github.com/estkme-group/lpac), whose
// driver code is AGPL-3.0-only; this file is distributed under the same license.
// lpac HTTP driver that runs the curl command-line program (the modem's own,
// built with GnuTLS) instead of linking libcurl. No shell is involved:
// arguments go straight to execv, so URLs and headers can't be misread.
#include "driver.h"
#include <euicc/interface.h>
#include <lpac/utils.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CURL_BIN_ENV ENV_HTTP_DRIVER "_CURL"
// Optional HTTP proxy (e.g. the relay on the computer the dongle is plugged into).
#define CURL_PROXY_ENV ENV_HTTP_DRIVER "_CURL_PROXY"

static const char *curl_bin = "/usr/bin/curl";
static const char *curl_proxy = NULL;

static int read_file(const char *path, uint8_t **buf, uint32_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    struct stat st;
    if (fstat(fileno(f), &st) != 0) { fclose(f); return -1; }
    *buf = malloc(st.st_size + 1);
    if (!*buf) { fclose(f); return -1; }
    *len = fread(*buf, 1, st.st_size, f);
    (*buf)[*len] = 0;
    fclose(f);
    return 0;
}

static int transmit(struct euicc_ctx *ctx, const char *url, uint32_t *rcode, uint8_t **rx, uint32_t *rx_len,
                    const uint8_t *tx, uint32_t tx_len, const char **h) {
    char dir[] = "/tmp/lpac-http-XXXXXX";
    char in[64], out[64];
    int fret = -1, pipefd[2] = {-1, -1};
    *rx = NULL; *rx_len = 0; *rcode = 0;
    if (!mkdtemp(dir)) return -1;
    snprintf(in, sizeof in, "%s/req", dir);
    snprintf(out, sizeof out, "%s/resp", dir);

    int fd = open(in, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) goto done;
    if (tx && tx_len && write(fd, tx, tx_len) != (ssize_t)tx_len) { close(fd); goto done; }
    close(fd);

    const char *argv[64];
    int n = 0;
    char data_arg[80];
    snprintf(data_arg, sizeof data_arg, "@%s", in);
    argv[n++] = curl_bin;
    argv[n++] = "-sS"; argv[n++] = "-k"; argv[n++] = "--max-time"; argv[n++] = "120";
    argv[n++] = "-o"; argv[n++] = out;
    argv[n++] = "-w"; argv[n++] = "%{http_code}";
    if (curl_proxy) { argv[n++] = "--proxy"; argv[n++] = curl_proxy; }
    for (int i = 0; h && h[i] && n < 54; i++) { argv[n++] = "-H"; argv[n++] = h[i]; }
    if (tx) { argv[n++] = "--data-binary"; argv[n++] = data_arg; }
    argv[n++] = "--"; argv[n++] = url; argv[n] = NULL;

    if (pipe(pipefd) != 0) goto done;
    pid_t pid = fork();
    if (pid < 0) goto done;
    if (pid == 0) {
        dup2(pipefd[1], 1);
        close(pipefd[0]); close(pipefd[1]);
        execv(curl_bin, (char *const *)argv);
        _exit(127);
    }
    close(pipefd[1]); pipefd[1] = -1;
    char code[16] = {0};
    ssize_t r, got = 0;
    while (got < (ssize_t)sizeof code - 1 && (r = read(pipefd[0], code + got, sizeof code - 1 - got)) > 0) got += r;
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "curl failed (exit %d) for %s\n", WIFEXITED(status) ? WEXITSTATUS(status) : -1, url);
        goto done;
    }
    *rcode = (uint32_t)atoi(code);
    if (read_file(out, rx, rx_len) != 0) { *rx = calloc(1, 1); *rx_len = 0; }
    fret = 0;
done:
    if (pipefd[0] >= 0) close(pipefd[0]);
    if (pipefd[1] >= 0) close(pipefd[1]);
    unlink(in); unlink(out); rmdir(dir);
    return fret;
}

static int init(struct euicc_http_interface *ifs) {
    memset(ifs, 0, sizeof *ifs);
    const char *b = getenv(CURL_BIN_ENV);
    if (b && *b) curl_bin = b;
    const char *px = getenv(CURL_PROXY_ENV);
    curl_proxy = (px && *px) ? px : NULL;
    if (access(curl_bin, X_OK) != 0) { fprintf(stderr, "curl not found at %s\n", curl_bin); return -1; }
    ifs->transmit = transmit;
    return 0;
}

const struct euicc_driver driver_http_curlcli_if = {
    .type = DRIVER_HTTP,
    .name = "curl",
    .init = (int (*)(void *))init,
    .main = NULL,
    .fini = NULL,
};
