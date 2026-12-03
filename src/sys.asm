;==============================================================================
; sys.asm - thin raw-syscall wrappers (Linux x86-64) for the OS allocators
;------------------------------------------------------------------------------
; These are the only platform-specific routines in the library. They give the
; arena and the malloc-style allocator a way to obtain memory from the kernel
; without any libc involvement:
;
;   void *asm_sys_mmap  (size_t size);                 -> page-aligned or NULL
;   int   asm_sys_munmap(void *ptr, size_t size);      -> 0 or -errno
;   void *asm_sys_alloc (size_t size, void *ctx);      -> arena alloc callback
;   void  asm_sys_free  (void *ptr, size_t size, void *ctx); arena free callback
;
; The kernel preserves the callee-saved registers across `syscall`; rcx and
; r11 are clobbered (both caller-saved), so no extra saving is needed here.
; On a non-Linux or freestanding target these two primitives are replaced by
; the caller's own allocator passed to asm_arena_init_grow().
;==============================================================================

BITS 64
default rel

%include "common.inc"

%define SYS_read    0                   ; read(fd, buf, count)
%define SYS_write   1                   ; write(fd, buf, count)
%define SYS_close   3                   ; close(fd)
%define SYS_lseek   8                   ; lseek(fd, offset, whence)
%define SYS_mmap    9                   ; mmap(addr, len, prot, flags, fd, off)
%define SYS_munmap  11                  ; munmap(addr, len)
%define SYS_getpid  39                  ; getpid()
%define SYS_kill    62                  ; kill(pid, sig)
%define SYS_exit_group 231              ; exit_group(status)
%define SYS_openat  257                 ; openat(dirfd, path, flags, mode)
%define SYS_unlinkat 263                ; unlinkat(dirfd, path, flags)
%define SYS_renameat 264                ; renameat(olddirfd, old, newfd, new)
%define PROT_RW     3                   ; PROT_READ | PROT_WRITE
%define MAP_ANON_PRIV 0x22              ; MAP_PRIVATE | MAP_ANONYMOUS
%define AT_FDCWD    (-100)              ; openat: interpret path from cwd
%define ERR_LIMIT   (-4095)             ; values in [-4095,-1] encode -errno

section .text

;==============================================================================
; void *asm_sys_mmap(size_t size)
;------------------------------------------------------------------------------
; Anonymous private read/write mapping of at least `size` bytes, page aligned,
; zero filled. Returns NULL on failure (errno is not exposed).
;
; Parameters (System V AMD64 ABI):
;   rdi = size (size_t)  - requested mapping length in bytes
; Returns:
;   rax = page-aligned mapping address, or NULL on failure
; Uses / clobbers:
;   reads rdi; writes rax and the caller-saved rcx/r11 (clobbered by syscall);
;   rsi, rdx, r10, r8, r9 carry the remaining mmap(2) arguments
;==============================================================================
global asm_sys_mmap:function            ; export the mmap wrapper as a function
asm_sys_mmap:
    ; ---- argument setup: map the SysV argument into the mmap(2) register ABI ----
    mov     rsi, rdi                    ; rsi = size (mmap length argument)
    xor     edi, edi                    ; rdi = 0 (addr = NULL: kernel chooses address)
    mov     edx, PROT_RW                ; rdx = PROT_READ | PROT_WRITE
    mov     r10d, MAP_ANON_PRIV         ; r10 = MAP_PRIVATE | MAP_ANONYMOUS (4th syscall arg)
    mov     r8, -1                      ; r8 = -1 (fd, ignored for anonymous mappings)
    xor     r9d, r9d                    ; r9 = 0 (file offset)
    mov     eax, SYS_mmap               ; eax = 9 (mmap syscall number)
    ; ---- enter the kernel ----
    syscall                             ; invoke mmap; rax = result, rcx/r11 clobbered
    ; ---- classify the result and return ----
    cmp     rax, ERR_LIMIT              ; is rax inside the [-4095, -1] error range?
    jae     .fail                       ; yes: kernel returned -errno
    ret                                 ; return the mapping address in rax
.fail:
    xor     eax, eax                    ; normalise the error to NULL
    ret                                 ; return NULL

;==============================================================================
; int asm_sys_munmap(void *ptr, size_t size)
;------------------------------------------------------------------------------
; Releases a mapping obtained from asm_sys_mmap. Returns 0 on success.
;
; Parameters (System V AMD64 ABI):
;   rdi = ptr  (void *)  - base address of the mapping
;   rsi = size (size_t)  - length in bytes (must match the original mapping)
; Returns:
;   rax = 0 on success, or -errno on failure
; Uses / clobbers:
;   reads rdi and rsi; writes rax and the caller-saved rcx/r11 (syscall clobbers)
;==============================================================================
global asm_sys_munmap:function          ; export the munmap wrapper as a function
asm_sys_munmap:
    ; ---- issue munmap with rdi = ptr and rsi = size already in place ----
    mov     eax, SYS_munmap             ; eax = 11 (munmap syscall number)
    syscall                             ; invoke munmap; rax = 0 or -errno, rcx/r11 clobbered
    ret                                 ; return the kernel result in rax

;==============================================================================
; long asm_sys_write(int fd, const void *buf, size_t count)
;------------------------------------------------------------------------------
; Raw write(2). Used by the formatted-output (dprintf/printf) layer so it can
; reach a file descriptor without libc. Returns the number of bytes written or
; -errno; a short write is possible, so callers must loop.
;
; Parameters (System V AMD64 ABI):
;   rdi = fd (int)      - file descriptor
;   rsi = buf (void *)  - bytes to write
;   rdx = count (size_t)- byte count
; Returns:
;   rax = bytes written, or -errno
;==============================================================================
global asm_sys_write:function
asm_sys_write:
    mov     eax, SYS_write              ; eax = 1 (write syscall number)
    syscall                             ; rdi/rsi/rdx already hold fd/buf/count
    ret                                 ; return the kernel result in rax

;==============================================================================
; long asm_sys_read(int fd, void *buf, size_t count)
;------------------------------------------------------------------------------
; Raw read(2). Returns the number of bytes read (0 at EOF) or -errno.
;==============================================================================
global asm_sys_read:function
asm_sys_read:
    mov     eax, SYS_read               ; eax = 0 (read syscall number)
    syscall                             ; rdi/rsi/rdx = fd/buf/count
    ret

;==============================================================================
; int asm_sys_close(int fd)
;------------------------------------------------------------------------------
; Raw close(2). Returns 0 or -errno.
;==============================================================================
global asm_sys_close:function
asm_sys_close:
    mov     eax, SYS_close              ; eax = 3 (close syscall number)
    syscall
    ret

;==============================================================================
; long asm_sys_lseek(int fd, long offset, int whence)
;------------------------------------------------------------------------------
; Raw lseek(2). Returns the new offset or -errno.
;==============================================================================
global asm_sys_lseek:function
asm_sys_lseek:
    mov     eax, SYS_lseek              ; eax = 8 (lseek syscall number)
    syscall
    ret

;==============================================================================
; int asm_sys_openat(int dirfd, const char *path, int flags, int mode)
;------------------------------------------------------------------------------
; Raw openat(2). Pass AT_FDCWD (-100) as dirfd for a cwd-relative path.
; Returns a file descriptor or -errno.
;
; The fourth syscall argument travels in r10, not rcx (which `syscall` uses for
; the return address), so the mode is moved there before entering the kernel.
;==============================================================================
global asm_sys_openat:function
asm_sys_openat:
    mov     r10d, ecx                   ; syscall arg4 = mode (from C arg4)
    mov     eax, SYS_openat             ; eax = 257
    syscall
    ret

;==============================================================================
; int asm_sys_unlinkat(int dirfd, const char *path, int flags)
;------------------------------------------------------------------------------
; Raw unlinkat(2); with AT_REMOVEDIR (0x200) it removes an empty directory.
;==============================================================================
global asm_sys_unlinkat:function
asm_sys_unlinkat:
    mov     eax, SYS_unlinkat           ; eax = 263
    syscall
    ret

;==============================================================================
; int asm_sys_renameat(int olddirfd, const char *oldpath,
;                      int newdirfd, const char *newpath)
;==============================================================================
global asm_sys_renameat:function
asm_sys_renameat:
    mov     r10, rcx                    ; syscall arg4 = newpath (from C arg4)
    mov     eax, SYS_renameat           ; eax = 264
    syscall
    ret

;==============================================================================
; int asm_sys_getpid(void)
;==============================================================================
global asm_sys_getpid:function
asm_sys_getpid:
    mov     eax, SYS_getpid             ; eax = 39
    syscall
    ret

;==============================================================================
; int asm_sys_kill(int pid, int sig)
;==============================================================================
global asm_sys_kill:function
asm_sys_kill:
    mov     eax, SYS_kill               ; eax = 62
    syscall
    ret

;==============================================================================
; void asm_sys_exit_group(int status)   (does not return)
;------------------------------------------------------------------------------
; Terminate every thread in the process. Used by exit()/_Exit()/abort().
;==============================================================================
global asm_sys_exit_group:function
asm_sys_exit_group:
    mov     eax, SYS_exit_group         ; eax = 231
    syscall                             ; the kernel never returns
    ud2                                 ; unreachable: trap if it somehow does

;==============================================================================
; void *asm_sys_alloc(size_t size, void *ctx)
;------------------------------------------------------------------------------
; Arena-compatible allocation callback. `ctx` is unused: an anonymous mmap
; needs no backing-allocator context.
;
; Parameters (System V AMD64 ABI):
;   rdi = size (size_t)  - requested allocation size in bytes
;   rsi = ctx  (void *)  - ignored
; Returns:
;   rax = page-aligned mapping address, or NULL on failure (see asm_sys_mmap)
; Uses / clobbers:
;   tail-calls asm_sys_mmap with rdi forwarded; rsi is overwritten there and
;   the callee's clobbers (rax, rcx, r11) apply
;==============================================================================
global asm_sys_alloc:function           ; export the arena alloc callback as a function
asm_sys_alloc:
    jmp     asm_sys_mmap                ; tail-call mmap; rdi = size already

;==============================================================================
; void asm_sys_free(void *ptr, size_t size, void *ctx)
;------------------------------------------------------------------------------
; Arena-compatible free callback. `ctx` is unused; the whole mapping is
; released with munmap(2).
;
; Parameters (System V AMD64 ABI):
;   rdi = ptr  (void *)  - base address of the mapping
;   rsi = size (size_t)  - length in bytes
;   rdx = ctx  (void *)  - ignored
; Returns:
;   nothing (the void return value is unused; munmap's status is dropped)
; Uses / clobbers:
;   tail-calls asm_sys_munmap with rdi/rsi forwarded; rdx is ignored and the
;   callee's clobbers (rax, rcx, r11) apply
;==============================================================================
global asm_sys_free:function            ; export the arena free callback as a function
asm_sys_free:
    jmp     asm_sys_munmap              ; tail-call munmap; rdi = ptr, rsi = size already

;==============================================================================
; int asm_arena_init_mmap(asm_arena *a, size_t chunk_size)
;------------------------------------------------------------------------------
; Growable arena whose chunks come straight from the kernel via anonymous mmap.
; No libc, no caller-supplied allocator. Linux x86-64 only (this module is the
; sole OS boundary); the arena itself lives in arena.asm and pulls no syscalls.
;
; Parameters (System V AMD64 ABI):
;   rdi = a (asm_arena *)  - arena to initialise
;   rsi = chunk_size (size_t)  - default chunk size, clamped up to 4096
; Returns:
;   rax = 0 on success, -1 if a is NULL
; Uses / clobbers:
;   Reads rdi, rsi; writes rax, rcx, rdx, r8, r9; tail-calls asm_arena_init_grow.
;==============================================================================
extern asm_arena_init_grow
global asm_arena_init_mmap:function
asm_arena_init_mmap:
    ; ---- wire up the anonymous-mmap backend ----
    mov     r8, rsi                     ; chunk_size
    xor     ecx, ecx                    ; ctx = NULL
    lea     rsi, [rel asm_sys_alloc]    ; alloc callback
    lea     rdx, [rel asm_sys_free]     ; free callback
    jmp     asm_arena_init_grow         ; tail-call the growable initialiser

GNU_STACK_NOTE                          ; emit the non-executable .note.GNU-stack section
