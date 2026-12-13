#include "kestrel.h"

void *memset(void *s, int c, size_t n)
{
    uint8_t *p = s;
    while (n--) *p++ = (uint8_t)c;
    return s;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    void *r = dst;
    __asm__ volatile("rep movsb" : "+D"(dst), "+S"(src), "+c"(n) :: "memory");
    return r;
}

void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    if (d == s || n == 0) return dst;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *p = a, *q = b;
    while (n--) {
        if (*p != *q) return (int)*p - (int)*q;
        p++;
        q++;
    }
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    while (n && *a && *a == *b) { a++; b++; n--; }
    if (n == 0) return 0;
    return (unsigned char)*a - (unsigned char)*b;
}

char *strcpy(char *dst, const char *src)
{
    char *d = dst;
    while ((*d++ = *src++));
    return dst;
}

char *strncpy(char *dst, const char *src, size_t n)
{
    size_t i;
    for (i = 0; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = 0;
    return dst;
}

char *strchr(const char *s, int c)
{
    while (*s) {
        if (*s == (char)c) return (char *)s;
        s++;
    }
    return c == 0 ? (char *)s : 0;
}

void itoa_dec(int64_t v, char *buf, int bufsz)
{
    if (bufsz <= 0) return;
    if (v < 0) {
        if (bufsz < 3) { buf[0] = 0; return; }
        buf[0] = '-';
        utoa_dec((uint64_t)(-v), buf + 1, bufsz - 1);
        return;
    }
    utoa_dec((uint64_t)v, buf, bufsz);
}

void utoa_dec(uint64_t v, char *buf, int bufsz)
{
    char tmp[32];
    int i = 0;
    if (bufsz <= 0) return;
    if (v == 0) tmp[i++] = '0';
    while (v && i < 31) {
        tmp[i++] = '0' + (v % 10);
        v /= 10;
    }
    if (i >= bufsz) i = bufsz - 1;
    for (int j = 0; j < i; j++) buf[j] = tmp[i - 1 - j];
    buf[i] = 0;
}

void utoa_hex(uint64_t v, char *buf, int bufsz, int width, int upper)
{
    const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[32];
    int i = 0;
    if (bufsz <= 0) return;
    if (v == 0) tmp[i++] = '0';
    while (v && i < 31) {
        tmp[i++] = dig[v & 0xF];
        v >>= 4;
    }
    while (i < width && i < 31) tmp[i++] = '0';
    if (i >= bufsz) i = bufsz - 1;
    for (int j = 0; j < i; j++) buf[j] = tmp[i - 1 - j];
    buf[i] = 0;
}

int atoi_range(const char *s, const char **end)
{
    int sign = 1;
    int v = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    if (end) *end = s;
    return sign * v;
}

void kstrlcpy(char *d, const char *s, size_t n) { size_t i = 0; if (!n) return; for (; s[i] && i + 1 < n; i++) d[i] = s[i]; d[i] = 0; }
void kstrcat(char *d, const char *s, size_t n) { size_t l = strlen(d); if (l < n) kstrlcpy(d + l, s, n - l); }
void kcatu(char *d, uint64_t v, size_t n) { char b[24]; utoa_dec(v, b, 24); kstrcat(d, b, n); }
void memcpy32(uint32_t *d, const uint32_t *s, size_t n)
{
    __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(n) :: "memory");
}

