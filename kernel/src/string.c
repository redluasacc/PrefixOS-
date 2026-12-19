#include "kernel.h"

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n; s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    while (n--) {
        if (*x != *y) return (int)*x - (int)*y;
        x++; y++;
    }
    return 0;
}

size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    if (!n) return 0;
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strcasecmp(const char *a, const char *b) {
    while (*a && to_lower((uint8_t)*a) == to_lower((uint8_t)*b)) { a++; b++; }
    return to_lower((uint8_t)*a) - to_lower((uint8_t)*b);
}

int strncasecmp(const char *a, const char *b, size_t n) {
    while (n && *a && to_lower((uint8_t)*a) == to_lower((uint8_t)*b)) { a++; b++; n--; }
    if (!n) return 0;
    return to_lower((uint8_t)*a) - to_lower((uint8_t)*b);
}

char *strcpy(char *dst, const char *src) {
    char *d = dst;
    while ((*d++ = *src++)) {}
    return dst;
}

char *strncpy(char *dst, const char *src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = 0;
    return dst;
}

char *strcat(char *dst, const char *src) {
    char *d = dst + strlen(dst);
    while ((*d++ = *src++)) {}
    return dst;
}

char *strchr(const char *s, int c) {
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return c == 0 ? (char *)s : NULL;
}

char *strrchr(const char *s, int c) {
    const char *last = NULL;
    while (*s) {
        if (*s == (char)c) last = s;
        s++;
    }
    if (c == 0) return (char *)s;
    return (char *)last;
}

char *strstr(const char *hay, const char *needle) {
    if (!*needle) return (char *)hay;
    size_t nl = strlen(needle);
    while (*hay) {
        if (strncmp(hay, needle, nl) == 0) return (char *)hay;
        hay++;
    }
    return NULL;
}

int is_digit(int c) { return c >= '0' && c <= '9'; }
int is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
int is_alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int is_alnum(int c) { return is_alpha(c) || is_digit(c); }
int to_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
int to_upper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

long atol(const char *s) {
    while (is_space((uint8_t)*s)) s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    long v = 0;
    while (is_digit((uint8_t)*s)) { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}

int atoi(const char *s) { return (int)atol(s); }

void itoa_dec(long v, char *out) {
    char tmp[24];
    int i = 0, neg = v < 0;
    unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
    if (u == 0) tmp[i++] = '0';
    while (u) { tmp[i++] = (char)('0' + u % 10); u /= 10; }
    if (neg) *out++ = '-';
    while (i) *out++ = tmp[--i];
    *out = 0;
}

void itoa_hex(uint64_t v, char *out) {
    const char *hex = "0123456789abcdef";
    char tmp[20];
    int i = 0;
    if (v == 0) tmp[i++] = '0';
    while (v) { tmp[i++] = hex[v & 0xF]; v >>= 4; }
    *out++ = '0'; *out++ = 'x';
    while (i) *out++ = tmp[--i];
    *out = 0;
}


typedef struct {
    char *buf;
    size_t size;
    size_t pos;
} out_t;

static void out_ch(out_t *o, char c) {
    if (o->size && o->pos + 1 < o->size) o->buf[o->pos] = c;
    o->pos++;
}

static void out_str(out_t *o, const char *s, int width, int left, char pad) {
    int len = (int)strlen(s);
    if (!left) { int padn = width > len ? width - len : 0; while (padn-- > 0) out_ch(o, pad); }
    while (*s) out_ch(o, *s++);
    if (left) { int padn = width > len ? width - len : 0; while (padn-- > 0) out_ch(o, ' '); }
}

static void out_num(out_t *o, unsigned long long v, int base, int upper,
                    int neg, int width, int zero, int left, int plus) {
    char tmp[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = digits[v % (unsigned)base]; v /= (unsigned)base; }
    int total = n + (neg ? 1 : 0) + (plus && !neg ? 1 : 0);
    char pad = zero && !left ? '0' : ' ';
    int padn = width > total ? width - total : 0;
    if (!left && pad == ' ') while (padn-- > 0) out_ch(o, ' ');
    if (neg) out_ch(o, '-');
    else if (plus) out_ch(o, '+');
    if (!left && zero) while (padn-- > 0) out_ch(o, '0');
    while (n) out_ch(o, tmp[--n]);
    if (left) while (padn-- > 0) out_ch(o, ' ');
}

int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    out_t o = { buf, size, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { out_ch(&o, *fmt); continue; }
        fmt++;
        int left = 0, zero = 0, plus = 0;
        for (;;) {
            if (*fmt == '-') { left = 1; fmt++; }
            else if (*fmt == '0') { zero = 1; fmt++; }
            else if (*fmt == '+') { plus = 1; fmt++; }
            else if (*fmt == ' ' || *fmt == '#') { fmt++; }
            else break;
        }
        int width = 0;
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; if (width < 0) { left = 1; width = -width; } }
        else while (is_digit((uint8_t)*fmt)) { width = width * 10 + (*fmt - '0'); fmt++; }
        int lng = 0;
        while (*fmt == 'l' || *fmt == 'z' || *fmt == 'h' || *fmt == 'j' || *fmt == 't') {
            if (*fmt == 'l') lng += 2;
            fmt++;
        }
        char spec = *fmt;
        if (!spec) break;
        if (spec == '%') { out_ch(&o, '%'); continue; }
        if (spec == 'c') {
            char s[2] = { (char)va_arg(ap, int), 0 };
            out_str(&o, s, width, left, ' ');
        } else if (spec == 's') {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            out_str(&o, s, width, left, ' ');
        } else if (spec == 'd' || spec == 'i') {
            long long v = lng >= 2 ? va_arg(ap, long long) : (long long)va_arg(ap, int);
            int neg = v < 0;
            unsigned long long u = neg ? (unsigned long long)(-(v + 1)) + 1 : (unsigned long long)v;
            out_num(&o, u, 10, 0, neg, width, zero, left, plus);
        } else if (spec == 'u' || spec == 'x' || spec == 'X' || spec == 'o' || spec == 'p') {
            unsigned long long u;
            if (spec == 'p') { u = (uint64_t)(uintptr_t)va_arg(ap, void *); zero = 0; }
            else u = lng >= 2 ? va_arg(ap, unsigned long long) : (unsigned long long)va_arg(ap, unsigned int);
            int base = (spec == 'o') ? 8 : ((spec == 'x' || spec == 'X' || spec == 'p') ? 16 : 10);
            out_num(&o, u, base, spec == 'X', 0, width, zero, left, 0);
        } else {
            out_ch(&o, '%'); out_ch(&o, spec);
        }
    }
    if (o.size) o.buf[o.pos < o.size ? o.pos : o.size - 1] = 0;
    return (int)o.pos;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int sprintf(char *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, 0x7FFFFFFF, fmt, ap);
    va_end(ap);
    return n;
}
