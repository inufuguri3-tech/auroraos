/* AuroraOS kernel - freestanding string and formatting helpers */
#include "kernel.h"

void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *dp = d; const uint8_t *sp = s;
    while (n--) *dp++ = *sp++;
    return d;
}

void *memset(void *d, int c, size_t n) {
    uint8_t *dp = d;
    while (n--) *dp++ = (uint8_t)c;
    return d;
}

void *memmove(void *d, const void *s, size_t n) {
    uint8_t *dp = d; const uint8_t *sp = s;
    if (dp < sp) { while (n--) *dp++ = *sp++; }
    else { dp += n; sp += n; while (n--) *--dp = *--sp; }
    return d;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}

size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

/* Minimal vsnprintf: %s %c %d %u %x %lu %ld %lx %llu %llx %p %% with optional '-', '0' and width */
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    size_t o = 0;
#define PUT(ch) do { if (o + 1 < size) buf[o] = (ch); o++; } while (0)
    for (; *fmt; fmt++) {
        if (*fmt != '%') { PUT(*fmt); continue; }
        fmt++;
        char pad = ' '; int width = 0, lng = 0; bool left = false;
        if (*fmt == '-') { left = true; fmt++; }
        if (*fmt == '0') { pad = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l') { lng++; fmt++; }
        char tmp[24]; int tl = 0; const char *str = 0;
        switch (*fmt) {
        case 's': str = va_arg(ap, const char *); if (!str) str = "(null)"; break;
        case 'c': tmp[tl++] = (char)va_arg(ap, int); break;
        case 'd': case 'i': {
            int64_t v = lng ? va_arg(ap, int64_t) : va_arg(ap, int);
            bool neg = v < 0; uint64_t u = neg ? (uint64_t)(-v) : (uint64_t)v;
            do { tmp[tl++] = '0' + u % 10; u /= 10; } while (u);
            if (neg) tmp[tl++] = '-';
            break; }
        case 'u': case 'x': case 'p': {
            uint64_t u = (*fmt == 'p' || lng) ? va_arg(ap, uint64_t) : va_arg(ap, unsigned);
            unsigned base = *fmt == 'u' ? 10 : 16;
            do { tmp[tl++] = "0123456789abcdef"[u % base]; u /= base; } while (u);
            break; }
        case '%': tmp[tl++] = '%'; break;
        default: tmp[tl++] = '?'; break;
        }
        if (str) {
            int l = (int)strlen(str);
            if (!left) for (int i = l; i < width; i++) PUT(' ');
            while (*str) PUT(*str++);
            if (left) for (int i = l; i < width; i++) PUT(' ');
        } else {
            int l = tl;
            if (!left) for (int i = tl; i < width; i++) PUT(pad);
            while (tl) PUT(tmp[--tl]);
            if (left) for (int i = l; i < width; i++) PUT(' ');
        }
    }
    if (size) buf[o < size ? o : size - 1] = 0;
#undef PUT
    return (int)o;
}

int snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    }
    return 0;
}

const char *strstr(const char *h, const char *n) {
    size_t l = strlen(n);
    if (!l) return h;
    for (; *h; h++) if (!strncmp(h, n, l)) return h;
    return 0;
}

static char lowc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

const char *stristr(const char *h, const char *n) {
    size_t l = strlen(n);
    if (!l) return h;
    for (; *h; h++) {
        size_t i = 0;
        while (i < l && h[i] && lowc(h[i]) == lowc(n[i])) i++;
        if (i == l) return h;
    }
    return 0;
}

void strlcpy(char *d, const char *s, size_t n) {
    if (!n) return;
    size_t i = 0;
    for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
