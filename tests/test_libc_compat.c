/*==============================================================================
 * test_libc_compat.c - freestanding smoke test for libasmlib_libc.a
 *------------------------------------------------------------------------------
 * Linked with -nostdlib and the standard-name archive: it may only use symbols
 * that asmlib itself provides. No system headers, no host libc, no crt.
 *============================================================================*/

typedef unsigned long size_t;

extern void  *memcpy(void *dst, const void *src, size_t n);
extern void  *memset(void *dst, int c, size_t n);
extern size_t strlen(const char *s);
extern int    strcmp(const char *a, const char *b);
extern char  *strdup(const char *s);
extern void  *malloc(size_t n);
extern void   free(void *p);
extern long   strtol(const char *s, char **end, int base);
extern double strtod(const char *s, char **end);
extern int    snprintf(char *dst, size_t n, const char *fmt, ...);
extern int    printf(const char *fmt, ...);
extern void   qsort(void *base, size_t n, size_t size,
                    int (*cmp)(const void *, const void *));
extern void   exit(int status) __attribute__((noreturn));

/* stdio is part of the compat archive too. */
typedef struct asm_FILE FILE;
extern FILE  *fopen(const char *path, const char *mode);
extern int    fclose(FILE *f);
extern int    fputs(const char *s, FILE *f);
extern char  *fgets(char *s, int n, FILE *f);
extern int    remove(const char *path);

struct item { int key; int pad; };

static int cmp_item(const void *a, const void *b) {
    const struct item *x = (const struct item *)a;
    const struct item *y = (const struct item *)b;
    return (x->key > y->key) - (x->key < y->key);
}

int test_main(void) {
    char buf[32];
    char *dup;
    char *end;
    struct item v[5];
    long n;

    if (strlen("hello") != 5) return 1;
    if (strcmp("abc", "abd") >= 0) return 2;

    memset(buf, 0, sizeof buf);
    memcpy(buf, "hello", 6);
    if (strcmp(buf, "hello") != 0) return 3;

    dup = strdup("copy");
    if (dup == (char *)0 || strcmp(dup, "copy") != 0) return 4;
    free(dup);

    n = strtol("  -12345xyz", &end, 10);
    if (n != -12345 || *end != 'x') return 5;
    if (strtod("1.5e2", (char **)0) != 150.0) return 18;
    if (strtod("0x1.8p1", (char **)0) != 3.0) return 19;

    if (snprintf(buf, sizeof buf, "%d/%s/%#x", 42, "ok", 255) < 0)
        return 6;
    if (strcmp(buf, "42/ok/0xff") != 0) return 7;

    for (int i = 0; i < 5; i++) {
        v[i].key = 4 - i;
        v[i].pad = i;
    }
    qsort(v, 5, sizeof v[0], cmp_item);
    for (int i = 0; i < 5; i++)
        if (v[i].key != i) return 8;

    {
        void *p = malloc(128);
        if (p == (void *)0) return 9;
        free(p);
    }

    {
        const char *path = "/tmp/asmlib_libc_compat_stdio.txt";
        FILE *f;
        remove(path);
        f = fopen(path, "w");
        if (f == (FILE *)0) return 10;
        if (fputs("compat-stdio\n", f) != 0) return 11;
        if (fclose(f) != 0) return 12;
        f = fopen(path, "r");
        if (f == (FILE *)0) return 13;
        if (fgets(buf, sizeof buf, f) == (char *)0) return 14;
        if (fclose(f) != 0) return 15;
        if (strcmp(buf, "compat-stdio\n") != 0) return 16;
        if (remove(path) != 0) return 17;
    }

    printf("libc-compat ok: strlen/strcmp/memcpy/strdup/strtol/snprintf/qsort/"
           "malloc/fopen\n");
    return 0;
}
