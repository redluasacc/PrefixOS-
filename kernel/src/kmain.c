#include "kernel.h"
#include "cmd.h"
#include "io.h"
#include "logo.h"

extern void idt_init(void);
extern void fs_seed_defaults(void);

static void boot_summary(void) {
    uint64_t total = 0, used = 0, free_kb = 0;
    pmm_stats(&total, &used, &free_kb);
    uint32_t nodes = 0, bytes = 0, cap = 0;
    fs_stats(&nodes, &bytes, &cap);
    uint32_t load = 0;
    cpu_stats(&load);
    klog("LOG", "system: %d task(s) runnable, load %u%%, heap %u KiB of %u KiB",
         sched_count_running(), (unsigned)load,
         (unsigned)(heap_used() / 1024), (unsigned)(heap_size() / 1024));
}

void kmain(void) {

    term_init();
    term_show_cursor(0);
    term_reset_attr();
    term_write(PREFIXOS_LOGO);
    term_printf("\n  PrefixOS Loading... please wait\n\n");

    klog_clear();
    klog("LOG", "PrefixKernel %s \"%s\" (%s) starting", OS_VERSION, OS_CODENAME, OS_ARCH);
    klog("LOG", "boot: stage2 handoff at 0x10000, A20 enabled, kernel image loaded");
    char disp[96];
    term_display_info(disp, sizeof(disp));
    klog("LOG", "console: %s, COM1 serial mirror 115200", disp);


    heap_init();
    klog("LOG", "heap: kernel heap ready (%u MiB)", (unsigned)(heap_size() / (1024 * 1024)));
    pmm_init();
    uint64_t total = 0, used = 0, free_kb = 0;
    pmm_stats(&total, &used, &free_kb);
    klog("LOG", "pmm: %llu KiB usable, %llu KiB used, %llu KiB free",
         (unsigned long long)total, (unsigned long long)used, (unsigned long long)free_kb);
    vmm_init();
    klog("LOG", "vmm: 4-level paging active, first 4 GiB identity mapped (2 MiB pages)");
    int vmm_ok = vmm_test();
    klog(vmm_ok ? "OK" : "ERR", "vmm: map/write/read/unmap self-test %s", vmm_ok ? "PASSED" : "FAILED");


    kbd_init();
    klog("LOG", "kbd: PS/2 keyboard controller initialized");
    mouse_init();
    klog("LOG", "mouse: PS/2 auxiliary (external/legacy USB) mouse initialized");
    kbd_flush();
    timer_init();
    klog("LOG", "timer: PIT channel 0 running at %d Hz", TIMER_HZ);
    idt_init();
    klog("LOG", "idt: 256 gates installed, PIC remapped to 0x20/0x28");
    klog("LOG", "irq: IRQ0 timer and IRQ1 keyboard enabled");
    syscall_report();
    sched_init();
    klog("LOG", "sched: round-robin scheduler ready (5 tick quantum), pid 1 shell");


    task_sleep_ms(350);


    klog("LOG", "ata: probing primary master IDE disk");
    ata_init();
    char disk[96];
    ata_info(disk, sizeof(disk));
    if (ata_present()) {
        klog("OK", "ata: %s", disk);
    } else {
        klog("WARN", "ata: no primary master disk; using RAM file system only");
    }
    fs_init();
    klog("LOG", "fs: PrefixFS RAM file system initialized, root node ready");
    fs_seed_defaults();
    if (ata_present()) {
        int lr = fs_load_disk();
        if (lr == 0) klog("OK", "fs: loaded installed PrefixFS snapshot from /dev/hda");
        else klog("LOG", "fs: no installed PrefixFS snapshot, using seeded RAM file system");
    }
    uint32_t nodes = 0, bytes = 0, cap = 0;
    fs_stats(&nodes, &bytes, &cap);
    klog("LOG", "fs: %u nodes in use, %u bytes of file data", (unsigned)nodes, (unsigned)bytes);


    klog("LOG", "net: initializing RTL8139, IPv4, ARP, ICMP, UDP, TCP and HTTP");
    net_init();
    if (net_present()) {
        if (net_has_ip()) klog("OK", "net: link ready, IPv4 %s", net_ip_str());
        else klog("WARN", "net: RTL8139 ready but no DHCP lease; run 'dhcp' manually");
    }


    int pid;
    pid = task_create("kworker", kworker_task);
    if (pid > 0) klog("LOG", "task: created kworker (pid %d)", pid);
    pid = task_create("idle", idle_task);
    if (pid > 0) klog("LOG", "task: created idle (pid %d)", pid);
    pid = task_create("clock", clock_task);
    if (pid > 0) klog("LOG", "task: created clock (pid %d)", pid);

    boot_summary();
    klog("OK", "boot: %s %s \"%s\" (%s) ready", OS_NAME, OS_VERSION, OS_CODENAME, OS_ARCH);
    klog("LOG", "shell: starting PrefixShell, login with root / prefix");


    shell_run();

    for (;;) { hlt(); }
}
