#include "kernel.h"
#include "regs.h"
#include "syscall.h"

void syscall_report(void) {
    static const char *const names[] = {
        "SYS_WRITE", "SYS_READ", "SYS_EXIT", "SYS_ALLOC", "SYS_FREE",
        "SYS_GETPID", "SYS_YIELD", "SYS_TASK_CREATE", "SYS_FS_READ",
        "SYS_FS_WRITE", "SYS_TIME", "SYS_SLEEP", "SYS_FS_DELETE", "SYS_FS_LIST"
    };
    for (int i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++)
        klog("LOG", "syscall: int 0x80 %2d = %s registered", i + 1, names[i]);
}

long syscall_dispatch(regs_t *r) {
    long n = (long)r->rax;
    uint64_t a1 = r->rdi, a2 = r->rsi, a3 = r->rdx, a4 = r->r10;

    switch (n) {
    case SYS_WRITE: {
        int fd = (int)a1;
        const char *buf = (const char *)a2;
        size_t len = (size_t)a3;
        if (!buf) return -1;
        if (fd == 1 || fd == 2) {
            for (size_t i = 0; i < len; i++) term_putc(buf[i]);
            return (long)len;
        }
        return -1;
    }
    case SYS_READ: {
        char *buf = (char *)a2;
        size_t len = (size_t)a3;
        if (!buf || len == 0) return 0;
        int k = kbd_getkey();
        if (k < 0) return 0;
        buf[0] = (char)k;
        return 1;
    }
    case SYS_EXIT: {
        if (current_task == 0) { shell_force_login = 1; return 0; }
        task_exit();
        return 0;
    }
    case SYS_ALLOC:
        return (long)(uintptr_t)kmalloc((size_t)a1);
    case SYS_FREE:
        return 0;
    case SYS_GETPID:
        return (current_task >= 0) ? tasks[current_task].pid : 0;
    case SYS_YIELD:
        sched_yield();
        return 0;
    case SYS_TASK_CREATE:
        if (a1 && a2) return task_create((const char *)a1, (void (*)(void))a2);
        return -1;
    case SYS_FS_READ:
        return fs_read_file((const char *)a1, (void *)a2, (size_t)a3, 0);
    case SYS_FS_WRITE:
        return fs_write_file((const char *)a1, (const void *)a2, (size_t)a3, 0);
    case SYS_TIME:
        return (long)now_epoch();
    case SYS_SLEEP:
        task_sleep_ms((uint32_t)a1);
        return 0;
    case SYS_FS_DELETE:
        return fs_remove((const char *)a1);
    case SYS_FS_LIST:
        return fs_list((const char *)a1, (char *)a2, (size_t)a3);
    default:
        (void)a4;
        return -38;
    }
}
