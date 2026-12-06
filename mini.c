/* Minimal libc subset so the VSH plugin does not pull in newlib. */
#include <stdarg.h>
#include <stddef.h>

void *memcpy(void *d, const void *s, size_t n)
{
    char *dp = d;
    const char *sp = s;
    while (n--) *dp++ = *sp++;
    return d;
}

void *memset(void *d, int c, size_t n)
{
    char *dp = d;
    while (n--) *dp++ = (char)c;
    return d;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p) p++;
    return p - s;
}

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    }
    return 0;
}

int strcasecmp(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) { a++; b++; }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (lower(*a) != lower(*b) || !*a) return lower((unsigned char)*a) - lower((unsigned char)*b);
    }
    return 0;
}

char *strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++));
    return r;
}

char *strcat(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
    return d;
}

char *strchr(const char *s, int c)
{
    for (; *s; s++) if (*s == (char)c) return (char *)s;
    return c ? 0 : (char *)s;
}

char *strrchr(const char *s, int c)
{
    const char *r = 0;
    for (; *s; s++) if (*s == (char)c) r = s;
    return c ? (char *)r : (char *)s;
}

char *strstr(const char *h, const char *n)
{
    size_t ln = strlen(n);
    for (; *h; h++) if (strncmp(h, n, ln) == 0) return (char *)h;
    return ln ? 0 : (char *)h;
}

int vsnprintf(char *out, size_t size, const char *fmt, va_list ap)
{
    size_t pos = 0;
#define PUT(ch) do { if (pos + 1 < size) out[pos] = (ch); pos++; } while (0)
    while (*fmt) {
        if (*fmt != '%') { PUT(*fmt++); continue; }
        fmt++;
        int zero = 0, width = 0;
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        char spec = *fmt ? *fmt++ : 0;
        char tmp[16];
        int len = 0, neg = 0;
        const char *str = tmp;
        unsigned v;
        switch (spec) {
        case 's':
            str = va_arg(ap, const char *);
            if (!str) str = "(null)";
            len = (int)strlen(str);
            break;
        case 'd': {
            int iv = va_arg(ap, int);
            if (iv < 0) { neg = 1; v = (unsigned)(-iv); } else v = (unsigned)iv;
            goto dec;
        }
        case 'u':
            v = va_arg(ap, unsigned);
        dec:
            do { tmp[15 - len++] = (char)('0' + v % 10); v /= 10; } while (v);
            str = tmp + 16 - len;
            break;
        case 'X':
            v = va_arg(ap, unsigned);
            do { tmp[15 - len++] = "0123456789ABCDEF"[v & 15]; v >>= 4; } while (v);
            str = tmp + 16 - len;
            break;
        case '%':
            tmp[0] = '%';
            len = 1;
            break;
        default:
            continue;
        }
        int total = len + neg;
        if (neg && zero) PUT('-');
        while (total < width) { PUT(zero ? '0' : ' '); total++; }
        if (neg && !zero) PUT('-');
        for (int i = 0; i < len; i++) PUT(str[i]);
    }
    if (size) out[pos < size ? pos : size - 1] = 0;
#undef PUT
    return (int)pos;
}

int snprintf(char *out, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(out, size, fmt, ap);
    va_end(ap);
    return r;
}
