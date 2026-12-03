/*==============================================================================
 * compat_errno.c - __errno_location for the standard-name archive
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * Built only into build/libasmlib_libc.a. glibc-style headers spell errno as
 * (*__errno_location()), so a freestanding program that includes them needs
 * this accessor even though the archive's errno is an ordinary global (there is
 * no thread pointer to make it TLS).
 *============================================================================*/

#include "libc/portable.h"

int *__errno_location(void) {
    return &ASM_LIBC(errno);
}
