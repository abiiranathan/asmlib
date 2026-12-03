/*==============================================================================
 * portable.h - portable, freestanding C backend for the non-x86 targets
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * The x86-64 memory/string/allocator routines are hand-written NASM and cannot
 * run in WebAssembly. This header declares a portable C implementation of the
 * same API that is compiled for wasm32 (and any freestanding target), so the
 * whole library - not just src/math - can be linked without libc.
 *
 * By default the symbols are `asm_`-prefixed (asm_memcpy, ...) so they can be
 * differentially tested against a host libc. Compile the sources with
 * -DASMLIB_LIBC_STD_NAMES to expose the standard names (memcpy, malloc, ...)
 * instead; that is what the wasm build does so the module is a drop-in libc.
 *============================================================================*/

#ifndef ASMLIB_PORTABLE_H
#define ASMLIB_PORTABLE_H

#include <stddef.h>
#include <stdarg.h>

/* Thread-local storage for errno. Wasm builds without the atomics/TLS feature
 * fall back to a plain global. */
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__wasm__) && \
    !defined(ASMLIB_NO_TLS)
#define ASMLIB_TLS __thread
#else
/* The scalar/freestanding archives are built with ASMLIB_NO_TLS: a raw
 * -nostdlib program has no thread pointer, so a TLS errno would fault. */
#define ASMLIB_TLS
#endif

#ifdef ASMLIB_LIBC_STD_NAMES
#define ASM_LIBC(name) name
#elif defined(ASMLIB_LIBC_SCALAR_PREFIX)
/* Built as the scalar half of the x86-64 runtime dispatcher. */
#define ASM_LIBC(name) asm_scalar_##name
#elif defined(ASMLIB_LIBC_REF_NAMES)
/* Built as a host-independent oracle for the assembly backends. The host
 * sscanf behaviour for a few ambiguous inputs (%c with insufficient data,
 * a lone 0x prefix) changed in glibc 2.42, so differential tests reference
 * this portable implementation instead. */
#define ASM_LIBC(name) asm_ref_##name
#else
#define ASM_LIBC(name) asm_##name
#endif

/* ---- standard types ---------------------------------------------------- */
typedef struct asm_div_t  { int quot; int rem; } ASM_LIBC(div_t);
typedef struct asm_ldiv_t { long quot; long rem; } ASM_LIBC(ldiv_t);
typedef struct asm_lldiv_t { long long quot; long long rem; } ASM_LIBC(lldiv_t);

/* Opaque buffered stream (defined in src/stdio.c). */
typedef struct asm_FILE ASM_LIBC(FILE);

/* ---- memory ------------------------------------------------------------ */
void *ASM_LIBC(memcpy)(void *dst, const void *src, size_t n);
void *ASM_LIBC(memmove)(void *dst, const void *src, size_t n);
void *ASM_LIBC(mempcpy)(void *dst, const void *src, size_t n);
void *ASM_LIBC(memccpy)(void *dst, const void *src, int c, size_t n);
void *ASM_LIBC(memset)(void *dst, int c, size_t n);
void *ASM_LIBC(bzero)(void *dst, size_t n);
void  ASM_LIBC(explicit_bzero)(void *dst, size_t n);
int   ASM_LIBC(memcmp)(const void *a, const void *b, size_t n);
void *ASM_LIBC(memchr)(const void *s, int c, size_t n);
void *ASM_LIBC(memrchr)(const void *s, int c, size_t n);

/* ---- string ------------------------------------------------------------ */
size_t ASM_LIBC(strlen)(const char *s);
size_t ASM_LIBC(strnlen)(const char *s, size_t maxlen);
char  *ASM_LIBC(strncpy)(char *dst, const char *src, size_t n);
char  *ASM_LIBC(strncat)(char *dst, const char *src, size_t n);
char  *ASM_LIBC(stpncpy)(char *dst, const char *src, size_t n);
size_t ASM_LIBC(strlcpy)(char *dst, const char *src, size_t size);
size_t ASM_LIBC(strlcat)(char *dst, const char *src, size_t size);
int    ASM_LIBC(strcmp)(const char *a, const char *b);
int    ASM_LIBC(strncmp)(const char *a, const char *b, size_t n);
int    ASM_LIBC(strcasecmp)(const char *a, const char *b);
int    ASM_LIBC(strncasecmp)(const char *a, const char *b, size_t n);
char  *ASM_LIBC(strchr)(const char *s, int c);
char  *ASM_LIBC(strrchr)(const char *s, int c);
char  *ASM_LIBC(strstr)(const char *hay, const char *needle);
void  *ASM_LIBC(memmem)(const void *hay, size_t hlen, const void *needle, size_t nlen);
size_t ASM_LIBC(strspn)(const char *s, const char *accept);
size_t ASM_LIBC(strcspn)(const char *s, const char *accept);
char  *ASM_LIBC(strpbrk)(const char *s, const char *accept);

/* ---- extra string interface -------------------------------------------- */
char  *ASM_LIBC(strcpy)(char *dst, const char *src);
char  *ASM_LIBC(strcat)(char *dst, const char *src);
char  *ASM_LIBC(strdup)(const char *s);
char  *ASM_LIBC(strndup)(const char *s, size_t n);
char  *ASM_LIBC(strtok)(char *s, const char *delim);
char  *ASM_LIBC(strtok_r)(char *s, const char *delim, char **saveptr);
char  *ASM_LIBC(strsep)(char **stringp, const char *delim);
char  *ASM_LIBC(strerror)(int errnum);
int    ASM_LIBC(strerror_r)(int errnum, char *buf, size_t buflen);
char  *ASM_LIBC(strsignal)(int sig);
int    ASM_LIBC(strcoll)(const char *a, const char *b);
size_t ASM_LIBC(strxfrm)(char *dst, const char *src, size_t n);

/* ---- stdlib without an OS ---------------------------------------------- */
int                 ASM_LIBC(atoi)(const char *s);
long                ASM_LIBC(atol)(const char *s);
long long           ASM_LIBC(atoll)(const char *s);
long                ASM_LIBC(strtol)(const char *s, char **end, int base);
unsigned long       ASM_LIBC(strtoul)(const char *s, char **end, int base);
long long           ASM_LIBC(strtoll)(const char *s, char **end, int base);
unsigned long long  ASM_LIBC(strtoull)(const char *s, char **end, int base);
int                 ASM_LIBC(abs)(int v);
long                ASM_LIBC(labs)(long v);
long long           ASM_LIBC(llabs)(long long v);
ASM_LIBC(div_t)     ASM_LIBC(div)(int num, int den);
ASM_LIBC(ldiv_t)    ASM_LIBC(ldiv)(long num, long den);
ASM_LIBC(lldiv_t)   ASM_LIBC(lldiv)(long long num, long long den);
int                 ASM_LIBC(rand)(void);
void                ASM_LIBC(srand)(unsigned seed);
int                 ASM_LIBC(rand_r)(unsigned *seedp);
long                ASM_LIBC(random)(void);
void                ASM_LIBC(srandom)(unsigned seed);
double              ASM_LIBC(strtod)(const char *s, char **end);
float               ASM_LIBC(strtof)(const char *s, char **end);
long double         ASM_LIBC(strtold)(const char *s, char **end);
double              ASM_LIBC(atof)(const char *s);

/* ---- errno and the environment ----------------------------------------- */
extern ASMLIB_TLS int ASM_LIBC(errno);
int  *ASM_LIBC(errno_location)(void);
char *ASM_LIBC(getenv)(const char *name);
int   ASM_LIBC(setenv)(const char *name, const char *value, int overwrite);
int   ASM_LIBC(unsetenv)(const char *name);
int   ASM_LIBC(putenv)(char *string);
int   ASM_LIBC(clearenv)(void);

/* ---- process exit ------------------------------------------------------- */
int  ASM_LIBC(atexit)(void (*fn)(void));
int  ASM_LIBC(at_quick_exit)(void (*fn)(void));
void ASM_LIBC(exit)(int status) __attribute__((noreturn));
void ASM_LIBC(_Exit)(int status) __attribute__((noreturn));
void ASM_LIBC(quick_exit)(int status) __attribute__((noreturn));
void ASM_LIBC(abort)(void) __attribute__((noreturn));

/* ---- allocator --------------------------------------------------------- */
void  *ASM_LIBC(malloc)(size_t size);
void  *ASM_LIBC(calloc)(size_t count, size_t size);
void  *ASM_LIBC(realloc)(void *ptr, size_t size);
void   ASM_LIBC(free)(void *ptr);
void  *ASM_LIBC(reallocarray)(void *ptr, size_t count, size_t size);
size_t ASM_LIBC(malloc_usable_size)(void *ptr);
int    ASM_LIBC(posix_memalign)(void **memptr, size_t alignment, size_t size);
void  *ASM_LIBC(aligned_alloc)(size_t alignment, size_t size);

/* ---- formatting -------------------------------------------------------- */
/* Bounded integer-to-string converters (always asm_-prefixed) and the full
 * C99 printf family. See include/asmlib.h for the supported format surface. */
size_t asm_u64toa(unsigned long long value, char *buf, size_t cap);
size_t asm_i64toa(long long value, char *buf, size_t cap);
size_t asm_u64toa_base(unsigned long long value, char *buf, size_t cap, unsigned base);
size_t asm_u64tohex(unsigned long long value, char *buf, size_t cap, int uppercase);

int    ASM_LIBC(snprintf)(char *dst, size_t size, const char *fmt, ...);
int    ASM_LIBC(vsnprintf)(char *dst, size_t size, const char *fmt, va_list ap);
int    ASM_LIBC(sprintf)(char *dst, const char *fmt, ...);
int    ASM_LIBC(vsprintf)(char *dst, const char *fmt, va_list ap);
int    ASM_LIBC(asprintf)(char **strp, const char *fmt, ...);
int    ASM_LIBC(vasprintf)(char **strp, const char *fmt, va_list ap);
int    ASM_LIBC(sscanf)(const char *src, const char *fmt, ...);

/* ---- algorithms -------------------------------------------------------- */
void  ASM_LIBC(qsort)(void *base, size_t nmemb, size_t size,
                      int (*compar)(const void *, const void *));
void  ASM_LIBC(qsort_r)(void *base, size_t nmemb, size_t size,
                        int (*compar)(const void *, const void *, void *), void *arg);
void *ASM_LIBC(bsearch)(const void *key, const void *base, size_t nmemb, size_t size,
                        int (*compar)(const void *, const void *));
void *ASM_LIBC(bsearch_r)(const void *key, const void *base, size_t nmemb, size_t size,
                          int (*compar)(const void *, const void *, void *), void *arg);

/* ---- buffered stdio (native backends only) ----------------------------- */
#if defined(__linux__)
extern ASM_LIBC(FILE) *ASM_LIBC(stdin);
extern ASM_LIBC(FILE) *ASM_LIBC(stdout);
extern ASM_LIBC(FILE) *ASM_LIBC(stderr);

ASM_LIBC(FILE) *ASM_LIBC(fopen)(const char *path, const char *mode);
ASM_LIBC(FILE) *ASM_LIBC(fdopen)(int fd, const char *mode);
int    ASM_LIBC(fclose)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(remove)(const char *path);
int    ASM_LIBC(rename)(const char *oldpath, const char *newpath);
size_t ASM_LIBC(fread)(void *ptr, size_t size, size_t nmemb, ASM_LIBC(FILE) *f);
size_t ASM_LIBC(fwrite)(const void *ptr, size_t size, size_t nmemb,
                        ASM_LIBC(FILE) *f);
int    ASM_LIBC(fgetc)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(getc)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(getchar)(void);
int    ASM_LIBC(fputc)(int c, ASM_LIBC(FILE) *f);
int    ASM_LIBC(putc)(int c, ASM_LIBC(FILE) *f);
int    ASM_LIBC(putchar)(int c);
int    ASM_LIBC(ungetc)(int c, ASM_LIBC(FILE) *f);
char  *ASM_LIBC(fgets)(char *s, int n, ASM_LIBC(FILE) *f);
int    ASM_LIBC(fputs)(const char *s, ASM_LIBC(FILE) *f);
int    ASM_LIBC(puts)(const char *s);
int    ASM_LIBC(fflush)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(fseek)(ASM_LIBC(FILE) *f, long offset, int whence);
long   ASM_LIBC(ftell)(ASM_LIBC(FILE) *f);
void   ASM_LIBC(rewind)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(feof)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(ferror)(ASM_LIBC(FILE) *f);
void   ASM_LIBC(clearerr)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(fileno)(ASM_LIBC(FILE) *f);
int    ASM_LIBC(setvbuf)(ASM_LIBC(FILE) *f, char *buf, int mode, size_t size);
void   ASM_LIBC(setbuf)(ASM_LIBC(FILE) *f, char *buf);
int    ASM_LIBC(fprintf)(ASM_LIBC(FILE) *f, const char *fmt, ...);
int    ASM_LIBC(vfprintf)(ASM_LIBC(FILE) *f, const char *fmt, va_list ap);
void   ASM_LIBC(perror)(const char *s);

/* Raw descriptor wrappers used by stdio and available to callers. */
long ASM_LIBC(sys_read)(int fd, void *buf, size_t count);
long ASM_LIBC(sys_write)(int fd, const void *buf, size_t count);
int  ASM_LIBC(sys_close)(int fd);
long ASM_LIBC(sys_lseek)(int fd, long offset, int whence);
int  ASM_LIBC(sys_openat)(int dirfd, const char *path, int flags, int mode);
int  ASM_LIBC(sys_unlinkat)(int dirfd, const char *path, int flags);
int  ASM_LIBC(sys_renameat)(int olddirfd, const char *oldpath,
                            int newdirfd, const char *newpath);
int  ASM_LIBC(sys_getpid)(void);
int  ASM_LIBC(sys_kill)(int pid, int sig);
void ASM_LIBC(sys_exit_group)(int status) __attribute__((noreturn));
#endif

/* No-op on the portable backend (no per-thread cache). */
size_t ASM_LIBC(alloc_flush_tcache)(void);

#ifdef ASMLIB_ALLOC_DEBUG
/* Debug builds: live allocation counts for leak checks. */
size_t ASM_LIBC(alloc_debug_live_blocks)(void);
size_t ASM_LIBC(alloc_debug_live_bytes)(void);
#endif

#endif /* ASMLIB_PORTABLE_H */
