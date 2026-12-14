/*
 * knc_rt.S -- Zero-libc, Zero-x87 Linux x86-64/KNC syscall & thread entrypoints
 * Strictly KNC-legal base instructions only; zero x87, zero SSE/AVX.
 */
.section .note.GNU-stack,"",@progbits
.text

.globl _start
.type _start, @function
_start:
    xorl %ebp, %ebp
    movq (%rsp), %rdi          /* argc */
    leaq 8(%rsp), %rsi         /* argv */
    andq $-16, %rsp            /* 16-byte stack alignment */
    call knc_main
    movl %eax, %edi
    movl $231, %eax            /* SYS_exit_group */
    syscall
    ud2

.globl knc_sys_read
.type knc_sys_read, @function
knc_sys_read:
    movl $0, %eax
    syscall
    ret

.globl knc_sys_write
.type knc_sys_write, @function
knc_sys_write:
    movl $1, %eax
    syscall
    ret

.globl knc_sys_close
.type knc_sys_close, @function
knc_sys_close:
    movl $3, %eax
    syscall
    ret

.globl knc_sys_mmap
.type knc_sys_mmap, @function
knc_sys_mmap:
    movq %rcx, %r10            /* Linux syscall arg4 is r10 */
    movl $9, %eax
    syscall
    ret

.globl knc_sys_munmap
.type knc_sys_munmap, @function
knc_sys_munmap:
    movl $11, %eax
    syscall
    ret

.globl knc_sys_madvise
.type knc_sys_madvise, @function
knc_sys_madvise:
    movl $28, %eax             /* SYS_madvise */
    syscall
    ret

.globl knc_sys_nanosleep
.type knc_sys_nanosleep, @function
knc_sys_nanosleep:
    movl $35, %eax
    syscall
    ret

.globl knc_sys_getpid
.type knc_sys_getpid, @function
knc_sys_getpid:
    movl $39, %eax
    syscall
    ret

.globl knc_sys_sysinfo
.type knc_sys_sysinfo, @function
knc_sys_sysinfo:
    movl $99, %eax             /* SYS_sysinfo */
    syscall
    ret

.globl knc_sys_futex
.type knc_sys_futex, @function
knc_sys_futex:
    movq %rcx, %r10
    xorl %r8d, %r8d
    xorl %r9d, %r9d
    movl $202, %eax            /* SYS_futex */
    syscall
    ret

.globl knc_sys_sched_setaffinity
.type knc_sys_sched_setaffinity, @function
knc_sys_sched_setaffinity:
    movl $203, %eax            /* SYS_sched_setaffinity */
    syscall
    ret

.globl knc_sys_clock_gettime
.type knc_sys_clock_gettime, @function
knc_sys_clock_gettime:
    movl $228, %eax            /* SYS_clock_gettime */
    syscall
    ret

.globl knc_sys_exit_group
.type knc_sys_exit_group, @function
knc_sys_exit_group:
    movl $231, %eax
    syscall
    ud2

.globl knc_sys_exit_thread
.type knc_sys_exit_thread, @function
knc_sys_exit_thread:
    movl $60, %eax             /* SYS_exit (single thread) */
    syscall
    ud2

.globl knc_sys_openat
.type knc_sys_openat, @function
knc_sys_openat:
    movq %rcx, %r10
    movl $257, %eax            /* SYS_openat */
    syscall
    ret

/*
 * int64_t knc_sys_clone_thread(void (*fn)(void *), void *stack_top, void *arg)
 *   rdi = fn, rsi = stack_top (16-byte aligned), rdx = arg
 * Stores fn & arg on child's stack before SYS_clone so child never touches parent stack.
 */
.globl knc_sys_clone_thread
.type knc_sys_clone_thread, @function
knc_sys_clone_thread:
    andq $-16, %rsi
    subq $16, %rsi
    movq %rdi, 0(%rsi)         /* child fn */
    movq %rdx, 8(%rsi)         /* child arg */
    /* flags = CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD|CLONE_SYSVSEM = 0x50f00 */
    movl $0x00050f00, %edi
    /* rsi already = child_stack */
    xorl %edx, %edx            /* ptid */
    xorl %r10d, %r10d          /* ctid */
    xorl %r8d, %r8d            /* tls */
    movl $56, %eax             /* SYS_clone */
    syscall
    testq %rax, %rax
    jnz .Lclone_parent
    /* Child thread starts here */
    xorl %ebp, %ebp
    popq %rax                  /* fn */
    popq %rdi                  /* arg */
    call *%rax
    xorl %edi, %edi
    movl $60, %eax             /* SYS_exit */
    syscall
    ud2
.Lclone_parent:
    ret
