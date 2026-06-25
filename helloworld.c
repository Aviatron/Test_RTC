/*
 * pcf8563_test.c — functional test for devnp-pcf8563 resource manager.
 *
 * Tests:
 *   1. open /dev/rtc-pcf8563
 *   2. read()  — ASCII timestamp "YYYY-MM-DD HH:MM:SS"
 *   3. DCMD_PCF8563_GETTIME — struct tm via devctl
 *   4. DCMD_PCF8563_GETVL  — battery / VL flag
 *   5. DCMD_PCF8563_SETTIME + GETTIME round-trip
 *   6. write() ASCII "YYYY-MM-DD HH:MM:SS"
 *   7. monotonicity (time advances over 2 s)
 *
 * Compile:
 *   qcc -o pcf8563_test pcf8563_test.c
 *
 * Run (devnp-pcf8563 must already be running):
 *   ./pcf8563_test
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <devctl.h>
#include <sys/neutrino.h>

/* ---- DCMD definitions (mirrors pcf8563.h) ---- */
#define DCMD_PCF8563_GETTIME  __DIOTF(_DCMD_MISC, 0x60, struct tm)
#define DCMD_PCF8563_SETTIME  __DIOT(_DCMD_MISC,  0x61, struct tm)
#define DCMD_PCF8563_GETVL    __DIOTF(_DCMD_MISC, 0x62, int)

#define RTC_DEV "/dev/rtc-pcf8563"

static int g_pass;
static int g_fail;

static void pass(const char *name)
{
    printf("  [PASS] %s\n", name);
    g_pass++;
}

static void fail(const char *name, const char *reason)
{
    printf("  [FAIL] %s — %s\n", name, reason ? reason : "");
    g_fail++;
}

static int open_dev(void)
{
    int fd = open(RTC_DEV, O_RDWR);
    if (fd < 0) {
        char msg[128];
        snprintf(msg, sizeof(msg), "open %s: %s", RTC_DEV, strerror(errno));
        fail("open device", msg);
    } else {
        pass("open device");
    }
    return fd;
}

/* ------------------------------------------------------------------ */

static void test_read(void)
{
    printf("\n[1] read() ASCII timestamp\n");

    int fd = open(RTC_DEV, O_RDONLY);
    if (fd < 0) {
        fail("open for read", strerror(errno));
        return;
    }

    char buf[64];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);

    if (n <= 0) {
        fail("read() returns bytes", strerror(errno));
        return;
    }
    buf[n] = '\0';
    if (n > 0 && buf[n - 1] == '\n')
        buf[n - 1] = '\0';

    printf("       → \"%s\"\n", buf);
    pass("read() returns bytes");

    int Y, Mo, D, h, m, s;
    if (sscanf(buf, "%d-%d-%d %d:%d:%d", &Y, &Mo, &D, &h, &m, &s) != 6) {
        fail("read() format YYYY-MM-DD HH:MM:SS", "parse failed");
        return;
    }
    pass("read() format YYYY-MM-DD HH:MM:SS");

    int ok = (Y >= 2000 && Y <= 2099) &&
             (Mo >= 1 && Mo <= 12) &&
             (D  >= 1 && D  <= 31) &&
             (h  >= 0 && h  <= 23) &&
             (m  >= 0 && m  <= 59) &&
             (s  >= 0 && s  <= 59);
    if (ok) pass("read() values in valid range");
    else    fail("read() values in valid range", "out of range");
}

/* ------------------------------------------------------------------ */

static void test_gettime(int fd)
{
    printf("\n[2] DCMD_PCF8563_GETTIME\n");

    struct tm t;
    memset(&t, 0, sizeof(t));

    int rc = devctl(fd, DCMD_PCF8563_GETTIME, &t, sizeof(t), NULL);
    if (rc != EOK) {
        char msg[64];
        snprintf(msg, sizeof(msg), "devctl errno %d (%s)", rc, strerror(rc));
        fail("DCMD_PCF8563_GETTIME", msg);
        return;
    }
    pass("DCMD_PCF8563_GETTIME");

    printf("       → %04d-%02d-%02d %02d:%02d:%02d wday=%d\n",
           t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
           t.tm_hour, t.tm_min, t.tm_sec, t.tm_wday);

    int ok = (t.tm_year >= 120 && t.tm_year <= 199) &&
             (t.tm_mon  >= 0   && t.tm_mon  <= 11)  &&
             (t.tm_mday >= 1   && t.tm_mday <= 31)  &&
             (t.tm_hour >= 0   && t.tm_hour <= 23)  &&
             (t.tm_min  >= 0   && t.tm_min  <= 59)  &&
             (t.tm_sec  >= 0   && t.tm_sec  <= 59)  &&
             (t.tm_wday >= 0   && t.tm_wday <= 6);
    if (ok) pass("GETTIME fields in valid range");
    else    fail("GETTIME fields in valid range", "out of range");
}

/* ------------------------------------------------------------------ */

static void test_getvl(int fd)
{
    printf("\n[3] DCMD_PCF8563_GETVL\n");

    int vl = -1;
    int rc = devctl(fd, DCMD_PCF8563_GETVL, &vl, sizeof(vl), NULL);
    if (rc != EOK) {
        char msg[64];
        snprintf(msg, sizeof(msg), "devctl errno %d (%s)", rc, strerror(rc));
        fail("DCMD_PCF8563_GETVL", msg);
        return;
    }
    pass("DCMD_PCF8563_GETVL");

    printf("       → %d (%s)\n", vl,
           vl == 0 ? "battery OK" :
           vl == 1 ? "battery LOW — time unreliable, replace battery" :
                     "unexpected value");

    if (vl == 0 || vl == 1)
        pass("GETVL returns 0 or 1");
    else
        fail("GETVL returns 0 or 1", "unexpected value");
}

/* ------------------------------------------------------------------ */

static void test_settime(int fd)
{
    printf("\n[4] DCMD_PCF8563_SETTIME + GETTIME round-trip\n");

    struct tm set_t;
    memset(&set_t, 0, sizeof(set_t));
    set_t.tm_year  = 125;  /* 2025 */
    set_t.tm_mon   = 2;    /* March (0-based) */
    set_t.tm_mday  = 15;
    set_t.tm_hour  = 10;
    set_t.tm_min   = 20;
    set_t.tm_sec   = 30;
    set_t.tm_wday  = 6;    /* Saturday */
    set_t.tm_isdst = -1;

    int rc = devctl(fd, DCMD_PCF8563_SETTIME, &set_t, sizeof(set_t), NULL);
    if (rc != EOK) {
        char msg[64];
        snprintf(msg, sizeof(msg), "devctl errno %d (%s)", rc, strerror(rc));
        fail("DCMD_PCF8563_SETTIME", msg);
        return;
    }
    pass("DCMD_PCF8563_SETTIME");

    usleep(200000);

    struct tm get_t;
    memset(&get_t, 0, sizeof(get_t));
    rc = devctl(fd, DCMD_PCF8563_GETTIME, &get_t, sizeof(get_t), NULL);
    if (rc != EOK) {
        fail("SETTIME→GETTIME round-trip (read back)", strerror(rc));
        return;
    }

    printf("       set → %04d-%02d-%02d %02d:%02d:%02d\n",
           set_t.tm_year + 1900, set_t.tm_mon + 1, set_t.tm_mday,
           set_t.tm_hour, set_t.tm_min, set_t.tm_sec);
    printf("       get → %04d-%02d-%02d %02d:%02d:%02d\n",
           get_t.tm_year + 1900, get_t.tm_mon + 1, get_t.tm_mday,
           get_t.tm_hour, get_t.tm_min, get_t.tm_sec);

    time_t e_set = mktime(&set_t);
    time_t e_get = mktime(&get_t);
    long diff = (long)(e_get - e_set);

    /* Allow up to 2 s clock drift due to I2C + scheduling */
    if (diff >= 0 && diff <= 2)
        pass("SETTIME→GETTIME round-trip values match");
    else
        fail("SETTIME→GETTIME round-trip values match", "time mismatch");
}

/* ------------------------------------------------------------------ */

static void test_write_ascii(void)
{
    printf("\n[5] write() ASCII timestamp\n");

    int fd = open(RTC_DEV, O_WRONLY);
    if (fd < 0) {
        fail("open for write", strerror(errno));
        return;
    }

    const char *ts = "2024-11-05 09:15:00";
    ssize_t n = write(fd, ts, strlen(ts));
    close(fd);

    if (n < 0) {
        fail("write() ASCII timestamp", strerror(errno));
        return;
    }
    pass("write() ASCII timestamp accepted");

    usleep(200000);

    /* Read back and verify */
    fd = open(RTC_DEV, O_RDONLY);
    if (fd < 0) {
        fail("open for read-back after write", strerror(errno));
        return;
    }
    char buf[64];
    ssize_t rn = read(fd, buf, sizeof(buf) - 1);
    close(fd);

    if (rn <= 0) {
        fail("read back after write()", strerror(errno));
        return;
    }
    buf[rn] = '\0';
    if (rn > 0 && buf[rn - 1] == '\n') buf[rn - 1] = '\0';

    printf("       write → \"%s\"\n", ts);
    printf("       read  → \"%s\"\n", buf);

    int Y, Mo, D, h, m, s;
    if (sscanf(buf, "%d-%d-%d %d:%d:%d", &Y, &Mo, &D, &h, &m, &s) != 6) {
        fail("write() round-trip parse", "bad format");
        return;
    }
    int ok = (Y == 2024) && (Mo == 11) && (D == 5) && (h == 9) && (m == 15);
    if (ok) pass("write() ASCII round-trip");
    else    fail("write() ASCII round-trip", "time mismatch after write");
}

/* ------------------------------------------------------------------ */

static void test_monotonic(int fd)
{
    printf("\n[6] monotonicity (time advances)\n");

    struct tm t1, t2;
    memset(&t1, 0, sizeof(t1));
    int rc = devctl(fd, DCMD_PCF8563_GETTIME, &t1, sizeof(t1), NULL);
    if (rc != EOK) {
        fail("monotonicity: read t1", strerror(rc));
        return;
    }

    printf("       waiting 2 s...\n");
    sleep(2);

    memset(&t2, 0, sizeof(t2));
    rc = devctl(fd, DCMD_PCF8563_GETTIME, &t2, sizeof(t2), NULL);
    if (rc != EOK) {
        fail("monotonicity: read t2", strerror(rc));
        return;
    }

    time_t e1   = mktime(&t1);
    time_t e2   = mktime(&t2);
    long   diff = (long)(e2 - e1);

    printf("       t1=%02d:%02d:%02d  t2=%02d:%02d:%02d  Δ=%ld s\n",
           t1.tm_hour, t1.tm_min, t1.tm_sec,
           t2.tm_hour, t2.tm_min, t2.tm_sec, diff);

    if (diff >= 1 && diff <= 4)
        pass("time advances (1–4 s in 2 s window)");
    else
        fail("time advances", "unexpected delta");
}

/* ------------------------------------------------------------------ */

int main(void)
{
    printf("========================================\n");
    printf(" PCF8563 RTC driver test  (%s)\n", RTC_DEV);
    printf("========================================\n");

    int fd = open_dev();
    if (fd < 0) {
        printf("\nIs devnp-pcf8563 running?  Try: devnp-pcf8563 -v\n");
        return 1;
    }

    test_read();
    test_gettime(fd);
    test_getvl(fd);
    test_settime(fd);
    test_write_ascii();
    test_monotonic(fd);

    close(fd);

    printf("\n========================================\n");
    printf(" PASSED: %d   FAILED: %d\n", g_pass, g_fail);
    printf("========================================\n");
    return (g_fail == 0) ? 0 : 1;
}
