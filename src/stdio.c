/*==============================================================================
 * stdio.c - buffered <stdio.h> on raw file descriptors (Linux x86-64/AArch64)
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * A small but complete buffered stdio built directly on read(2)/write(2)/
 * openat(2)/lseek(2)/close(2), with no libc underneath. The printf family is
 * shared with the rest of the library (src/libc/printf.c), so fprintf and
 * friends get the same correctly-rounded C99 conversions as snprintf.
 *
 *   FILE *fopen(const char *path, const char *mode);
 *   FILE *fdopen(int fd, const char *mode);
 *   int   fclose(FILE *);
 *   size_t fread(void *, size_t, size_t, FILE *);
 *   size_t fwrite(const void *, size_t, size_t, FILE *);
 *   int   fgetc/getc/getchar, fputc/putc/putchar;
 *   char *fgets(char *, int, FILE *);
 *   int   fputs(const char *, FILE *), puts(const char *);
 *   int   ungetc(int, FILE *);
 *   int   fseek(FILE *, long, int), long ftell(FILE *), void rewind(FILE *);
 *   int   feof(FILE *), ferror(FILE *), clearerr(FILE *), fileno(FILE *);
 *   int   fflush(FILE *), setvbuf(FILE *, char *, int, size_t);
 *   void  setbuf(FILE *, char *);
 *   int   fprintf/vfprintf(FILE *, const char *, ...);
 *   void  perror(const char *);
 *
 * Only the native OS-backed backends compile this file (see Makefile/CMake);
 * the portable wasm backend has no file descriptors.
 *============================================================================*/

#include <stdarg.h>
#include <stddef.h>

#include "portable.h"

/* open(2) flags (Linux asm-generic values; identical on x86-64 and AArch64). */
#define L_O_RDONLY  0
#define L_O_WRONLY  1
#define L_O_RDWR    2
#define L_O_CREAT   0100
#define L_O_EXCL    0200
#define L_O_TRUNC   01000
#define L_O_APPEND  02000
#define L_AT_FDCWD  (-100)
#define L_AT_REMOVEDIR 0x200

#define L_SEEK_SET  0
#define L_SEEK_CUR  1
#define L_SEEK_END  2

#define L_IOFBF     0
#define L_IOLBF     1
#define L_IONBF     2

#define L_EOF       (-1)
#define L_BUFSIZ    8192

#define L_F_RD      0x01u
#define L_F_WR      0x02u
#define L_F_EOF     0x04u
#define L_F_ERR     0x08u
#define L_F_LINE    0x10u
#define L_F_UNBUF   0x20u
#define L_F_STATIC  0x40u

/* Defined in portable.h as an opaque type in the public header. */
struct asm_FILE {
    int fd;
    unsigned flags;
    unsigned char *buf;
    size_t cap;
    size_t rpos;
    size_t rlen;
    size_t wlen;
    int pushback;
    struct asm_FILE *next;
    int owns_buf;
};

static unsigned char L_stdin_buf[L_BUFSIZ];
static unsigned char L_stdout_buf[L_BUFSIZ];

/* The three standard streams are linked at compile time (declared in reverse
 * order so each can point at the next) so fflush(NULL) works even in a
 * freestanding binary that never runs a constructor. */
static struct asm_FILE L_stderr_file = {
    .fd = 2, .flags = L_F_WR | L_F_UNBUF | L_F_STATIC,
    .buf = NULL, .cap = 0, .rpos = 0, .rlen = 0, .wlen = 0,
    .pushback = 0, .next = NULL, .owns_buf = 0
};
static struct asm_FILE L_stdout_file = {
    .fd = 1, .flags = L_F_WR | L_F_LINE | L_F_STATIC,
    .buf = L_stdout_buf, .cap = sizeof L_stdout_buf,
    .rpos = 0, .rlen = 0, .wlen = 0,
    .pushback = 0, .next = &L_stderr_file, .owns_buf = 0
};
static struct asm_FILE L_stdin_file = {
    .fd = 0, .flags = L_F_RD | L_F_STATIC,
    .buf = L_stdin_buf, .cap = sizeof L_stdin_buf,
    .rpos = 0, .rlen = 0, .wlen = 0,
    .pushback = 0, .next = &L_stdout_file, .owns_buf = 0
};

/* The public handles and the list used by fflush(NULL). */
ASM_LIBC(FILE) *ASM_LIBC(stdin)  = &L_stdin_file;
ASM_LIBC(FILE) *ASM_LIBC(stdout) = &L_stdout_file;
ASM_LIBC(FILE) *ASM_LIBC(stderr) = &L_stderr_file;

static struct asm_FILE *L_files = &L_stdin_file;

/*==============================================================================
 * Low-level descriptor I/O
 *============================================================================*/

static long L_write_fd(int fd, const void *buf, size_t n) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t off = 0;
    while (off < n) {
        long r = ASM_LIBC(sys_write)(fd, p + off, n - off);
        if (r == -4) continue;                      /* EINTR */
        if (r <= 0) return -1;
        off += (size_t)r;
    }
    return (long)n;
}

/* One-shot read used by the buffered and the unbuffered path. */
static long L_read_fd(int fd, void *buf, size_t n) {
    long r;
    do {
        r = ASM_LIBC(sys_read)(fd, buf, n);
    } while (r == -4);
    return r;
}

static int L_flush_write(struct asm_FILE *f) {
    if (f->wlen != 0) {
        if (L_write_fd(f->fd, f->buf, f->wlen) < 0) {
            f->flags |= L_F_ERR;
            f->wlen = 0;
            return -1;
        }
        f->wlen = 0;
    }
    return 0;
}

static int L_fill_read(struct asm_FILE *f) {
    long n;

    if (f->rpos < f->rlen) return 0;
    if (L_flush_write(f) < 0) return -1;
    f->rpos = 0;
    f->rlen = 0;
    if (f->buf == NULL || f->cap == 0) return -1;
    n = ASM_LIBC(sys_read)(f->fd, f->buf, f->cap);
    if (n == -4) return L_fill_read(f);
    if (n <= 0) {
        if (n == 0) f->flags |= L_F_EOF;
        else f->flags |= L_F_ERR;
        return -1;
    }
    f->rlen = (size_t)n;
    return 0;
}

static int L_put_byte(struct asm_FILE *f, unsigned char c) {
    if ((f->flags & (L_F_WR | L_F_ERR)) != L_F_WR) {
        f->flags |= L_F_ERR;
        return -1;
    }
    /* Switching from reading to writing discards the read-ahead buffer. */
    f->rpos = f->rlen = 0;

    if ((f->flags & L_F_UNBUF) || f->buf == NULL || f->cap == 0) {
        unsigned char b = c;
        if (L_write_fd(f->fd, &b, 1) < 0) {
            f->flags |= L_F_ERR;
            return -1;
        }
        return (int)c;
    }
    f->buf[f->wlen++] = c;
    if (f->wlen == f->cap ||
        ((f->flags & L_F_LINE) && c == (unsigned char)'\n')) {
        if (L_flush_write(f) < 0) return -1;
    }
    return (int)c;
}

static size_t L_read_bytes(struct asm_FILE *f, void *dst, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    size_t got = 0;

    while (got < n) {
        if (f->pushback) {
            d[got++] = (unsigned char)f->pushback;
            f->pushback = 0;
            f->flags &= ~L_F_EOF;
            continue;
        }
        if (f->rpos < f->rlen) {
            size_t avail = f->rlen - f->rpos;
            size_t take = n - got < avail ? n - got : avail;
            ASM_LIBC(memcpy)(d + got, f->buf + f->rpos, take);
            f->rpos += take;
            got += take;
            continue;
        }
        /* Unbuffered streams and large requests bypass the buffer. */
        if (f->buf == NULL || f->cap == 0 || n - got >= f->cap) {
            long r = L_read_fd(f->fd, d + got, n - got);
            if (r <= 0) {
                if (r == 0) f->flags |= L_F_EOF;
                else f->flags |= L_F_ERR;
                break;
            }
            got += (size_t)r;
            continue;
        }
        if (L_fill_read(f) < 0) break;
    }
    return got;
}

static size_t L_write_bytes(struct asm_FILE *f, const void *src, size_t n) {
    const unsigned char *s = (const unsigned char *)src;
    size_t put = 0;

    if ((f->flags & (L_F_WR | L_F_ERR)) != L_F_WR) {
        f->flags |= L_F_ERR;
        return 0;
    }
    f->rpos = f->rlen = 0;

    if ((f->flags & L_F_UNBUF) || f->buf == NULL || f->cap == 0 ||
        n >= f->cap) {
        if (L_flush_write(f) < 0) return 0;
        if (L_write_fd(f->fd, s, n) < 0) {
            f->flags |= L_F_ERR;
            return 0;
        }
        return n;
    }

    if (f->flags & L_F_LINE) {
        while (put < n) {
            f->buf[f->wlen++] = s[put++];
            if (f->wlen == f->cap || s[put - 1] == (unsigned char)'\n') {
                if (L_flush_write(f) < 0) return put;
            }
        }
        return put;
    }

    while (put < n) {
        size_t room = f->cap - f->wlen;
        size_t take = n - put < room ? n - put : room;
        ASM_LIBC(memcpy)(f->buf + f->wlen, s + put, take);
        f->wlen += take;
        put += take;
        if (f->wlen == f->cap && L_flush_write(f) < 0) return put;
    }
    return put;
}

/*==============================================================================
 * Stream lifecycle
 *============================================================================*/

static int L_parse_mode(const char *mode, int *oflags, unsigned *sflags) {
    unsigned rw = 0, wr = 0;
    int flags = 0;
    const char *p = mode;

    if (mode == NULL || *p == '\0') return -1;
    switch (*p++) {
    case 'r': rw = L_F_RD; flags = L_O_RDONLY; break;
    case 'w': wr = L_F_WR; flags = L_O_WRONLY | L_O_CREAT | L_O_TRUNC; break;
    case 'a': wr = L_F_WR; flags = L_O_WRONLY | L_O_CREAT | L_O_APPEND; break;
    default: return -1;
    }
    for (; *p != '\0'; p++) {
        if (*p == '+') {
            rw = L_F_RD; wr = L_F_WR;
            flags = (flags & ~(L_O_RDONLY | L_O_WRONLY)) | L_O_RDWR;
        } else if (*p == 'b') {
            /* binary is a no-op on POSIX */
        } else if (*p == 'x') {
            flags |= L_O_EXCL;
        } else if (*p == 'e') {
            /* close-on-exec is not represented in the FILE */
        } else {
            return -1;
        }
    }
    *oflags = flags;
    *sflags = rw | wr;
    return 0;
}

static struct asm_FILE *L_new_file(int fd, unsigned flags, size_t bufsize) {
    struct asm_FILE *f;
    unsigned char *buf;

    f = (struct asm_FILE *)ASM_LIBC(malloc)(sizeof *f);
    if (f == NULL) return NULL;
    buf = NULL;
    if (bufsize != 0) {
        buf = (unsigned char *)ASM_LIBC(malloc)(bufsize);
        if (buf == NULL) {
            ASM_LIBC(free)(f);
            return NULL;
        }
    }
    f->fd = fd;
    f->flags = flags;
    f->buf = buf;
    f->cap = bufsize;
    f->rpos = f->rlen = f->wlen = 0;
    f->pushback = 0;
    f->owns_buf = buf != NULL ? 1 : 0;
    f->next = L_files;
    L_files = f;
    return f;
}

ASM_LIBC(FILE) *ASM_LIBC(fopen)(const char *path, const char *mode) {
    int oflags;
    unsigned sflags;
    int fd;
    struct asm_FILE *f;

    if (path == NULL || L_parse_mode(mode, &oflags, &sflags) < 0) {
        ASM_LIBC(errno) = 22;                       /* EINVAL */
        return NULL;
    }
    fd = ASM_LIBC(sys_openat)(L_AT_FDCWD, path, oflags, 0666);
    if (fd < 0) {
        ASM_LIBC(errno) = -fd;
        return NULL;
    }
    f = L_new_file(fd, sflags, L_BUFSIZ);
    if (f == NULL) {
        ASM_LIBC(sys_close)(fd);
        ASM_LIBC(errno) = 12;                       /* ENOMEM */
        return NULL;
    }
    return f;
}

ASM_LIBC(FILE) *ASM_LIBC(fdopen)(int fd, const char *mode) {
    int oflags;
    unsigned sflags;

    if (fd < 0 || L_parse_mode(mode, &oflags, &sflags) < 0) {
        ASM_LIBC(errno) = 22;
        return NULL;
    }
    (void)oflags;
    return L_new_file(fd, sflags, L_BUFSIZ);
}

int ASM_LIBC(fclose)(ASM_LIBC(FILE) *f) {
    struct asm_FILE **pp;
    int rc;

    if (f == NULL) {
        ASM_LIBC(errno) = 22;
        return -1;
    }
    rc = L_flush_write(f);
    if (ASM_LIBC(sys_close)(f->fd) < 0) rc = -1;
    f->fd = -1;
    for (pp = &L_files; *pp != NULL; pp = &(*pp)->next) {
        if (*pp == f) {
            *pp = f->next;
            break;
        }
    }
    if (!(f->flags & L_F_STATIC)) {
        if (f->owns_buf) ASM_LIBC(free)(f->buf);
        ASM_LIBC(free)(f);
    }
    return rc;
}

int ASM_LIBC(remove)(const char *path) {
    int r;

    if (path == NULL) {
        ASM_LIBC(errno) = 22;
        return -1;
    }
    r = ASM_LIBC(sys_unlinkat)(L_AT_FDCWD, path, 0);
    if (r == -21)                                   /* EISDIR */
        r = ASM_LIBC(sys_unlinkat)(L_AT_FDCWD, path, L_AT_REMOVEDIR);
    if (r < 0) {
        ASM_LIBC(errno) = -r;
        return -1;
    }
    return 0;
}

int ASM_LIBC(rename)(const char *oldpath, const char *newpath) {
    int r;

    if (oldpath == NULL || newpath == NULL) {
        ASM_LIBC(errno) = 22;
        return -1;
    }
    r = ASM_LIBC(sys_renameat)(L_AT_FDCWD, oldpath, L_AT_FDCWD, newpath);
    if (r < 0) {
        ASM_LIBC(errno) = -r;
        return -1;
    }
    return 0;
}

/*==============================================================================
 * Basic I/O
 *============================================================================*/

size_t ASM_LIBC(fread)(void *ptr, size_t size, size_t nmemb,
                       ASM_LIBC(FILE) *f) {
    size_t total, got;

    if (f == NULL || ptr == NULL || size == 0 || nmemb == 0) return 0;
    if (nmemb > (size_t)-1 / size) {
        ASM_LIBC(errno) = 34;                       /* ERANGE */
        f->flags |= L_F_ERR;
        return 0;
    }
    total = size * nmemb;
    got = L_read_bytes(f, ptr, total);
    return got / size;
}

size_t ASM_LIBC(fwrite)(const void *ptr, size_t size, size_t nmemb,
                        ASM_LIBC(FILE) *f) {
    size_t total, put;

    if (f == NULL || ptr == NULL || size == 0 || nmemb == 0) return 0;
    if (nmemb > (size_t)-1 / size) {
        ASM_LIBC(errno) = 34;
        f->flags |= L_F_ERR;
        return 0;
    }
    total = size * nmemb;
    put = L_write_bytes(f, ptr, total);
    return put / size;
}

int ASM_LIBC(fgetc)(ASM_LIBC(FILE) *f) {
    unsigned char c;
    if (f == NULL) return L_EOF;
    return L_read_bytes(f, &c, 1) == 1 ? (int)c : L_EOF;
}

int ASM_LIBC(getc)(ASM_LIBC(FILE) *f) {
    return ASM_LIBC(fgetc)(f);
}

int ASM_LIBC(getchar)(void) {
    return ASM_LIBC(fgetc)(ASM_LIBC(stdin));
}

int ASM_LIBC(fputc)(int c, ASM_LIBC(FILE) *f) {
    if (f == NULL) return L_EOF;
    return L_put_byte(f, (unsigned char)c);
}

int ASM_LIBC(putc)(int c, ASM_LIBC(FILE) *f) {
    return ASM_LIBC(fputc)(c, f);
}

int ASM_LIBC(putchar)(int c) {
    return ASM_LIBC(fputc)(c, ASM_LIBC(stdout));
}

int ASM_LIBC(ungetc)(int c, ASM_LIBC(FILE) *f) {
    if (f == NULL || c == L_EOF) return L_EOF;
    f->pushback = (unsigned char)c;
    f->flags &= ~L_F_EOF;
    return (unsigned char)c;
}

char *ASM_LIBC(fgets)(char *s, int n, ASM_LIBC(FILE) *f) {
    int i = 0;

    if (s == NULL || f == NULL || n <= 0) return NULL;
    if (n == 1) {
        s[0] = '\0';
        return s;
    }
    while (i < n - 1) {
        int c = ASM_LIBC(fgetc)(f);
        if (c == L_EOF) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (i == 0) return NULL;
    s[i] = '\0';
    return s;
}

int ASM_LIBC(fputs)(const char *s, ASM_LIBC(FILE) *f) {
    size_t n;
    if (s == NULL || f == NULL) return L_EOF;
    n = ASM_LIBC(strlen)(s);
    return L_write_bytes(f, s, n) == n ? 0 : L_EOF;
}

int ASM_LIBC(puts)(const char *s) {
    if (ASM_LIBC(fputs)(s, ASM_LIBC(stdout)) == L_EOF) return L_EOF;
    return ASM_LIBC(fputc)('\n', ASM_LIBC(stdout)) == '\n' ? 0 : L_EOF;
}

int ASM_LIBC(fflush)(ASM_LIBC(FILE) *f) {
    struct asm_FILE *p;

    if (f != NULL) return L_flush_write(f);
    for (p = L_files; p != NULL; p = p->next) {
        if (p->fd >= 0 && (p->flags & L_F_WR) && L_flush_write(p) < 0)
            return L_EOF;
    }
    return 0;
}

/*==============================================================================
 * Positioning and status
 *============================================================================*/

static int L_seek_adjust(struct asm_FILE *f) {
    if (L_flush_write(f) < 0) return -1;
    if (f->rpos < f->rlen) {
        if (ASM_LIBC(sys_lseek)(f->fd, -(long)(f->rlen - f->rpos),
                               L_SEEK_CUR) < 0)
            return -1;
        f->rpos = f->rlen = 0;
    }
    if (f->pushback) {
        if (ASM_LIBC(sys_lseek)(f->fd, -1, L_SEEK_CUR) < 0) return -1;
        f->pushback = 0;
    }
    return 0;
}

int ASM_LIBC(fseek)(ASM_LIBC(FILE) *f, long offset, int whence) {
    if (f == NULL) return -1;
    if (L_seek_adjust(f) < 0) return -1;
    if (ASM_LIBC(sys_lseek)(f->fd, offset, whence) < 0) {
        f->flags |= L_F_ERR;
        return -1;
    }
    f->flags &= ~L_F_EOF;
    return 0;
}

long ASM_LIBC(ftell)(ASM_LIBC(FILE) *f) {
    long pos;

    if (f == NULL || L_flush_write(f) < 0) return -1;
    pos = ASM_LIBC(sys_lseek)(f->fd, 0, L_SEEK_CUR);
    if (pos < 0) return -1;
    pos -= (long)(f->rlen - f->rpos);
    if (f->pushback) pos -= 1;
    return pos;
}

void ASM_LIBC(rewind)(ASM_LIBC(FILE) *f) {
    if (f == NULL) return;
    (void)ASM_LIBC(fseek)(f, 0, L_SEEK_SET);
    f->flags &= ~L_F_ERR;
}

int ASM_LIBC(feof)(ASM_LIBC(FILE) *f) {
    return f != NULL && (f->flags & L_F_EOF) != 0;
}

int ASM_LIBC(ferror)(ASM_LIBC(FILE) *f) {
    return f != NULL && (f->flags & L_F_ERR) != 0;
}

void ASM_LIBC(clearerr)(ASM_LIBC(FILE) *f) {
    if (f != NULL) f->flags &= ~(L_F_EOF | L_F_ERR);
}

int ASM_LIBC(fileno)(ASM_LIBC(FILE) *f) {
    return f != NULL ? f->fd : -1;
}

/*==============================================================================
 * Buffering control
 *============================================================================*/

int ASM_LIBC(setvbuf)(ASM_LIBC(FILE) *f, char *buf, int mode, size_t size) {
    unsigned char *newbuf = (unsigned char *)buf;

    if (f == NULL || mode < L_IOFBF || mode > L_IONBF) return -1;
    if (L_flush_write(f) < 0) return -1;

    if (mode == L_IONBF) {
        newbuf = NULL;
        size = 0;
    } else if (newbuf == NULL) {
        size = size != 0 ? size : L_BUFSIZ;
        newbuf = (unsigned char *)ASM_LIBC(malloc)(size);
        if (newbuf == NULL) return -1;
    }

    if (f->owns_buf && f->buf != NULL) ASM_LIBC(free)(f->buf);
    f->buf = newbuf;
    f->cap = size;
    f->rpos = f->rlen = f->wlen = 0;
    f->owns_buf = (buf == NULL && mode != L_IONBF) ? 1 : 0;
    f->flags &= ~(L_F_LINE | L_F_UNBUF);
    if (mode == L_IOLBF) f->flags |= L_F_LINE;
    if (mode == L_IONBF) f->flags |= L_F_UNBUF;
    return 0;
}

void ASM_LIBC(setbuf)(ASM_LIBC(FILE) *f, char *buf) {
    (void)ASM_LIBC(setvbuf)(f, buf, buf != NULL ? L_IOFBF : L_IONBF, L_BUFSIZ);
}

/*==============================================================================
 * Formatted output and diagnostics
 *============================================================================*/

int ASM_LIBC(vfprintf)(ASM_LIBC(FILE) *f, const char *fmt, va_list ap) {
    va_list a;
    char *buf;
    int n;

    if (f == NULL || fmt == NULL) return -1;
    va_copy(a, ap);
    n = ASM_LIBC(vsnprintf)(NULL, 0, fmt, a);
    va_end(a);
    if (n < 0) return -1;

    buf = (char *)ASM_LIBC(malloc)((size_t)n + 1);
    if (buf == NULL) {
        ASM_LIBC(errno) = 12;
        return -1;
    }
    va_copy(a, ap);
    ASM_LIBC(vsnprintf)(buf, (size_t)n + 1, fmt, a);
    va_end(a);

    if (L_write_bytes(f, buf, (size_t)n) != (size_t)n) {
        ASM_LIBC(free)(buf);
        return -1;
    }
    ASM_LIBC(free)(buf);
    return n;
}

int ASM_LIBC(fprintf)(ASM_LIBC(FILE) *f, const char *fmt, ...) {
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = ASM_LIBC(vfprintf)(f, fmt, ap);
    va_end(ap);
    return r;
}

void ASM_LIBC(perror)(const char *s) {
    const char *msg = ASM_LIBC(strerror)(ASM_LIBC(errno));
    if (s != NULL && *s != '\0') {
        ASM_LIBC(fputs)(s, ASM_LIBC(stderr));
        ASM_LIBC(fputs)(": ", ASM_LIBC(stderr));
    }
    ASM_LIBC(fputs)(msg, ASM_LIBC(stderr));
    ASM_LIBC(fputc)('\n', ASM_LIBC(stderr));
}
