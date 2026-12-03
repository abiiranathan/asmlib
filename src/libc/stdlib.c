/*==============================================================================
 * stdlib.c - integer conversions, absolute values, division and PRNGs
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * The portable half of <stdlib.h> that needs no OS: the strto* family with C99
 * base detection and ERANGE saturation, atoi/atol/atoll, abs/labs/llabs,
 * div/ldiv/lldiv, and the rand/random family. Freestanding C11, no libc, no
 * libm; available on every backend.
 *
 *   int                atoi(const char *s);
 *   long               atol(const char *s);
 *   long long          atoll(const char *s);
 *   long               strtol (const char *s, char **end, int base);
 *   unsigned long      strtoul(const char *s, char **end, int base);
 *   long long          strtoll(const char *s, char **end, int base);
 *   unsigned long long strtoull(const char *s, char **end, int base);
 *   int                abs(int);
 *   long               labs(long);
 *   long long          llabs(long long);
 *   div_t              div(int, int);
 *   ldiv_t             ldiv(long, long);
 *   lldiv_t            lldiv(long long, long long);
 *   int                rand(void);
 *   void               srand(unsigned);
 *   int                rand_r(unsigned *);
 *   long               random(void);
 *   void               srandom(unsigned);
 *============================================================================*/

#include <limits.h>
#include <stddef.h>

#include "portable.h"

#define L_EINVAL 22
#define L_ERANGE 34

/*==============================================================================
 * Integer scanning
 *============================================================================*/

static int L_isspace(unsigned char c) {
    return c == ' ' || (c >= 9 && c <= 13);
}

static int L_digit(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A' + 10);
    return 99;
}

/* Parse one integer field. On success *out holds the magnitude (saturated to
 * ULLONG_MAX when it does not fit) and *ovf says whether saturation happened.
 * The function returns the first unconsumed byte; when no digit was found the
 * caller restores endptr to the original nptr. */
static const char *L_parse(const char *nptr, char **endptr, int base,
                           int *neg, unsigned long long *out, int *ovf) {
    const char *s = nptr;
    unsigned long long v = 0;
    int any = 0;
    int negative = 0;
    int overflow = 0;
    int d;

    while (L_isspace((unsigned char)*s)) s++;
    if (*s == '+' || *s == '-') {
        negative = (*s == '-');
        s++;
    }

    if (base == 0 || base == 16) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X') &&
            L_digit((unsigned char)s[2]) < 16) {
            base = 16;
            s += 2;
        } else if (base == 0) {
            base = (s[0] == '0') ? 8 : 10;
        }
    }

    if (base < 2 || base > 36) {
        ASM_LIBC(errno) = L_EINVAL;
        if (endptr != NULL) *endptr = (char *)nptr;
        return nptr;
    }

    while ((d = L_digit((unsigned char)*s)) < base) {
        any = 1;
        if (v > (ULLONG_MAX - (unsigned long long)d) / (unsigned)base) {
            v = ULLONG_MAX;
            overflow = 1;
        } else {
            v = v * (unsigned)base + (unsigned long long)d;
        }
        s++;
    }

    if (!any) {
        if (endptr != NULL) *endptr = (char *)nptr;
        return nptr;
    }

    *neg = negative;
    *out = v;
    *ovf = overflow;
    if (endptr != NULL) *endptr = (char *)s;
    return s;
}

/* Clamp a parsed magnitude to a signed destination of `bits` bits. */
static long long L_signed_result(unsigned long long v, int negative, int ovf,
                                 unsigned long long max_mag, long long max,
                                 long long min) {
    if (ovf || v > max_mag) {
        ASM_LIBC(errno) = L_ERANGE;
        return negative ? min : max;
    }
    if (negative)
        return (long long)(0ULL - v);
    return (long long)v;
}

long ASM_LIBC(strtol)(const char *nptr, char **endptr, int base) {
    unsigned long long v = 0;
    int neg = 0, ovf = 0;
    unsigned long long max_mag;
    long long r;

    if (L_parse(nptr, endptr, base, &neg, &v, &ovf) == nptr)
        return 0;
    max_mag = neg ? (unsigned long long)LONG_MAX + 1ULL
                  : (unsigned long long)LONG_MAX;
    r = L_signed_result(v, neg, ovf, max_mag, (long long)LONG_MAX,
                        (long long)LONG_MIN);
    return (long)r;
}

long long ASM_LIBC(strtoll)(const char *nptr, char **endptr, int base) {
    unsigned long long v = 0;
    int neg = 0, ovf = 0;
    unsigned long long max_mag;
    long long r;

    if (L_parse(nptr, endptr, base, &neg, &v, &ovf) == nptr)
        return 0;
    max_mag = neg ? (unsigned long long)LLONG_MAX + 1ULL
                  : (unsigned long long)LLONG_MAX;
    r = L_signed_result(v, neg, ovf, max_mag, LLONG_MAX, LLONG_MIN);
    return r;
}

unsigned long ASM_LIBC(strtoul)(const char *nptr, char **endptr, int base) {
    unsigned long long v = 0;
    int neg = 0, ovf = 0;

    if (L_parse(nptr, endptr, base, &neg, &v, &ovf) == nptr)
        return 0;
    if (ovf || v > (unsigned long long)ULONG_MAX) {
        ASM_LIBC(errno) = L_ERANGE;
        return (unsigned long)ULONG_MAX;
    }
    if (neg) v = 0ULL - v;
    return (unsigned long)v;
}

unsigned long long ASM_LIBC(strtoull)(const char *nptr, char **endptr, int base) {
    unsigned long long v = 0;
    int neg = 0, ovf = 0;

    if (L_parse(nptr, endptr, base, &neg, &v, &ovf) == nptr)
        return 0;
    if (ovf) {
        ASM_LIBC(errno) = L_ERANGE;
        return ULLONG_MAX;
    }
    if (neg) v = 0ULL - v;
    return v;
}

int ASM_LIBC(atoi)(const char *nptr) {
    return (int)ASM_LIBC(strtol)(nptr, NULL, 10);
}

long ASM_LIBC(atol)(const char *nptr) {
    return ASM_LIBC(strtol)(nptr, NULL, 10);
}

long long ASM_LIBC(atoll)(const char *nptr) {
    return ASM_LIBC(strtoll)(nptr, NULL, 10);
}

/*==============================================================================
 * Absolute values and division
 *============================================================================*/

int ASM_LIBC(abs)(int v) {
    return v < 0 ? -v : v;
}

long ASM_LIBC(labs)(long v) {
    return v < 0 ? -v : v;
}

long long ASM_LIBC(llabs)(long long v) {
    return v < 0 ? -v : v;
}

ASM_LIBC(div_t) ASM_LIBC(div)(int num, int den) {
    ASM_LIBC(div_t) r;
    r.quot = num / den;
    r.rem = num % den;
    return r;
}

ASM_LIBC(ldiv_t) ASM_LIBC(ldiv)(long num, long den) {
    ASM_LIBC(ldiv_t) r;
    r.quot = num / den;
    r.rem = num % den;
    return r;
}

ASM_LIBC(lldiv_t) ASM_LIBC(lldiv)(long long num, long long den) {
    ASM_LIBC(lldiv_t) r;
    r.quot = num / den;
    r.rem = num % den;
    return r;
}

/*==============================================================================
 * Pseudorandom numbers
 *------------------------------------------------------------------------------
 * A 64-bit LCG (the constants are Knuth's MMIX multipliers). The high 31 bits
 * are returned, so rand() lies in [0, RAND_MAX] and consecutive outputs do not
 * repeat the low, short-period bits of a naive LCG. This is not a
 * cryptographic generator.
 *============================================================================*/

#define L_RAND_MAX 0x7fffffff

static unsigned long long L_rand_state = 1;

void ASM_LIBC(srand)(unsigned seed) {
    L_rand_state = (unsigned long long)seed;
}

int ASM_LIBC(rand)(void) {
    L_rand_state = L_rand_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (int)((L_rand_state >> 33) & (unsigned long long)L_RAND_MAX);
}

void ASM_LIBC(srandom)(unsigned seed) {
    ASM_LIBC(srand)(seed);
}

long ASM_LIBC(random)(void) {
    return (long)ASM_LIBC(rand)();
}

int ASM_LIBC(rand_r)(unsigned *seedp) {
    unsigned x;

    if (seedp == NULL) return 0;
    x = *seedp;
    x = x * 1103515245u + 12345u;
    *seedp = x;
    return (int)((x >> 1) & 0x7fffffffu);
}
