// atc: send AT commands to the modem's internal AT channel and print the replies.
// usage: atc [-t seconds] [-d device] "AT..." ["AT..." ...]
// Holds /tmp/netcard-at.lock (flock) for the whole exchange, the same lock lpac
// is run under, so the two never interleave on the channel.
// Exit status: 0 if every command ended in OK, 1 otherwise, 2 on usage/IO errors.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int final_line(const char *l) {
    return !strcmp(l, "OK") || !strcmp(l, "ERROR") || !strncmp(l, "+CME ERROR", 10) ||
           !strncmp(l, "+CMS ERROR", 10) || !strcmp(l, "NO CARRIER");
}

int main(int argc, char **argv) {
    const char *dev = "/dev/smd9";
    double timeout = 5;
    int opt;
    while ((opt = getopt(argc, argv, "t:d:")) != -1) {
        if (opt == 't') timeout = atof(optarg);
        else if (opt == 'd') dev = optarg;
        else return 2;
    }
    if (optind >= argc) {
        fprintf(stderr, "usage: atc [-t seconds] [-d device] AT...\n");
        return 2;
    }
    int lk = open("/tmp/netcard-at.lock", O_RDWR | O_CREAT, 0600);
    if (lk < 0 || flock(lk, LOCK_EX) != 0) { perror("lock"); return 2; }
    int fd = open(dev, O_RDWR | O_NOCTTY);
    if (fd < 0) { perror(dev); return 2; }
    struct termios t;
    if (tcgetattr(fd, &t) == 0) { cfmakeraw(&t); tcsetattr(fd, TCSANOW, &t); }

    // Drain anything left over (late replies, unsolicited lines).
    char buf[4096];
    struct pollfd p = {fd, POLLIN, 0};
    while (poll(&p, 1, 50) > 0 && read(fd, buf, sizeof buf) > 0) {}

    int status = 0;
    for (int i = optind; i < argc; i++) {
        const char *cmd = argv[i];
        if (write(fd, cmd, strlen(cmd)) < 0 || write(fd, "\r", 1) < 0) { perror("write"); return 2; }
        char line[8192];
        size_t len = 0;
        int done = 0, ok = 0;
        double end = now() + timeout;
        while (!done) {
            int left = (int)((end - now()) * 1000);
            if (left <= 0) { printf("TIMEOUT\n"); break; }
            if (poll(&p, 1, left) <= 0) continue;
            ssize_t n = read(fd, buf, sizeof buf);
            if (n <= 0) continue;
            for (ssize_t k = 0; k < n && !done; k++) {
                char c = buf[k];
                if (c == '\r') continue;
                if (c != '\n') { if (len < sizeof line - 1) line[len++] = c; continue; }
                line[len] = 0;
                len = 0;
                if (!line[0] || !strcmp(line, cmd)) continue; // blank or echo
                printf("%s\n", line);
                if (final_line(line)) { done = 1; ok = !strcmp(line, "OK"); }
            }
        }
        if (!ok) status = 1;
    }
    fflush(stdout);
    return status;
}
