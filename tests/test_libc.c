/*==============================================================================
 * test_libc.c - differential tests for the expanded libc surface
 *------------------------------------------------------------------------------
 * Exercises the string extras, strto* conversions, abs/div, rand, environment,
 * process exit and buffered stdio. Everything with a host libc counterpart is
 * compared against it; stdio is verified by reading the file back with the
 * host stdio.
 *============================================================================*/

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/wait.h>

#include "asmlib.h"

static unsigned long checks;
static unsigned long failures;

static uint64_t rng_state = 0x123456789abcdef0ULL;
static uint64_t rng(void) {
    uint64_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return rng_state = x;
}

#define CHECK(cond, msg)                                                     \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            printf("FAIL: %-28s line %-4d (%s)\n", (msg), __LINE__, #cond); \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/*------------------------------------------------------------------------------
 * String extras
 *----------------------------------------------------------------------------*/
static void test_string_extra(void) {
    char a[64];

    memset(a, 0, sizeof a);
    CHECK(asm_strcpy(a, "hello") == a && strcmp(a, "hello") == 0, "strcpy");
    CHECK(asm_strcat(a, " world") == a && strcmp(a, "hello world") == 0,
          "strcat");

    {
        char *p = asm_strdup("duplicate");
        CHECK(p != NULL && strcmp(p, "duplicate") == 0, "strdup");
        asm_free(p);
    }
    {
        char *p = asm_strndup("abcdef", 3);
        CHECK(p != NULL && strcmp(p, "abc") == 0, "strndup");
        asm_free(p);
    }

    /* strtok_r vs the host over the same input. */
    {
        char h[] = " a,b,,c ";
        char g[] = " a,b,,c ";
        char *hs = NULL, *gs = NULL;
        char *ht = strtok_r(h, ",", &hs);
        char *gt = asm_strtok_r(g, ",", &gs);
        while (ht != NULL || gt != NULL) {
            CHECK(ht != NULL && gt != NULL && strcmp(ht, gt) == 0, "strtok_r");
            ht = strtok_r(NULL, ",", &hs);
            gt = asm_strtok_r(NULL, ",", &gs);
        }
    }

    /* strsep preserves empty fields. */
    {
        char h[] = "a,,b";
        char g[] = "a,,b";
        char *hs = h, *gs = g;
        for (int i = 0; i < 4; i++) {
            char *ht = strsep(&hs, ",");
            char *gt = asm_strsep(&gs, ",");
            if (ht == NULL || gt == NULL) {
                CHECK(ht == NULL && gt == NULL, "strsep-end");
                break;
            }
            CHECK(strcmp(ht, gt) == 0, "strsep");
        }
    }

    CHECK(asm_strcoll("abc", "abd") < 0, "strcoll");
    {
        char out[8];
        size_t n = asm_strxfrm(out, "hello", sizeof out);
        CHECK(n == 5 && strcmp(out, "hello") == 0, "strxfrm");
    }
    CHECK(asm_strerror(2) != NULL && strstr(asm_strerror(2), "No such") != NULL,
          "strerror");
    CHECK(asm_strsignal(11) != NULL && strstr(asm_strsignal(11), "Segmentation"),
          "strsignal");
    {
        char buf[64];
        CHECK(asm_strerror_r(2, buf, sizeof buf) == 0, "strerror_r");
        CHECK(strstr(buf, "No such") != NULL, "strerror_r-text");
        CHECK(asm_strerror_r(2, buf, 2) == 34, "strerror_r-range");
    }
}

/*------------------------------------------------------------------------------
 * Integer conversions
 *----------------------------------------------------------------------------*/
struct conv_case {
    const char *s;
    int base;
};

static void check_signed(const struct conv_case *c) {
    char *he, *ge;
    long hv, gv;

    errno = 0;
    asm_errno = 0;
    hv = strtol(c->s, &he, c->base);
    gv = asm_strtol(c->s, &ge, c->base);
    CHECK(hv == gv, "strtol-value");
    CHECK((he - c->s) == (ge - c->s), "strtol-end");
    CHECK(errno == asm_errno, "strtol-errno");
}

static void check_unsigned(const struct conv_case *c) {
    char *he, *ge;
    unsigned long hv, gv;

    errno = 0;
    asm_errno = 0;
    hv = strtoul(c->s, &he, c->base);
    gv = asm_strtoul(c->s, &ge, c->base);
    CHECK(hv == gv, "strtoul-value");
    CHECK((he - c->s) == (ge - c->s), "strtoul-end");
    CHECK(errno == asm_errno, "strtoul-errno");
}

static void test_stdlib(void) {
    static const struct conv_case cases[] = {
        { "0", 0 },          { "123", 10 },       { "  -42xyz", 10 },
        { "+0x1f", 0 },      { "0x1f", 16 },      { "0777", 0 },
        { "0779", 0 },       { "z", 36 },         { "   ", 10 },
        { "-", 10 },         { "0x", 0 },         { "9223372036854775807", 10 },
        { "9223372036854775808", 10 },
        { "-9223372036854775808", 10 },
        { "-9223372036854775809", 10 },
        { "18446744073709551615", 10 },
        { "18446744073709551616", 10 },
        { "-18446744073709551615", 10 },
        { "-18446744073709551616", 10 },
        { "0xffffffffffffffff", 16 },
        { "0x10000000000000000", 16 },
        { "101010", 2 },     { "12", 1 },         { "12", 37 },
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        if (cases[i].base == 1 || cases[i].base == 37) {
            /* Invalid bases are not compared: the standard leaves errno
             * unspecified, only the return/end pointer are defined. */
            char *he = (char *)1, *ge = (char *)1;
            CHECK(asm_strtol(cases[i].s, &ge, cases[i].base) == 0, "bad-base");
            CHECK(ge == cases[i].s, "bad-base-end");
            (void)he;
            continue;
        }
        check_signed(&cases[i]);
        check_unsigned(&cases[i]);
    }

    CHECK(asm_atoi("  -123abc") == -123, "atoi");
    CHECK(asm_atol("456") == 456, "atol");
    CHECK(asm_atoll("-789") == -789, "atoll");

    CHECK(asm_abs(-7) == 7 && asm_abs(7) == 7, "abs");
    CHECK(asm_labs(-7L) == 7L && asm_llabs(-7LL) == 7LL, "labs");

    {
        asm_div_t d = asm_div(17, 5);
        CHECK(d.quot == 3 && d.rem == 2, "div");
        asm_ldiv_t ld = asm_ldiv(-17L, 5L);
        CHECK(ld.quot == -3 && ld.rem == -2, "ldiv");
        asm_lldiv_t lld = asm_lldiv(17LL, -5LL);
        CHECK(lld.quot == -3 && lld.rem == 2, "lldiv");
    }

    asm_srand(1);
    {
        int first = asm_rand();
        CHECK(first >= 0 && first <= ASMLIB_RAND_MAX, "rand-range");
        asm_srand(1);
        CHECK(asm_rand() == first, "rand-deterministic");
    }
    {
        unsigned seed = 1;
        int a = asm_rand_r(&seed);
        unsigned seed2 = 1;
        int b = asm_rand_r(&seed2);
        CHECK(a == b && seed == seed2, "rand_r");
    }
}

/*------------------------------------------------------------------------------
 * Floating-point scanning
 *----------------------------------------------------------------------------*/
static uint64_t d_bits(double d) {
    union { uint64_t u; double d; } v;
    v.d = d;
    return v.u;
}

static void check_double(const char *s) {
    char *he, *ge;
    double hv, gv;

    errno = 0;
    asm_errno = 0;
    hv = strtod(s, &he);
    gv = asm_strtod(s, &ge);
    if (d_bits(hv) != d_bits(gv) && !(hv != hv && gv != gv)) {
        CHECK(0, "strtod-value");
        printf("  input: %s\n  host=%016llx got=%016llx\n", s,
               (unsigned long long)d_bits(hv), (unsigned long long)d_bits(gv));
    } else {
        CHECK(1, "strtod-value");
    }
    CHECK((he - s) == (ge - s), "strtod-end");
    CHECK(errno == asm_errno, "strtod-errno");
}

static void test_strtod(void) {
    static const char *fixed[] = {
        "0", "1", "-1", "1.5", ".5", "5.", "1e10", "-1e-10",
        "1.7976931348623157e308", "1.7976931348623159e308",
        "4.9406564584124654e-324", "2.4703282292062327e-324",
        "1e-400", "1e400", "0x1p0", "0x1.8p1", "0x.8p0",
        "0x1p-1074", "0x1p1024", "0x1.fffffffffffffp1023",
        "inf", "-infinity", "nan", "-nan", "  +12.5e-3xyz",
        "1e", "1e+", "0x", "0x.", "0x1p", "   ", "+", ".0e0",
        "000123.45600",
        "1.00000000000000011102230246251565404236316680908203125",
    };
    char buf[96];

    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
        check_double(fixed[i]);

    for (int it = 0; it < 20000; it++) {
        int n = 0;
        if (rng() % 2) buf[n++] = '-';
        int nd = 1 + (int)(rng() % 25);
        for (int i = 0; i < nd; i++) buf[n++] = (char)('0' + rng() % 10);
        if (rng() % 2) {
            buf[n++] = '.';
            int f = 1 + (int)(rng() % 20);
            for (int i = 0; i < f; i++) buf[n++] = (char)('0' + rng() % 10);
        }
        buf[n++] = 'e';
        buf[n++] = (rng() % 2) ? '+' : '-';
        {
            int e = (int)(rng() % 800);
            char t[8];
            int tn = 0;
            if (e == 0) t[tn++] = '0';
            while (e != 0) { t[tn++] = (char)('0' + e % 10); e /= 10; }
            while (tn != 0) buf[n++] = t[--tn];
        }
        buf[n] = '\0';
        check_double(buf);
    }
}

/*------------------------------------------------------------------------------
 * Environment
 *----------------------------------------------------------------------------*/
static void test_env(void) {
    const char *name = "ASMLIB_TEST_VARIABLE";
    const char *value = "first-value";
    char *p;

    unsetenv(name);
    asm_unsetenv(name);
    CHECK(asm_getenv(name) == NULL, "getenv-absent");
    CHECK(asm_setenv(name, value, 0) == 0, "setenv");
    p = asm_getenv(name);
    CHECK(p != NULL && strcmp(p, value) == 0, "getenv-set");
    CHECK(asm_setenv(name, "second", 0) == 0, "setenv-no-overwrite");
    p = asm_getenv(name);
    CHECK(p != NULL && strcmp(p, value) == 0, "setenv-keep");
    CHECK(asm_setenv(name, "second", 1) == 0, "setenv-overwrite");
    p = asm_getenv(name);
    CHECK(p != NULL && strcmp(p, "second") == 0, "setenv-replaced");
    CHECK(asm_unsetenv(name) == 0, "unsetenv");
    CHECK(asm_getenv(name) == NULL, "getenv-cleared");
    CHECK(asm_setenv("", "x", 1) == -1, "setenv-bad-name");
}

/*------------------------------------------------------------------------------
 * Process exit (child process only)
 *----------------------------------------------------------------------------*/
static void exit_handler(void) {
    static const char mark = 'A';
    (void)write(1, &mark, 1);
}

static void test_exit(void) {
    int fds[2];
    pid_t pid;
    char buf[4] = { 0 };
    ssize_t got = 0;
    int status = 0;

    if (pipe(fds) != 0) {
        CHECK(0, "pipe");
        return;
    }
    pid = fork();
    if (pid == 0) {
        close(fds[0]);
        (void)dup2(fds[1], 1);
        close(fds[1]);
        CHECK(asm_atexit(exit_handler) == 0, "atexit");
        CHECK(asm_fputs("B", asm_stdout) == 0, "exit-buffered-write");
        asm_exit(7);
        _exit(99);                       /* not reached */
    }
    close(fds[1]);
    while (got < 2) {
        ssize_t n = read(fds[0], buf + got, (size_t)(2 - got));
        if (n <= 0) break;
        got += n;
    }
    close(fds[0]);
    waitpid(pid, &status, 0);
    /* atexit handlers run before exit() flushes stdio: "A" then "B". */
    CHECK(buf[0] == 'A' && buf[1] == 'B', "exit-flush-order");
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 7, "exit-status");
}

/*------------------------------------------------------------------------------
 * Buffered stdio
 *----------------------------------------------------------------------------*/
static void test_stdio(void) {
    char path[128];
    char line[64];
    char buf[64];
    asm_FILE *f;
    FILE *hf;

    snprintf(path, sizeof path, "/tmp/asmlib_stdio_%ld.txt", (long)getpid());
    (void)remove(path);

    f = asm_fopen(path, "w+");
    CHECK(f != NULL, "fopen-w+");
    if (f == NULL) return;

    CHECK(asm_fprintf(f, "hello %d %s\n", 42, "world") > 0, "fprintf");
    CHECK(asm_fputs("second line\n", f) == 0, "fputs");
    CHECK(asm_fputc('X', f) == 'X', "fputc");
    CHECK(asm_fputc('\n', f) == '\n', "fputc-nl");
    CHECK(asm_fflush(f) == 0, "fflush");

    CHECK(asm_fseek(f, 0, ASMLIB_SEEK_SET) == 0, "fseek-set");
    memset(line, 0, sizeof line);
    CHECK(asm_fgets(line, sizeof line, f) == line, "fgets");
    CHECK(strcmp(line, "hello 42 world\n") == 0, "fgets-text");
    CHECK(asm_ftell(f) == 15, "ftell");

    CHECK(asm_fseek(f, 0, ASMLIB_SEEK_SET) == 0, "fseek-rewind");
    memset(buf, 0, sizeof buf);
    CHECK(asm_fread(buf, 1, 5, f) == 5, "fread");
    CHECK(memcmp(buf, "hello", 5) == 0, "fread-text");
    CHECK(asm_ungetc('!', f) == '!', "ungetc");
    CHECK(asm_fgetc(f) == '!', "ungetc-read");

    CHECK(asm_fseek(f, 0, ASMLIB_SEEK_END) == 0, "fseek-end");
    CHECK(asm_ftell(f) == 29, "ftell-end");
    {
        int c;
        long before = asm_ftell(f);
        c = asm_fgetc(f);
        CHECK(c == ASMLIB_EOF && asm_feof(f), "feof");
        CHECK(asm_ftell(f) == before, "ftell-at-eof");
    }

    CHECK(asm_fclose(f) == 0, "fclose");

    hf = fopen(path, "r");
    CHECK(hf != NULL, "host-fopen");
    if (hf != NULL) {
        memset(line, 0, sizeof line);
        CHECK(fgets(line, sizeof line, hf) != NULL, "host-fgets");
        CHECK(strcmp(line, "hello 42 world\n") == 0, "host-text");
        fclose(hf);
    }

    /* setvbuf with a caller buffer and fdopen over a raw descriptor. */
    f = asm_fopen(path, "a");
    CHECK(f != NULL, "fopen-a");
    if (f != NULL) {
        static char vbuf[128];
        CHECK(asm_setvbuf(f, vbuf, ASMLIB_IOFBF, sizeof vbuf) == 0, "setvbuf");
        CHECK(asm_fputs("appended\n", f) == 0, "fputs-append");
        CHECK(asm_fclose(f) == 0, "fclose-append");
    }

    hf = fopen(path, "r");
    if (hf != NULL) {
        int found = 0;
        while (fgets(line, sizeof line, hf) != NULL)
            if (strcmp(line, "appended\n") == 0) found = 1;
        CHECK(found, "append-visible");
        fclose(hf);
    }

    {
        int fd = open(path, O_WRONLY | O_TRUNC);
        CHECK(fd >= 0, "host-open");
        if (fd >= 0) {
            asm_FILE *g = asm_fdopen(fd, "w");
            CHECK(g != NULL, "fdopen");
            if (g != NULL) {
                CHECK(asm_fputs("via-fd\n", g) == 0, "fdopen-write");
                CHECK(asm_fclose(g) == 0, "fdopen-close");
            } else {
                close(fd);
            }
        }
    }

    hf = fopen(path, "r");
    if (hf != NULL) {
        CHECK(fgets(line, sizeof line, hf) != NULL &&
                  strcmp(line, "via-fd\n") == 0, "fdopen-visible");
        fclose(hf);
    }

    {
        char path2[160];
        snprintf(path2, sizeof path2, "%s.renamed", path);
        (void)remove(path2);
        CHECK(asm_rename(path, path2) == 0, "rename");
        CHECK(access(path, F_OK) != 0, "rename-old-gone");
        CHECK(access(path2, F_OK) == 0, "rename-new-present");
        CHECK(asm_remove(path2) == 0, "remove");
        CHECK(access(path2, F_OK) != 0, "remove-gone");
    }
}

int main(void) {
    test_string_extra();
    test_stdlib();
    test_strtod();
    test_env();
    test_exit();
    test_stdio();

    printf("%lu checks, %lu failures\n", checks, failures);
    return failures != 0;
}
