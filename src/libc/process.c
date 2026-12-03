/*==============================================================================
 * process.c - atexit/exit and abort
 *------------------------------------------------------------------------------
 * SPDX-License-Identifier: MIT
 *
 * The freestanding process-exit half of <stdlib.h>. The syscall wrappers are
 * referenced weakly, so this translation unit also links on targets that do
 * not provide them (wasm32, bare metal); there, exit() runs the callbacks and
 * then traps instead of terminating through the kernel.
 *============================================================================*/

#include <stddef.h>

#include "portable.h"

#define L_ATEXIT_MAX 64

extern void ASM_LIBC(sys_exit_group)(int status) __attribute__((weak));
extern int  ASM_LIBC(sys_getpid)(void) __attribute__((weak));
extern int  ASM_LIBC(sys_kill)(int pid, int sig) __attribute__((weak));
extern int  ASM_LIBC(fflush)(ASM_LIBC(FILE) *f) __attribute__((weak));

static void (*L_exit_handlers[L_ATEXIT_MAX])(void);
static size_t L_exit_count;

static void (*L_quick_handlers[L_ATEXIT_MAX])(void);
static size_t L_quick_count;

static void L_terminate(int status) __attribute__((noreturn));

static void L_terminate(int status) {
    if (ASM_LIBC(sys_exit_group) != NULL) {
        ASM_LIBC(sys_exit_group)(status);
        __builtin_unreachable();
    }
    __builtin_trap();
}

int ASM_LIBC(atexit)(void (*fn)(void)) {
    if (fn == NULL || L_exit_count == L_ATEXIT_MAX) return -1;
    L_exit_handlers[L_exit_count++] = fn;
    return 0;
}

int ASM_LIBC(at_quick_exit)(void (*fn)(void)) {
    if (fn == NULL || L_quick_count == L_ATEXIT_MAX) return -1;
    L_quick_handlers[L_quick_count++] = fn;
    return 0;
}

void ASM_LIBC(exit)(int status) {
    while (L_exit_count != 0)
        L_exit_handlers[--L_exit_count]();
    /* exit() flushes every output stream; _Exit()/quick_exit() do not. */
    if (ASM_LIBC(fflush) != NULL)
        (void)ASM_LIBC(fflush)(NULL);
    L_terminate(status);
}

void ASM_LIBC(quick_exit)(int status) {
    while (L_quick_count != 0)
        L_quick_handlers[--L_quick_count]();
    L_terminate(status);
}

void ASM_LIBC(_Exit)(int status) {
    L_terminate(status);
}

void ASM_LIBC(abort)(void) {
    /* Raise SIGABRT first, matching libc, then guarantee termination even if
     * the signal is blocked or ignored. */
    if (ASM_LIBC(sys_kill) != NULL && ASM_LIBC(sys_getpid) != NULL)
        ASM_LIBC(sys_kill)(ASM_LIBC(sys_getpid)(), 6);
    __builtin_trap();
    __builtin_unreachable();
}
