/*==============================================================================
 * string_extra.c - the remaining ISO C / POSIX string interface
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * Fills in the string routines that are not part of the hand-written
 * memory/string hot path: the unbounded copy/append pair, allocating
 * duplicates, tokenisers, collation and error/signal messages. Like the rest of
 * src/libc it is freestanding C: the only external dependency is the library's
 * own allocator, so it works on x86-64, AArch64 and wasm32 alike.
 *
 *   char  *strcpy (char *dst, const char *src);
 *   char  *strcat (char *dst, const char *src);
 *   char  *strdup (const char *s);
 *   char  *strndup(const char *s, size_t n);
 *   char  *strtok (char *s, const char *delim);
 *   char  *strtok_r(char *s, const char *delim, char **saveptr);
 *   char  *strsep(char **stringp, const char *delim);
 *   char  *strerror(int errnum);
 *   int    strerror_r(int errnum, char *buf, size_t buflen);
 *   char  *strsignal(int sig);
 *   int    strcoll(const char *a, const char *b);
 *   size_t strxfrm(char *dst, const char *src, size_t n);
 *============================================================================*/

#include <stddef.h>

#include "portable.h"

/*==============================================================================
 * char *strcpy(char *dst, const char *src)
 *============================================================================*/
char *ASM_LIBC(strcpy)(char *dst, const char *src) {
    char *d = dst;
    while ((*d++ = *src++) != '\0') { }
    return dst;
}

/*==============================================================================
 * char *strcat(char *dst, const char *src)
 *------------------------------------------------------------------------------
 * Append src at the end of dst. The caller guarantees dst has room for both
 * strings plus the NUL (the standard contract).
 *============================================================================*/
char *ASM_LIBC(strcat)(char *dst, const char *src) {
    char *d = dst + ASM_LIBC(strlen)(dst);
    while ((*d++ = *src++) != '\0') { }
    return dst;
}

/*==============================================================================
 * char *strdup(const char *s)
 *------------------------------------------------------------------------------
 * A malloc'd NUL-terminated copy, or NULL when the input is NULL or the
 * allocation fails.
 *============================================================================*/
char *ASM_LIBC(strdup)(const char *s) {
    size_t n;
    char *p;

    if (s == NULL) return NULL;
    n = ASM_LIBC(strlen)(s) + 1;
    p = (char *)ASM_LIBC(malloc)(n);
    if (p == NULL) return NULL;
    ASM_LIBC(memcpy)(p, s, n);
    return p;
}

/*==============================================================================
 * char *strndup(const char *s, size_t n)
 *------------------------------------------------------------------------------
 * A copy of the first n bytes of s, always NUL-terminated. Allocates at most
 * min(strlen(s), n) + 1 bytes.
 *============================================================================*/
char *ASM_LIBC(strndup)(const char *s, size_t n) {
    size_t len;
    char *p;

    if (s == NULL) return NULL;
    len = ASM_LIBC(strnlen)(s, n);
    p = (char *)ASM_LIBC(malloc)(len + 1);
    if (p == NULL) return NULL;
    ASM_LIBC(memcpy)(p, s, len);
    p[len] = '\0';
    return p;
}

/*==============================================================================
 * char *strtok_r(char *s, const char *delim, char **saveptr)
 *------------------------------------------------------------------------------
 * POSIX reentrant tokeniser. The first call passes the string; subsequent calls
 * pass NULL and the same saveptr. Delimiters are skipped, the token is
 * NUL-terminated in place, and saveptr is left pointing just past it.
 *============================================================================*/
char *ASM_LIBC(strtok_r)(char *s, const char *delim, char **saveptr) {
    char *tok;

    if (s == NULL) s = *saveptr;
    if (s == NULL) return NULL;

    /* Skip leading delimiters. */
    while (*s != '\0' && ASM_LIBC(strchr)(delim, *s) != NULL)
        s++;
    if (*s == '\0') {
        *saveptr = s;
        return NULL;
    }

    tok = s;
    while (*s != '\0' && ASM_LIBC(strchr)(delim, *s) == NULL)
        s++;
    if (*s != '\0') {
        *s = '\0';
        *saveptr = s + 1;
    } else {
        *saveptr = s;
    }
    return tok;
}

/*==============================================================================
 * char *strtok(char *s, const char *delim)
 *------------------------------------------------------------------------------
 * Non-reentrant tokeniser built on strtok_r. Not safe for concurrent use,
 * exactly like the standard function.
 *============================================================================*/
char *ASM_LIBC(strtok)(char *s, const char *delim) {
    static char *state;
    return ASM_LIBC(strtok_r)(s, delim, &state);
}

/*==============================================================================
 * char *strsep(char **stringp, const char *delim)
 *------------------------------------------------------------------------------
 * BSD tokeniser: returns the text up to the next delimiter, stores a pointer to
 * the remainder in *stringp, and returns NULL once the input is exhausted.
 * Unlike strtok it does not merge adjacent delimiters (empty fields are
 * returned).
 *============================================================================*/
char *ASM_LIBC(strsep)(char **stringp, const char *delim) {
    char *s = *stringp;
    char *tok;

    if (s == NULL) return NULL;
    tok = s;
    while (*s != '\0') {
        if (ASM_LIBC(strchr)(delim, *s) != NULL) {
            *s = '\0';
            *stringp = s + 1;
            return tok;
        }
        s++;
    }
    *stringp = NULL;
    return tok;
}

/*==============================================================================
 * Error and signal messages
 *------------------------------------------------------------------------------
 * A compact, Linux errno/signal table. It is deliberately ASCII and
 * locale-independent: the library has no locale support, so strerror() always
 * speaks C/POSIX. Unknown values go through a small static buffer.
 *============================================================================*/
static const char *const L_errno_text[] = {
    /*  0 */ "Success",
    /*  1 */ "Operation not permitted",
    /*  2 */ "No such file or directory",
    /*  3 */ "No such process",
    /*  4 */ "Interrupted system call",
    /*  5 */ "Input/output error",
    /*  6 */ "No such device or address",
    /*  7 */ "Argument list too long",
    /*  8 */ "Exec format error",
    /*  9 */ "Bad file descriptor",
    /* 10 */ "No child processes",
    /* 11 */ "Resource temporarily unavailable",
    /* 12 */ "Cannot allocate memory",
    /* 13 */ "Permission denied",
    /* 14 */ "Bad address",
    /* 15 */ "Block device required",
    /* 16 */ "Device or resource busy",
    /* 17 */ "File exists",
    /* 18 */ "Invalid cross-device link",
    /* 19 */ "No such device",
    /* 20 */ "Not a directory",
    /* 21 */ "Is a directory",
    /* 22 */ "Invalid argument",
    /* 23 */ "Too many open files in system",
    /* 24 */ "Too many open files",
    /* 25 */ "Inappropriate ioctl for device",
    /* 26 */ "Text file busy",
    /* 27 */ "File too large",
    /* 28 */ "No space left on device",
    /* 29 */ "Illegal seek",
    /* 30 */ "Read-only file system",
    /* 31 */ "Too many links",
    /* 32 */ "Broken pipe",
    /* 33 */ "Numerical argument out of domain",
    /* 34 */ "Numerical result out of range",
    /* 35 */ "Resource deadlock avoided",
    /* 36 */ "File name too long",
    /* 37 */ "No locks available",
    /* 38 */ "Function not implemented",
    /* 39 */ "Directory not empty",
    /* 40 */ "Too many levels of symbolic links",
    /* 41 */ "No message of desired type",
    /* 42 */ "Identifier removed",
    /* 43 */ "Channel number out of range",
    /* 44 */ "Level 2 not synchronized",
    /* 45 */ "Level 3 halted",
    /* 46 */ "Level 3 reset",
    /* 47 */ "Link number out of range",
    /* 48 */ "Protocol driver not attached",
    /* 49 */ "No CSI structure available",
    /* 50 */ "Level 2 halted",
    /* 51 */ "Invalid exchange",
    /* 52 */ "Invalid request descriptor",
    /* 53 */ "Exchange full",
    /* 54 */ "No anode",
    /* 55 */ "Invalid request code",
    /* 56 */ "Invalid slot",
    /* 57 */ "Bad font file format",
    /* 58 */ "Device not a stream",
    /* 59 */ "No data available",
    /* 60 */ "Timer expired",
    /* 61 */ "Out of streams resources",
    /* 62 */ "Machine is not on the network",
    /* 63 */ "Package not installed",
    /* 64 */ "Object is remote",
    /* 65 */ "Link has been severed",
    /* 66 */ "Advertise error",
    /* 67 */ "Srmount error",
    /* 68 */ "Communication error on send",
    /* 69 */ "Protocol error",
    /* 70 */ "Multihop attempted",
    /* 71 */ "RFS specific error",
    /* 72 */ "Bad message",
    /* 73 */ "Value too large for defined data type",
    /* 74 */ "Name not unique on network",
    /* 75 */ "File descriptor in bad state",
    /* 76 */ "Remote address changed",
    /* 77 */ "Can not access a needed shared library",
    /* 78 */ "Accessing a corrupted shared library",
    /* 79 */ ".lib section in a.out corrupted",
    /* 80 */ "Attempting to link in too many shared libraries",
    /* 81 */ "Cannot exec a shared library directly",
    /* 82 */ "Invalid or incomplete multibyte or wide character",
    /* 83 */ "Interrupted system call should be restarted",
    /* 84 */ "Streams pipe error",
    /* 85 */ "Too many users",
    /* 86 */ "Socket operation on non-socket",
    /* 87 */ "Destination address required",
    /* 88 */ "Message too long",
    /* 89 */ "Protocol wrong type for socket",
    /* 90 */ "Protocol not available",
    /* 91 */ "Protocol not supported",
    /* 92 */ "Socket type not supported",
    /* 93 */ "Operation not supported",
    /* 94 */ "Protocol family not supported",
    /* 95 */ "Address family not supported by protocol",
    /* 96 */ "Address already in use",
    /* 97 */ "Cannot assign requested address",
    /* 98 */ "Network is down",
    /* 99 */ "Network is unreachable",
    /*100 */ "Network dropped connection on reset",
    /*101 */ "Software caused connection abort",
    /*102 */ "Connection reset by peer",
    /*103 */ "No buffer space available",
    /*104 */ "Transport endpoint is already connected",
    /*105 */ "Transport endpoint is not connected",
    /*106 */ "Cannot send after transport endpoint shutdown",
    /*107 */ "Too many references: cannot splice",
    /*108 */ "Connection timed out",
    /*109 */ "Connection refused",
    /*110 */ "Host is down",
    /*111 */ "No route to host",
    /*112 */ "Operation already in progress",
    /*113 */ "Operation now in progress",
    /*114 */ "Stale file handle",
    /*115 */ "Structure needs cleaning",
    /*116 */ "Not a XENIX named type file",
    /*117 */ "No XENIX semaphores available",
    /*118 */ "Is a named type file",
    /*119 */ "Remote I/O error",
    /*120 */ "Disk quota exceeded",
    /*121 */ "No medium found",
    /*122 */ "Wrong medium type",
    /*123 */ "Operation canceled",
    /*124 */ "Required key not available",
    /*125 */ "Key has expired",
    /*126 */ "Key has been revoked",
    /*127 */ "Key was rejected by service",
    /*128 */ "Owner died",
    /*129 */ "State not recoverable",
    /*130 */ "Operation not possible due to RF-kill",
    /*131 */ "Memory page has hardware error",
    /*132 */ "Unknown error 132",
    /*133 */ "Unknown error 133"
};

static const char *const L_signal_text[] = {
    /*  0 */ "Unknown signal",
    /*  1 */ "Hangup",
    /*  2 */ "Interrupt",
    /*  3 */ "Quit",
    /*  4 */ "Illegal instruction",
    /*  5 */ "Trace/breakpoint trap",
    /*  6 */ "Aborted",
    /*  7 */ "Bus error",
    /*  8 */ "Floating point exception",
    /*  9 */ "Killed",
    /* 10 */ "User defined signal 1",
    /* 11 */ "Segmentation fault",
    /* 12 */ "User defined signal 2",
    /* 13 */ "Broken pipe",
    /* 14 */ "Alarm clock",
    /* 15 */ "Terminated",
    /* 16 */ "Stack fault",
    /* 17 */ "Child exited",
    /* 18 */ "Continued",
    /* 19 */ "Stopped (signal)",
    /* 20 */ "Stopped",
    /* 21 */ "Stopped (tty input)",
    /* 22 */ "Stopped (tty output)",
    /* 23 */ "Urgent I/O condition",
    /* 24 */ "CPU time limit exceeded",
    /* 25 */ "File size limit exceeded",
    /* 26 */ "Virtual timer expired",
    /* 27 */ "Profiling timer expired",
    /* 28 */ "Window changed",
    /* 29 */ "I/O possible",
    /* 30 */ "Power failure",
    /* 31 */ "Bad system call"
};

/* Format a small signed integer into buf, returning buf. */
static char *L_itoa(int value, char *buf, size_t cap) {
    char tmp[16];
    size_t n = 0, i = 0;
    unsigned v;

    if (cap == 0) return buf;
    if (value < 0) {
        if (i + 1 < cap) buf[i++] = '-';
        v = (unsigned)(-(value + 1)) + 1u;
    } else {
        v = (unsigned)value;
    }
    if (v == 0) tmp[n++] = '0';
    while (v != 0) { tmp[n++] = (char)('0' + v % 10u); v /= 10u; }
    while (n != 0 && i + 1 < cap) buf[i++] = tmp[--n];
    buf[i] = '\0';
    return buf;
}

static char *L_append(char *dst, size_t cap, size_t *used, const char *src) {
    size_t i = *used;
    while (*src != '\0' && i + 1 < cap)
        dst[i++] = *src++;
    dst[i] = '\0';
    *used = i;
    return dst;
}

char *ASM_LIBC(strerror)(int errnum) {
    static char unknown[32];

    if (errnum >= 0 && (size_t)errnum <
            sizeof(L_errno_text) / sizeof(L_errno_text[0]))
        return (char *)L_errno_text[errnum];
    ASM_LIBC(strcpy)(unknown, "Unknown error ");
    L_itoa(errnum, unknown + 14, sizeof(unknown) - 14);
    return unknown;
}

int ASM_LIBC(strerror_r)(int errnum, char *buf, size_t buflen) {
    const char *msg = ASM_LIBC(strerror)(errnum);
    size_t n;

    if (buf == NULL || buflen == 0) return 22;      /* EINVAL */
    n = ASM_LIBC(strlen)(msg);
    if (n >= buflen) {
        ASM_LIBC(memcpy)(buf, msg, buflen - 1);
        buf[buflen - 1] = '\0';
        return 34;                                   /* ERANGE */
    }
    ASM_LIBC(memcpy)(buf, msg, n + 1);
    return 0;
}

char *ASM_LIBC(strsignal)(int sig) {
    static char unknown[32];
    size_t used = 0;

    if (sig >= 0 && (size_t)sig <
            sizeof(L_signal_text) / sizeof(L_signal_text[0]))
        return (char *)L_signal_text[sig];
    unknown[0] = '\0';
    L_append(unknown, sizeof(unknown), &used, "Unknown signal ");
    L_itoa(sig, unknown + used, sizeof(unknown) - used);
    return unknown;
}

/*==============================================================================
 * int strcoll(const char *a, const char *b)
 *------------------------------------------------------------------------------
 * No locale support: collation is byte order, which is exactly the C locale.
 *============================================================================*/
int ASM_LIBC(strcoll)(const char *a, const char *b) {
    return ASM_LIBC(strcmp)(a, b);
}

/*==============================================================================
 * size_t strxfrm(char *dst, const char *src, size_t n)
 *------------------------------------------------------------------------------
 * Identity transform for the C locale. Copies at most n bytes (NUL included
 * when it fits) and returns the full length of src.
 *============================================================================*/
size_t ASM_LIBC(strxfrm)(char *dst, const char *src, size_t n) {
    size_t len = ASM_LIBC(strlen)(src);

    if (n != 0) {
        size_t copy = len < n - 1 ? len : n - 1;
        ASM_LIBC(memcpy)(dst, src, copy);
        dst[copy] = '\0';
    }
    return len;
}
