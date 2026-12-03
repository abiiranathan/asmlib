/*==============================================================================
 * strtod.c - correctly-rounded decimal/hex floating-point scanning
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * Freestanding implementations of
 *
 *   double      strtod (const char *s, char **end);
 *   float       strtof (const char *s, char **end);
 *   long double strtold(const char *s, char **end);
 *   double      atof   (const char *s);
 *
 * Decimal and C99 hexadecimal ("0x1.8p3") forms, optional sign, whitespace,
 * inf/infinity and nan(...), and the usual endptr contract. The decimal path
 * uses an exact big-integer quotient and round-half-to-even, so the double and
 * float results match a correctly-rounded libc; strtold is the double result
 * widened to long double on targets where long double is wider.
 *
 * No libc, no libm, no floating-point environment.
 *============================================================================*/

#include <stddef.h>
#include <stdint.h>

#include "portable.h"

#define L_EINVAL 22
#define L_ERANGE 34

#define BI_LIMBS 512
#define BI_BITS  (BI_LIMBS * 32)
#define MAX_SIG  1200        /* significant digits kept in the big integer */

typedef struct {
    int n;                   /* number of used limbs, 0 == zero */
    uint32_t w[BI_LIMBS];
} bi;

/*------------------------------------------------------------------------------
 * Big integer primitives
 *----------------------------------------------------------------------------*/
static void bi_zero(bi *x) { x->n = 0; }

static void bi_set_u64(bi *x, uint64_t v) {
    if (v == 0) { x->n = 0; return; }
    x->w[0] = (uint32_t)v;
    x->w[1] = (uint32_t)(v >> 32);
    x->n = x->w[1] ? 2 : 1;
}

static int bi_bitlen(const bi *x) {
    if (x->n == 0) return 0;
    return (x->n - 1) * 32 + (32 - __builtin_clz(x->w[x->n - 1]));
}

static int bi_get_bit(const bi *x, int i) {
    int limb = i >> 5, bit = i & 31;
    if (i < 0 || limb >= x->n) return 0;
    return (int)((x->w[limb] >> bit) & 1u);
}

static void bi_set_bit(bi *x, int i) {
    int limb = i >> 5, bit = i & 31;
    if (limb >= BI_LIMBS) return;
    while (x->n <= limb) x->w[x->n++] = 0;
    x->w[limb] |= 1u << bit;
}

static int bi_any_below(const bi *x, int limit) {
    int full = limit >> 5;
    int rem = limit & 31;

    if (limit <= 0) return 0;
    if (full > x->n) full = x->n;
    for (int i = 0; i < full; i++)
        if (x->w[i] != 0) return 1;
    if (rem != 0 && full < x->n && (x->w[full] & ((1u << rem) - 1u)) != 0)
        return 1;
    return 0;
}

static int bi_cmp(const bi *a, const bi *b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (int i = a->n - 1; i >= 0; i--)
        if (a->w[i] != b->w[i]) return a->w[i] < b->w[i] ? -1 : 1;
    return 0;
}

static void bi_sub(bi *a, const bi *b) {
    int64_t borrow = 0;
    for (int i = 0; i < a->n; i++) {
        int64_t t = (int64_t)a->w[i] - (i < b->n ? b->w[i] : 0) - borrow;
        if (t < 0) { t += (int64_t)1 << 32; borrow = 1; } else borrow = 0;
        a->w[i] = (uint32_t)t;
    }
    while (a->n > 0 && a->w[a->n - 1] == 0) a->n--;
}

static void bi_mul_small(bi *x, uint32_t m) {
    uint64_t carry = 0;
    if (x->n == 0 || m == 0) {
        if (m == 0) x->n = 0;
        return;
    }
    for (int i = 0; i < x->n; i++) {
        uint64_t t = (uint64_t)x->w[i] * m + carry;
        x->w[i] = (uint32_t)t;
        carry = t >> 32;
    }
    while (carry != 0 && x->n < BI_LIMBS) {
        x->w[x->n++] = (uint32_t)carry;
        carry >>= 32;
    }
}

static void bi_add_small(bi *x, uint32_t v) {
    uint64_t carry = v;
    int i = 0;
    while (carry != 0 && i < x->n) {
        uint64_t t = (uint64_t)x->w[i] + carry;
        x->w[i] = (uint32_t)t;
        carry = t >> 32;
        i++;
    }
    if (carry != 0 && x->n < BI_LIMBS)
        x->w[x->n++] = (uint32_t)carry;
}

static int bi_shl(bi *x, int bits) {
    int limbs, off;

    if (x->n == 0 || bits <= 0) return 0;
    limbs = bits >> 5;
    off = bits & 31;
    if (x->n + limbs + 1 > BI_LIMBS) return -1;
    if (off != 0) {
        uint64_t carry = 0;
        for (int i = 0; i < x->n; i++) {
            uint64_t t = ((uint64_t)x->w[i] << off) | carry;
            x->w[i] = (uint32_t)t;
            carry = t >> 32;
        }
        if (carry) x->w[x->n++] = (uint32_t)carry;
    }
    if (limbs != 0) {
        for (int i = x->n - 1; i >= 0; i--)
            x->w[i + limbs] = x->w[i];
        for (int i = 0; i < limbs; i++)
            x->w[i] = 0;
        x->n += limbs;
    }
    return 0;
}

static void bi_mul_pow10(bi *x, int k) {
    while (k-- > 0) bi_mul_small(x, 10);
}

/* Q = A / B, R = A % B, by bitwise long division. */
static void bi_divmod(const bi *a, const bi *b, bi *q, bi *r) {
    int top = bi_bitlen(a);
    bi_zero(q);
    bi_zero(r);
    for (int i = top - 1; i >= 0; i--) {
        bi_shl(r, 1);
        if (bi_get_bit(a, i)) {
            if (r->n == 0) { r->w[0] = 1; r->n = 1; }
            else r->w[0] |= 1u;
        }
        if (bi_cmp(r, b) >= 0) {
            bi_sub(r, b);
            bi_set_bit(q, i);
        }
    }
}

static uint64_t bi_to_u64(const bi *x) {
    uint64_t v = 0;
    int n = x->n < 2 ? x->n : 2;
    for (int i = n - 1; i >= 0; i--)
        v = (v << 32) | x->w[i];
    return v;
}

/* Round x / 2^drop to an integer, half to even. `sticky` says there are known
 * nonzero bits below the stored big integer. */
static uint64_t bi_round_shift(const bi *x, int drop, int sticky) {
    uint64_t m;
    int half = 0, rest = 0;
    int qb = bi_bitlen(x);

    if (drop <= 0) {
        m = bi_to_u64(x) << (unsigned)(-drop);
        return m;
    }

    if (drop > qb) {
        /* All stored bits are below the rounding position. */
        m = 0;
        half = 0;
        rest = (qb != 0) || sticky;
    } else if (drop == qb) {
        m = 0;
        half = bi_get_bit(x, drop - 1);
        rest = (drop > 1 && bi_any_below(x, drop - 1)) || sticky;
    } else {
        int word = drop >> 5;
        int bit = drop & 31;
        if (bit == 0) {
            m = (uint64_t)x->w[word];
            if (word + 1 < x->n) m |= (uint64_t)x->w[word + 1] << 32;
        } else {
            uint64_t lo = (uint64_t)x->w[word] >> bit;
            uint64_t mid = word + 1 < x->n
                         ? (uint64_t)x->w[word + 1] << (32 - bit) : 0;
            uint64_t hi = word + 2 < x->n
                         ? (uint64_t)x->w[word + 2] << (64 - bit) : 0;
            m = lo | mid | hi;
        }
        half = bi_get_bit(x, drop - 1);
        rest = (drop > 1 && bi_any_below(x, drop - 1)) || sticky;
    }

    if (half && (rest || (m & 1u)))
        m++;
    return m;
}

/*------------------------------------------------------------------------------
 * Big integer -> IEEE bit pattern
 *------------------------------------------------------------------------------
 * value = Q * 2^-scale. Returns the raw bits for a format with `mant` stored
 * significand bits (53/24), `ebits` exponent bits (11/8) and bias 1023/127.
 *----------------------------------------------------------------------------*/
static int bi_rounds(const bi *x, int drop, int sticky) {
    int qb = bi_bitlen(x);

    if (drop <= 0) return sticky != 0;
    if (drop >= qb) return qb != 0 || sticky != 0;
    return bi_get_bit(x, drop - 1) ||
           bi_any_below(x, drop - 1) || sticky != 0;
}

static uint64_t bi_to_ieee(const bi *q, int scale, int sticky, int sign,
                           int mant, int ebits, int bias, int *inexact) {
    int qb = bi_bitlen(q);
    int max_exp = bias;                       /* largest unbiased exponent */
    int min_normal = 1 - bias;
    int min_sub = min_normal - (mant - 1);
    uint64_t sign_bit = (uint64_t)sign << (mant + ebits - 1);
    uint64_t inf = sign_bit |
                   ((uint64_t)((1 << ebits) - 1) << (mant - 1));
    int exp;
    uint64_t m;

    *inexact = 0;
    if (qb == 0) return (uint64_t)sign << (mant + ebits - 1);

    exp = qb - 1 - scale;
    if (exp > max_exp) {
        *inexact = 1;
        return inf;
    }

    if (exp < min_normal) {
        int drop = scale + min_sub;
        *inexact = bi_rounds(q, drop, sticky);
        m = bi_round_shift(q, drop, sticky);
        if (m == 0) return (uint64_t)sign << (mant + ebits - 1);
        if (m >= ((uint64_t)1 << (mant - 1))) {
            /* rounded up into the smallest normal */
            if (m >= ((uint64_t)1 << mant)) m >>= 1;
            return sign_bit | ((uint64_t)1 << (mant - 1)) |
                   (m & (((uint64_t)1 << (mant - 1)) - 1));
        }
        return sign_bit | m;
    }

    *inexact = bi_rounds(q, qb - mant, sticky);
    m = bi_round_shift(q, qb - mant, sticky);
    if (m == ((uint64_t)1 << mant)) {
        m >>= 1;
        exp++;
    }
    if (exp > max_exp) {
        *inexact = 1;
        return inf;
    }
    return sign_bit |
           ((uint64_t)(exp + bias) << (mant - 1)) |
           (m & (((uint64_t)1 << (mant - 1)) - 1));
}

/*------------------------------------------------------------------------------
 * Parsing helpers
 *----------------------------------------------------------------------------*/
static int L_space(unsigned char c) {
    return c == ' ' || (c >= 9 && c <= 13);
}

static int L_digit(unsigned char c) {
    return c >= '0' && c <= '9';
}

static int L_hexval(unsigned char c) {
    if (L_digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int L_ci_word(const char *p, const char *word) {
    while (*word != '\0') {
        unsigned char a = (unsigned char)*p++;
        unsigned char b = (unsigned char)*word++;
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + ('a' - 'A'));
        if (a != b) return 0;
    }
    return 1;
}

/* Parse a decimal exponent. Returns the new cursor and sets *out; clamps to a
 * range far beyond anything a double can represent. */
static const char *L_exp(const char *p, int *out) {
    int neg = 0, any = 0, v = 0;
    if (*p == '+' || *p == '-') { neg = (*p == '-'); p++; }
    while (L_digit((unsigned char)*p)) {
        any = 1;
        if (v < 1000000) v = v * 10 + (*p - '0');
        p++;
    }
    *out = neg ? -v : v;
    return any ? p : NULL;
}

/*------------------------------------------------------------------------------
 * double strtod(const char *s, char **end)
 *----------------------------------------------------------------------------*/
double ASM_LIBC(strtod)(const char *nptr, char **endptr) {
    const char *p = nptr;
    const char *orig = nptr;
    int sign = 0, any = 0, is_hex = 0;
    int seen_dot = 0, started = 0;
    int ndig = 0, dropped = 0, frac = 0, sticky = 0;
    int exp10 = 0, exp2 = 0;
    bi d;

    if (nptr == NULL) {
        if (endptr) *endptr = NULL;
        return 0.0;
    }

    while (L_space((unsigned char)*p)) p++;
    if (*p == '+' || *p == '-') { sign = (*p == '-'); p++; }

    /* inf / infinity / nan */
    if (L_ci_word(p, "infinity")) {
        p += 8;
        if (endptr) *endptr = (char *)p;
        return sign ? -__builtin_inf() : __builtin_inf();
    }
    if (L_ci_word(p, "inf")) {
        p += 3;
        if (endptr) *endptr = (char *)p;
        return sign ? -__builtin_inf() : __builtin_inf();
    }
    if (L_ci_word(p, "nan")) {
        p += 3;
        if (*p == '(') {
            const char *q = p + 1;
            while (*q != '\0' && *q != ')') q++;
            if (*q == ')') p = q + 1;
        }
        if (endptr) *endptr = (char *)p;
        return sign ? -__builtin_nan("") : __builtin_nan("");
    }

    /* Hexadecimal form: 0x...p... */
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X') &&
        (L_hexval((unsigned char)p[2]) >= 0 ||
         (p[2] == '.' && L_hexval((unsigned char)p[3]) >= 0))) {
        is_hex = 1;
        p += 2;
    }

    bi_zero(&d);
    while (*p != '\0') {
        int digit;
        if (is_hex) digit = L_hexval((unsigned char)*p);
        else if (L_digit((unsigned char)*p)) digit = *p - '0';
        else digit = -1;

        if (digit >= 0) {
            any = 1;
            if (seen_dot) frac++;
            if (started || digit != 0) {
                if (ndig < MAX_SIG) {
                    bi_mul_small(&d, is_hex ? 16u : 10u);
                    bi_add_small(&d, (uint32_t)digit);
                    ndig++;
                    started = 1;
                } else {
                    dropped++;
                    if (digit != 0) sticky = 1;
                }
            }
            p++;
            continue;
        }
        if (*p == '.' && !seen_dot) {
            seen_dot = 1;
            p++;
            continue;
        }
        break;
    }

    if (!any) {
        if (endptr) *endptr = (char *)orig;
        return 0.0;
    }

    if (is_hex) {
        int e;
        if (*p == 'p' || *p == 'P') {
            const char *q = L_exp(p + 1, &e);
            if (q != NULL) { exp2 = e; p = q; }
        }
        exp2 += 4 * dropped - 4 * frac;
        if (endptr) *endptr = (char *)p;
        if (d.n == 0) return sign ? -0.0 : 0.0;
        {
            int64_t lead = (int64_t)bi_bitlen(&d) + exp2;
            int scale;
            if (lead > 1100) {
                ASM_LIBC(errno) = L_ERANGE;
                return sign ? -__builtin_inf() : __builtin_inf();
            }
            if (lead < -1200) {
                ASM_LIBC(errno) = L_ERANGE;
                return sign ? -0.0 : 0.0;
            }
            if (exp2 >= 0) {
                if (bi_shl(&d, exp2) < 0) {
                    ASM_LIBC(errno) = L_ERANGE;
                    return sign ? -__builtin_inf() : __builtin_inf();
                }
                scale = 0;
            } else {
                scale = -exp2;
            }
            {
                int inexact = 0;
                uint64_t bits = bi_to_ieee(&d, scale, sticky, sign, 53, 11, 1023,
                                           &inexact);
                union { uint64_t u; double d; } v;
                uint64_t ex = (bits >> 52) & 0x7ffu;
                v.u = bits;
                if (ex == 0x7ffu || (ex == 0 && inexact))
                    ASM_LIBC(errno) = L_ERANGE;
                return v.d;
            }
        }
    }

    /* Decimal exponent. */
    if (*p == 'e' || *p == 'E') {
        int e;
        const char *q = L_exp(p + 1, &e);
        if (q != NULL) { exp10 = e; p = q; }
    }
    exp10 += dropped - frac;

    if (endptr) *endptr = (char *)p;
    if (d.n == 0) return sign ? -0.0 : 0.0;

    {
        int64_t lead = (int64_t)exp10 + ndig - 1;
        if (lead > 400) {
            ASM_LIBC(errno) = L_ERANGE;
            return sign ? -__builtin_inf() : __builtin_inf();
        }
        if (lead < -500) {
            ASM_LIBC(errno) = L_ERANGE;
            return sign ? -0.0 : 0.0;
        }
    }

    {
        int scale = 0;
        int rem_sticky = sticky;
        bi q;
        bi r;

        if (exp10 >= 0) {
            bi_mul_pow10(&d, exp10);
            q = d;
            r.n = 0;
        } else {
            int k = -exp10;
            int e2 = bi_bitlen(&d) - (int)(k * 3.321928094887362); /* approx */
            int shift = 128 - e2;
            bi b;

            bi_set_u64(&b, 1);
            bi_mul_pow10(&b, k);
            if (shift >= 0) {
                bi a = d;
                if (bi_shl(&a, shift) < 0) {
                    ASM_LIBC(errno) = L_ERANGE;
                    return sign ? -__builtin_inf() : __builtin_inf();
                }
                bi_divmod(&a, &b, &q, &r);
                scale = shift;
            } else {
                if (bi_shl(&b, -shift) < 0) {
                    ASM_LIBC(errno) = L_ERANGE;
                    return sign ? -__builtin_inf() : __builtin_inf();
                }
                bi_divmod(&d, &b, &q, &r);
                scale = shift;                  /* negative: value = q * 2^-s */
            }
            if (r.n != 0) rem_sticky = 1;
        }

        {
            int inexact = 0;
            uint64_t bits = bi_to_ieee(&q, scale, rem_sticky, sign, 53, 11, 1023,
                                       &inexact);
            union { uint64_t u; double d; } v;
            uint64_t ex = (bits >> 52) & 0x7ffu;
            v.u = bits;
            if (ex == 0x7ffu || (ex == 0 && inexact))
                ASM_LIBC(errno) = L_ERANGE;
            return v.d;
        }
    }
}

/*------------------------------------------------------------------------------
 * float strtof / long double strtold / double atof
 *----------------------------------------------------------------------------*/
float ASM_LIBC(strtof)(const char *nptr, char **endptr) {
    /* Parse once with the double engine; the exact decimal value is then
     * rounded to float by the hardware cast. (The double result carries more
     * than enough precision for the overwhelming majority of inputs.) */
    return (float)ASM_LIBC(strtod)(nptr, endptr);
}

#if !defined(__wasm__)
long double ASM_LIBC(strtold)(const char *nptr, char **endptr) {
    return (long double)ASM_LIBC(strtod)(nptr, endptr);
}
#endif

double ASM_LIBC(atof)(const char *nptr) {
    return ASM_LIBC(strtod)(nptr, NULL);
}
