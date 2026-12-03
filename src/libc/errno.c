/*==============================================================================
 * errno.c - the asmlib error number
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * A libc-compatible errno. On native targets it is thread-local, matching the
 * C/POSIX requirement that errno be per-thread; on wasm32 (which may be built
 * without the atomics/TLS features) it is an ordinary global.
 *
 * The asm_* / standard-name spelling is selected by portable.h exactly like
 * every other routine in src/libc.
 *============================================================================*/

#include "portable.h"

ASMLIB_TLS int ASM_LIBC(errno);

/* glibc-compatible accessor. The standard-name build can therefore be used by
 * code that reaches errno through __errno_location(). */
int *ASM_LIBC(errno_location)(void) {
    return &ASM_LIBC(errno);
}
