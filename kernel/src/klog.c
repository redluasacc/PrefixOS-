#include "kernel.h"


#define KLOG_CAP 32768
static char klog_buf[KLOG_CAP];
static size_t klog_len;

static const char *level_color(const char *level) {
    if (strcmp(level, "WARN") == 0) return "\033[1;33m";
    if (strcmp(level, "ERR") == 0) return "\033[1;31m";
    if (strcmp(level, "OK") == 0) return "\033[1;32m";
    return "\033[1;36m";
}

void klog(const char *level, const char *fmt, ...) {
    char msg[640];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    char line[700];
    int n = snprintf(line, sizeof(line), "[%s] %s\n", level, msg);
    if (n < 0) return;
    if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;

    if (klog_len + (size_t)n < KLOG_CAP) {
        memcpy(klog_buf + klog_len, line, (size_t)n);
        klog_len += (size_t)n;
        klog_buf[klog_len] = 0;
    }

    term_printf("%s[%s]\033[0m %s\n", level_color(level), level, msg);
}

void klog_clear(void) {
    klog_len = 0;
    klog_buf[0] = 0;
}

void klog_dump(void) {
    if (!klog_len) {
        term_printf("dmesg: boot log is empty\n");
        return;
    }
    term_write(klog_buf);
}
