#ifndef KNC_RT_H
#define KNC_RT_H

#include <stdint.h>
#include <stddef.h>

/* Pure Linux -nostdlib syscall layer for Intel Xeon Phi KNC (0 x87, 0 libc) */

#define KNC_O_RDONLY    0
#define KNC_O_WRONLY    1
#define KNC_O_RDWR      2
#define KNC_O_CLOEXEC   02000000

#define KNC_PROT_READ   1
#define KNC_PROT_WRITE  2
#define KNC_MAP_SHARED  0x01
#define KNC_MAP_PRIVATE 0x02
#define KNC_MAP_ANON    0x20
#define KNC_MAP_NORESERVE 0x4000
#define KNC_MADV_DONTNEED 4

#define KNC_CLOCK_MONOTONIC 1

#define KNC_FUTEX_WAIT 0
#define KNC_FUTEX_WAKE 1
#define KNC_FUTEX_PRIVATE_FLAG 128

struct knc_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

struct knc_sysinfo {
    int64_t  uptime;
    uint64_t loads[3];
    uint64_t totalram;
    uint64_t freeram;
    uint64_t sharedram;
    uint64_t bufferram;
    uint64_t totalswap;
    uint64_t freeswap;
    uint16_t procs;
    uint16_t pad;
    uint32_t pad2;
    uint64_t totalhigh;
    uint64_t freehigh;
    uint32_t mem_unit;
    uint8_t  _pad_tail[16];
};

int64_t knc_sys_openat(int dirfd, const char *path, int flags, int mode);
int64_t knc_sys_close(int fd);
int64_t knc_sys_read(int fd, void *buf, size_t len);
int64_t knc_sys_write(int fd, const void *buf, size_t len);
void   *knc_sys_mmap(void *addr, size_t len, int prot, int flags, int fd, int64_t off);
int64_t knc_sys_munmap(void *addr, size_t len);
int64_t knc_sys_madvise(void *addr, size_t len, int advice);
int64_t knc_sys_clock_gettime(int clk_id, struct knc_timespec *ts);
int64_t knc_sys_nanosleep(const struct knc_timespec *req, struct knc_timespec *rem);
int64_t knc_sys_futex(volatile uint32_t *uaddr, int op, uint32_t val,
                      const struct knc_timespec *timeout);
int64_t knc_sys_getpid(void);
int64_t knc_sys_sysinfo(struct knc_sysinfo *info);
int64_t knc_sys_sched_setaffinity(int pid, size_t cpusetsize, const void *mask);
int64_t knc_sys_clone_thread(void (*fn)(void *), void *stack_top, void *arg);
void    knc_sys_exit_group(int code) __attribute__((noreturn));
void    knc_sys_exit_thread(int code) __attribute__((noreturn));

/* Live free normal-page GDDR5 memory reported by Linux SYS_sysinfo */
uint64_t knc_free_gddr5_bytes(void);

/* Monotonic clocks */
uint64_t knc_now_us(void);
uint64_t knc_now_ns(void);
void     knc_sleep_us(uint64_t us);

/* Zero-x87 integer logging to fd 2 */
void knc_log_str(const char *s);
void knc_log_u64(uint64_t v);
void knc_log_i64(int64_t v);
void knc_log_hex(uint64_t v);
void knc_log_nl(void);

/* Pure integer memory / string helpers (MVEX-accelerated bulk ops in mvex_mem.S) */
void  knc_memzero(void *dst, size_t n);
void  knc_memcpy_small(void *dst, const void *src, size_t n);
int   knc_memcmp(const void *a, const void *b, size_t n);
size_t knc_strlen(const char *s);
void  knc_strncpy_z(char *dst, const char *src, size_t cap);

/* 12 GiB GDDR5 VRAM Arena Allocator (64-byte aligned slabs) */
int      knc_vram_init(uint64_t budget_bytes);
void    *knc_vram_alloc_perm(size_t bytes);
void    *knc_vram_alloc_media(size_t bytes);
void     knc_vram_reset_media(void);
uint64_t knc_vram_used_bytes(void);

/* Multi-core KNC Worker Pool (raw clone() + futex + affinity across 61 cores) */
#define KNC_MAX_WORKERS 120

typedef void (*knc_work_fn)(uint32_t tid, uint32_t start, uint32_t end, void *ctx);

int      knc_pool_init(uint32_t num_workers);
void     knc_pool_parallel_for(uint32_t total_items, uint32_t grain, knc_work_fn fn, void *ctx);
void     knc_pool_shutdown(void);
uint32_t knc_pool_num_workers(void);

/* Application entry called by _start */
int knc_main(int argc, char **argv);

#endif /* KNC_RT_H */
