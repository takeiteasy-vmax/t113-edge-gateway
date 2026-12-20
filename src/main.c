#define _GNU_SOURCE
#include "rtu.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/serial.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stopping;
static void stop(int signal_number) { (void)signal_number; stopping = 1; }

static int64_t monotonic_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void pause_ms(unsigned ms)
{
    struct timespec delay = { ms / 1000, (long)(ms % 1000) * 1000000 };
    while (!stopping && nanosleep(&delay, &delay) && errno == EINTR) {}
}

static int open_serial(const char *path, int rs485, speed_t baud)
{
    int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    struct termios tty;
    if (tcgetattr(fd, &tty)) goto fail;
    cfmakeraw(&tty);
    tty.c_cflag &= ~(PARENB | CSTOPB | CSIZE | CRTSCTS);
    tty.c_cflag |= CS8 | CLOCAL | CREAD;
    if (cfsetispeed(&tty, baud) || cfsetospeed(&tty, baud) ||
        tcsetattr(fd, TCSANOW, &tty)) goto fail;
    if (rs485) {
        struct serial_rs485 config = {0};
        config.flags = SER_RS485_ENABLED | SER_RS485_RTS_ON_SEND;
        if (ioctl(fd, TIOCSRS485, &config) < 0) goto fail;
    }
    return fd;
fail:
    { int saved = errno; close(fd); errno = saved; }
    return -1;
}

/* A single absolute deadline bounds the whole transaction, including partial IO. */
static int wait_ready(int fd, short events, int64_t deadline)
{
    while (!stopping) {
        int64_t remaining = deadline - monotonic_ms();
        if (remaining <= 0) { errno = ETIMEDOUT; return -1; }
        struct pollfd p = { .fd = fd, .events = events };
        int result = poll(&p, 1, (int)remaining);
        if (result < 0 && errno == EINTR) continue;
        if (result < 0) return -1;
        if (!result) { errno = ETIMEDOUT; return -1; }
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) { errno = EIO; return -1; }
        if (p.revents & events) return 0;
    }
    errno = EINTR;
    return -1;
}

static int exchange(int fd, uint8_t slave, uint16_t addr, uint16_t count,
                    uint16_t *values, uint8_t *exception, unsigned timeout_ms)
{
    uint8_t request[8], response[255];
    rtu_request(request, slave, addr, count);
    if (tcflush(fd, TCIFLUSH)) return -1;
    int64_t deadline = monotonic_ms() + timeout_ms;
    size_t sent = 0;
    while (sent < sizeof(request)) {
        if (wait_ready(fd, POLLOUT, deadline)) return -1;
        ssize_t n = write(fd, request + sent, sizeof(request) - sent);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) { if (!n) errno = EIO; return -1; }
        sent += (size_t)n;
    }
    size_t used = 0, expected = 3;
    while (used < expected) {
        if (wait_ready(fd, POLLIN, deadline)) return -1;
        ssize_t n = read(fd, response + used, expected - used);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) { if (!n) errno = EIO; return -1; }
        used += (size_t)n;
        if (used == 3) {
            if (response[1] == 0x83) expected = 5;
            else if (response[1] == 3 && response[2] == count * 2)
                expected = (size_t)response[2] + 5;
            else { errno = EBADMSG; return -1; }
        }
    }
    int result = rtu_decode(response, used, slave, count, values, exception);
    if (result < 0) errno = EBADMSG;
    return result;
}

static int publish(const char *path, const uint16_t *values, unsigned count,
                   unsigned long ok, unsigned long failures, int status,
                   unsigned exception)
{
    char *temp = NULL;
    if (asprintf(&temp, "%s.XXXXXX", path) < 0) return -1;
    int fd = mkstemp(temp);
    if (fd < 0) { free(temp); return -1; }
    FILE *out = fdopen(fd, "w");
    if (!out) { close(fd); unlink(temp); free(temp); return -1; }
    fprintf(out, "{\"timestamp\":%lld,\"online\":%s,\"successes\":%lu,"
            "\"failures\":%lu,\"exception\":%u,\"registers\":[",
            (long long)time(NULL), status == 0 ? "true" : "false", ok, failures, exception);
    if (status == 0)
        for (unsigned i = 0; i < count; ++i)
            fprintf(out, "%s%u", i ? "," : "", (unsigned)values[i]);
    fprintf(out, "]}\n");
    int failed = ferror(out);
    if (fclose(out)) failed = 1;
    if (!failed && rename(temp, path)) failed = 1;
    if (failed) unlink(temp);
    free(temp);
    return failed ? -1 : 0;
}

static long number(const char *text, long min, long max)
{
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno || end == text || *end || value < min || value > max) return -1;
    return value;
}

static speed_t baud_rate(long value)
{
    switch (value) {
    case 9600: return B9600;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
    default: return 0;
    }
}

int main(int argc, char **argv)
{
    if (argc < 6) {
        fprintf(stderr, "Usage: %s DEVICE SLAVE ADDRESS COUNT JSON [--rs485] [--baud=RATE] [--timeout-ms=MS]\n", argv[0]);
        return 2;
    }
    long slave = number(argv[2], 1, 247), addr = number(argv[3], 0, 65535);
    long count = number(argv[4], 1, 125);
    if (slave < 0 || addr < 0 || count < 0 || addr + count > 65536) return 2;
    speed_t baud = B9600;
    unsigned timeout_ms = 1500;
    int rs485 = 0;
    for (int i = 6; i < argc; ++i) {
        if (!strcmp(argv[i], "--rs485")) rs485 = 1;
        else if (!strncmp(argv[i], "--baud=", 7)) {
            baud = baud_rate(number(argv[i] + 7, 9600, 115200));
            if (!baud) { fprintf(stderr, "Unsupported baud rate\n"); return 2; }
        } else if (!strncmp(argv[i], "--timeout-ms=", 13)) {
            long value = number(argv[i] + 13, 100, 60000);
            if (value < 0) { fprintf(stderr, "Invalid timeout\n"); return 2; }
            timeout_ms = (unsigned)value;
        } else { fprintf(stderr, "Unknown option: %s\n", argv[i]); return 2; }
    }
    struct sigaction action = { .sa_handler = stop };
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    int fd = -1;
    unsigned long ok = 0, failures = 0;
    unsigned backoff = 1000;
    uint16_t values[125];
    while (!stopping) {
        uint8_t exception = 0;
        if (fd < 0) fd = open_serial(argv[1], rs485, baud);
        int status = fd < 0 ? -1 : exchange(fd, (uint8_t)slave, (uint16_t)addr,
                                              (uint16_t)count, values, &exception, timeout_ms);
        if (stopping) break;
        if (!status) { ++ok; backoff = 1000; }
        else {
            ++failures;
            if (status < 0) {
                fprintf(stderr, "Serial transaction: %s\n", strerror(errno));
                if (fd >= 0) { close(fd); fd = -1; }
            } else fprintf(stderr, "Modbus exception: %u\n", (unsigned)exception);
        }
        if (publish(argv[5], values, (unsigned)count, ok, failures, status, exception))
            perror("publish");
        pause_ms(backoff);
        if (status && backoff < 8000) backoff *= 2;
    }
    if (fd >= 0) close(fd);
    return 0;
}
