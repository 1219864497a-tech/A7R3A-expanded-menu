/*
 * Optional freestanding Win32 shim for running test_shoot_assist_core.c in
 * environments where libc / compiler-rt sub-builds are unavailable.
 * Define SA_HOST_WIN32_SHIM to enable; normal hosts just compile the test as-is.
 */
#ifndef SA_HOST_WIN32_SHIM_H
#define SA_HOST_WIN32_SHIM_H

#ifdef SA_HOST_WIN32_SHIM

typedef unsigned long DWORD;
typedef void *HANDLE;
extern __attribute__((dllimport)) HANDLE GetStdHandle(DWORD nStdHandle);
extern __attribute__((dllimport)) int WriteFile(HANDLE h, const void *buf,
                                                DWORD n, DWORD *written, void *ov);
extern __attribute__((dllimport)) void ExitProcess(DWORD code);

void *memset(void *dst, int c, unsigned long n)
{
    unsigned char *p = (unsigned char *)dst;
    while (n--)
        *p++ = (unsigned char)c;
    return dst;
}

void *memcpy(void *dst, const void *src, unsigned long n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}

int memcmp(const void *a, const void *b, unsigned long n)
{
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    while (n--) {
        if (*x != *y)
            return (int)*x - (int)*y;
        x++; y++;
    }
    return 0;
}

int strlen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

char *strstr(const char *hay, const char *needle)
{
    for (; *hay; hay++) {
        const char *a = hay, *b = needle;
        while (*b && *a == *b) { a++; b++; }
        if (!*b)
            return (char *)hay;
    }
    return 0;
}

static int tprintf(const char *fmt, ...)
{
    char buf[512];
    int pos = 0;
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    while (*fmt && pos < 490) {
        if (*fmt != '%') {
            buf[pos++] = *fmt++;
            continue;
        }
        fmt++;
        if (*fmt == 's') {
            const char *s = __builtin_va_arg(ap, const char *);
            if (!s) s = "(null)";
            while (*s && pos < 505) buf[pos++] = *s++;
        } else if (*fmt == 'd' || *fmt == 'u') {
            unsigned v = (*fmt == 'd') ? (unsigned)__builtin_va_arg(ap, int)
                                       : __builtin_va_arg(ap, unsigned);
            char tmp[12];
            int n = 0, i;
            if (*fmt == 'd' && (int)v < 0) {
                buf[pos++] = '-';
                v = (unsigned)(-(int)v);
            }
            do { tmp[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < 11);
            for (i = n - 1; i >= 0 && pos < 505; i--)
                buf[pos++] = tmp[i];
        } else if (*fmt == '%') {
            buf[pos++] = '%';
        }
        if (*fmt) fmt++;
    }
    __builtin_va_end(ap);
    {
        HANDLE h = GetStdHandle((DWORD)-11);
        DWORD w = 0;
        WriteFile(h, buf, (DWORD)pos, &w, 0);
    }
    return pos;
}

#define printf(...) tprintf(__VA_ARGS__)

int main(void);
void __main(void) {}

__attribute__((used)) void mainCRTStartup(void)
{
    ExitProcess((DWORD)(main() != 0));
}

#endif /* SA_HOST_WIN32_SHIM */
#endif /* SA_HOST_WIN32_SHIM_H */
