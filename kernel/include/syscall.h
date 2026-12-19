#ifndef PREFIX_SYSCALL_H
#define PREFIX_SYSCALL_H

#include <stdint.h>

#define SYS_WRITE      1
#define SYS_READ       2
#define SYS_EXIT       3
#define SYS_ALLOC      4
#define SYS_FREE       5
#define SYS_GETPID     6
#define SYS_YIELD      7
#define SYS_TASK_CREATE 8
#define SYS_FS_READ    9
#define SYS_FS_WRITE   10
#define SYS_TIME       11
#define SYS_SLEEP      12
#define SYS_FS_DELETE  13
#define SYS_FS_LIST    14

static inline long ksyscall0(long n) {
    long ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(n) : "rcx", "r11", "memory");
    return ret;
}
static inline long ksyscall1(long n, long a1) {
    long ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(n), "D"(a1) : "rcx", "r11", "memory");
    return ret;
}
static inline long ksyscall2(long n, long a1, long a2) {
    long ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2) : "rcx", "r11", "memory");
    return ret;
}
static inline long ksyscall3(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(n), "D"(a1), "S"(a2), "d"(a3) : "rcx", "r11", "memory");
    return ret;
}

#endif
