/* Lets a program linked on a new Linux run on older ones (glibc 2.34 and later: Ubuntu 22.04, Debian 12, Fedora 35...).
 * A few functions got new versions in glibc 2.35, 2.38 and 2.43, with the same behaviour for what is needed here. The linker sends
 * calls of them (-Wl,--wrap=, see CMakeLists.txt) to these, which use the old versions. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#if defined(__x86_64__)
#define OLD "GLIBC_2.2.5"
#elif defined(__aarch64__)
#define OLD "GLIBC_2.17"
#else
#error "which was the first glibc of this processor?"
#endif

#define MATHS(type, name, parameters, arguments) \
    type old_##name parameters; \
    __asm__(".symver old_" #name "," #name "@" OLD); \
    type __wrap_##name parameters { return old_##name arguments; }
MATHS(double, fmod, (double x, double y), (x, y))
MATHS(float, fmodf, (float x, float y), (x, y))
MATHS(float, acosf, (float x), (x))
MATHS(float, asinf, (float x), (x))
MATHS(float, atan2f, (float y, float x), (y, x))
MATHS(float, log10f, (float x), (x))
MATHS(float, sqrtf, (float x), (x))
MATHS(double, hypot, (double x, double y), (x, y))
MATHS(float, hypotf, (float x, float y), (x, y))

/* compiled as C11 without _GNU_SOURCE, these names mean the old functions */
long __wrap___isoc23_strtol(const char *s, char **end, int base) { return strtol(s, end, base); }
unsigned long __wrap___isoc23_strtoul(const char *s, char **end, int base) { return strtoul(s, end, base); }
long long __wrap___isoc23_strtoll(const char *s, char **end, int base) { return strtoll(s, end, base); }
unsigned long long __wrap___isoc23_strtoull(const char *s, char **end, int base) { return strtoull(s, end, base); }
int __wrap___isoc23_vsscanf(const char *s, const char *format, va_list a) { return vsscanf(s, format, a); }
int __wrap___isoc23_sscanf(const char *s, const char *format, ...) {
    va_list a;
    va_start(a, format);
    int n = vsscanf(s, format, a);
    va_end(a);
    return n;
}
int __wrap___isoc23_fscanf(FILE *f, const char *format, ...) {
    va_list a;
    va_start(a, format);
    int n = vfscanf(f, format, a);
    va_end(a);
    return n;
}
