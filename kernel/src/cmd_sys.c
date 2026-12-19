#include "kernel.h"
#include "cmd.h"
#include "io.h"
#include "syscall.h"
#include "logo.h"




int cmd_prefixinfo(int argc, char **argv) {
    (void)argc; (void)argv;
    uint64_t total, used, fr;
    pmm_stats(&total, &used, &fr);
    uint32_t nodes = 0, bytes = 0, cap = 0;
    fs_stats(&nodes, &bytes, &cap);
    uint32_t load = 0; cpu_stats(&load);
    char disk[96]; ata_info(disk, sizeof(disk));
    term_printf("\033[1;36m%s %s \"%s\"\033[0m  (PrefixKernel, x86_64 long mode)\n", OS_NAME, OS_VERSION, OS_CODENAME);
    term_printf("Kernel      : monolithic C kernel with 16/32/64-bit boot entry\n");
    term_printf("CPU         : %s, load %u%% (round-robin, 5-tick quantum)\n", "x86_64", (unsigned)load);
    term_printf("Uptime      : %u seconds (%llu timer ticks at %d Hz)\n", (unsigned)timer_uptime_seconds(), (unsigned long long)timer_ticks(), TIMER_HZ);
    term_printf("Memory      : %llu KiB total, %llu KiB used, %llu KiB free\n",
                (unsigned long long)total, (unsigned long long)used, (unsigned long long)fr);
    term_printf("Kernel heap : %llu KiB used of %llu KiB\n",
                (unsigned long long)(heap_used() / 1024), (unsigned long long)(heap_size() / 1024));
    term_printf("Virtual mem : 4 GiB identity map; 4-level paging; VMM self-test %s\n", vmm_test() ? "PASSED" : "FAILED");
    term_printf("Processes   : %d runnable; current pid %d (%s)\n", sched_count_running(),
                current_task >= 0 ? tasks[current_task].pid : 0, current_task >= 0 ? tasks[current_task].name : "?");
    term_printf("File system : ramfs, %u/%u nodes used, %u bytes of file data\n", (unsigned)nodes, (unsigned)(FS_MAX_NODES - 1), (unsigned)bytes);
    term_printf("Disk        : /dev/hda %s\n", disk);
    char date[16], time[16]; format_datetime(now_epoch(), date, time);
    term_printf("Network     : %s, IP %s, MAC %02x:%02x:%02x:%02x:%02x:%02x\n",
                net_present() ? "RTL8139" : "not present", net_has_ip() ? net_ip_str() : "unassigned",
                0, 0, 0, 0, 0, 0);
    term_printf("Date/time   : %s %s UTC\n", date, time);
    char disp[96]; term_display_info(disp, sizeof(disp));
    term_printf("Display     : %s, ANSI/VT100-style escape sequences\n", disp);
    return 0;
}

int cmd_pfetch(int argc, char **argv) {
    (void)argc; (void)argv;
    static const char *const logo[PREFIXOS_LOGO_LINE_COUNT] = PREFIXOS_LOGO_LINES_INIT;

    uint64_t total = 0, used = 0, free_kb = 0;
    pmm_stats(&total, &used, &free_kb);
    uint32_t load = 0;
    cpu_stats(&load);
    uint32_t nodes = 0, bytes = 0, cap = 0;
    fs_stats(&nodes, &bytes, &cap);
    char disk[96];
    ata_info(disk, sizeof(disk));
    char net[32];
    if (net_present() && net_has_ip()) snprintf(net, sizeof(net), "%s", net_ip_str());
    else if (net_present()) snprintf(net, sizeof(net), "link up, no IP");
    else snprintf(net, sizeof(net), "offline");
    int pkgs = 0;
    int pkg_dir = fs_lookup("/pkg");
    if (pkg_dir >= 0) {
        for (int i = 1; i < FS_MAX_NODES; i++)
            if (fs_nodes[i].used && fs_nodes[i].parent == pkg_dir && fs_nodes[i].type == FS_TYPE_FILE) pkgs++;
    }
    uint32_t secs = timer_uptime_seconds();
    char uptime[32];
    if (secs >= 3600) snprintf(uptime, sizeof(uptime), "%uh %um", secs / 3600, (secs % 3600) / 60);
    else if (secs >= 60) snprintf(uptime, sizeof(uptime), "%um %us", secs / 60, secs % 60);
    else snprintf(uptime, sizeof(uptime), "%us", secs);

    char user_host[64];
    snprintf(user_host, sizeof(user_host), "%s@prefixos", shell_user);
    char kernel[48], cpu[48], mem[48], shellv[32];
    snprintf(kernel, sizeof(kernel), "PrefixKernel %s", OS_VERSION);
    snprintf(cpu, sizeof(cpu), "x86_64 load %u%%", (unsigned)load);
    snprintf(mem, sizeof(mem), "%uM / %uM", (unsigned)(used / 1024), (unsigned)(total / 1024));
    snprintf(shellv, sizeof(shellv), "psh %s", OS_VERSION);

    static const char *labels[9] = {
        NULL, NULL, "OS", "Kernel", "Uptime", "Shell", "CPU", "Memory", "Network"
    };
    const char *values[9];
    char vbuf[9][17];
    values[0] = NULL;
    values[1] = NULL;
    const char *raw[9] = {
        NULL, NULL, "PrefixOS " OS_VERSION, kernel, uptime, shellv, cpu, mem, net
    };
    for (int i = 2; i < 9; i++) {
        strncpy(vbuf[i], raw[i], 16);
        vbuf[i][16] = 0;
        values[i] = vbuf[i];
    }
    char disk_short[18];
    strncpy(disk_short, disk, 17);
    disk_short[17] = 0;

    for (int i = 0; i < PREFIXOS_LOGO_LINE_COUNT; i++) {
        term_printf("\033[1;36m%s\033[0m  ", logo[i]);
        if (i == 0) {
            term_printf("\033[1;32m%s\033[0m", user_host);
        } else if (i == 1) {
            term_printf("\033[1;36m-------------\033[0m");
        } else {
            term_printf("\033[1;36m%-8s\033[0m: %s", labels[i], values[i]);
        }
        term_printf("\n");
    }

    term_printf("\033[1;36m%-8s\033[0m: %s\n", "Disk", disk_short);
    char disp[96]; term_display_info(disp, sizeof(disp));
    term_printf("\033[1;36m%-8s\033[0m: %s\n", "Display", disp);
    term_printf("\033[1;36m%-8s\033[0m: %d installed\n", "Packages", pkgs);
    term_printf("\033[1;36m%-8s\033[0m: %s\n", "Theme", sh_theme_index >= 0 ? sh_theme_name(sh_theme_index) : "dark");
    term_printf("          \033[40m   \033[41m   \033[42m   \033[43m   \033[44m   \033[45m   \033[46m   \033[47m   \033[0m\n");
    return 0;
}

int cmd_pfx(int argc, char **argv) {
    if (argc < 2) {
        term_printf("usage: pfx <command> [arguments]\n");
        term_printf("Run a privileged command as root (PrefixOS replacement for sudo).\n");
        term_printf("Example: pfx pkg install demo\n");
        return 1;
    }
    if (strcmp(argv[1], "pfx") == 0) {
        term_printf("pfx: refusing to run pfx inside pfx\n");
        return 1;
    }
    if (strcmp(shell_user, "root") != 0) {
        term_printf("pfx: permission denied (login as root)\n");
        return 1;
    }
    return shell_execute_args(argc - 1, argv + 1);
}

int cmd_dmesg(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "-c") == 0) {
        klog_clear();
        term_printf("dmesg: boot log cleared\n");
        return 0;
    }
    klog_dump();
    return 0;
}




int cmd_reboot(int argc, char **argv) {
    (void)argc; (void)argv;
    term_printf("Rebooting PrefixOS...\n");
    task_sleep_ms(250);
    cli();
    for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) break;
    outb(0x64, 0xFE);
    outb(0xCF9, 0x06);
    for (;;) { cli(); hlt(); }
    return 0;
}

int cmd_shutdown(int argc, char **argv) {
    (void)argc; (void)argv;
    term_printf("Powering off PrefixOS...\n");
    task_sleep_ms(150);
    cli();
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    for (;;) { cli(); hlt(); }
    return 0;
}

int cmd_halt(int argc, char **argv) {
    (void)argc; (void)argv;
    term_printf("System halted. Close the VM or press reset.\n");
    for (;;) { cli(); hlt(); }
    return 0;
}

int cmd_clear(int argc, char **argv) {
    (void)argc; (void)argv;
    sh_clear_screen();
    return 0;
}

int cmd_reset(int argc, char **argv) {
    (void)argc; (void)argv;
    sh_layout_mode = 0;
    sh_set_theme("dark");
    sh_clear_screen();
    term_printf("Terminal reset: theme dark, layout full.\n");
    return 0;
}




int cmd_history(int argc, char **argv) {
    (void)argc; (void)argv;
    for (int i = 0; i < sh_history_count(); i++) term_printf("%4d  %s\n", i + 1, sh_history_get(i));
    return 0;
}

int cmd_env(int argc, char **argv) {
    (void)argc; (void)argv;

    static const char *known[] = { "USER", "HOME", "SHELL", "PATH", "EDITOR", "TERM", "PKG_REPO", "THEME", "LANG", "PWD", "OLDPWD", "?", NULL };
    for (int i = 0; known[i]; i++) {
        char v[192];
        if (sh_getenv(known[i], v, sizeof(v))) term_printf("%s=%s\n", known[i], v);
    }
    return 0;
}

int cmd_set(int argc, char **argv) {
    if (argc == 1) return cmd_env(0, NULL);
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (!eq) { term_printf("set: expected NAME=VALUE (got '%s')\n", argv[i]); return 1; }
        *eq = 0;
        if (!argv[i][0]) { term_printf("set: empty variable name\n"); return 1; }
        sh_setenv(argv[i], eq + 1);
        *eq = '=';
    }
    return 0;
}

int cmd_export(int argc, char **argv) { return cmd_set(argc, argv); }

int cmd_unset(int argc, char **argv) {
    for (int i = 1; i < argc; i++) sh_unsetenv(argv[i]);
    return 0;
}

int cmd_alias(int argc, char **argv) {
    if (argc == 1) {
        for (int i = 0; i < sh_alias_count(); i++) term_printf("%s=%s\n", sh_alias_name(i), sh_alias_value(i));
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (!eq) {
            term_printf("usage: alias name=command...\n");
            return 1;
        }
        *eq = 0;
        if (!argv[i][0]) { term_printf("alias: empty name\n"); *eq = '='; return 1; }
        sh_add_alias(argv[i], eq + 1);
        *eq = '=';
    }
    return 0;
}

int cmd_unalias(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: unalias name...\n"); return 1; }
    int rc = 0;
    for (int i = 1; i < argc; i++) if (sh_remove_alias(argv[i]) != 0) { term_printf("unalias: %s: not found\n", argv[i]); rc = 1; }
    return rc;
}




static const char *state_name(int s) {
    switch (s) { case 0: return "unused"; case 1: return "ready"; case 2: return "running"; case 3: return "dead"; default: return "?"; }
}

int cmd_ps(int argc, char **argv) {
    (void)argc; (void)argv;
    term_printf("  PID  NAME                 STATE     TICKS   WAIT\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        if (!tasks[i].used) continue;
        term_printf("  %3d  %-20s %-9s %6llu   %s%s\n", tasks[i].pid, tasks[i].name, state_name(tasks[i].state),
                    (unsigned long long)tasks[i].runtime_ticks, tasks[i].waiting ? "hlt" : "run", i == current_task ? " *" : "");
    }
    return 0;
}

int cmd_kill(int argc, char **argv) {
    int argi = 1;
    if (argi < argc && strcmp(argv[argi], "-9") == 0) argi++;
    if (argi >= argc) { term_printf("usage: kill [-9] pid\n"); return 1; }
    int pid = atoi(argv[argi]);
    if (pid == 1) { term_printf("kill: pid 1 (shell) cannot be killed from the shell\n"); return 1; }
    if (sched_kill(pid) != 0) { term_printf("kill: (%d) - No such process\n", pid); return 1; }
    term_printf("killed pid %d\n", pid);
    return 0;
}

int cmd_top(int argc, char **argv) {
    (void)argc; (void)argv;
    int r = app_top();
    sh_clear_screen();
    return r;
}




int cmd_theme(int argc, char **argv) {
    if (argc < 2) { sh_show_theme(); return 0; }
    if (sh_set_theme(argv[1]) < 0) {
        term_printf("theme: unknown theme '%s'. Available:", argv[1]);
        for (int i = 0; i < sh_theme_count(); i++) term_printf(" %s", sh_theme_name(i));
        term_printf("\n");
        return 1;
    }
    term_printf("Theme set to %s.\n", sh_theme_name(sh_theme_index));
    if (shell_logged_in) { ui_update_status(); sh_refresh_panes(); }
    return 0;
}

int cmd_font(int argc, char **argv) {
    (void)argc; (void)argv;
    char disp[96]; term_display_info(disp, sizeof(disp));
    term_printf("Display: %s.\n", disp);
    if (term_fb_active())
        term_printf("font: embedded CP437 8x16 glyphs scaled to the UEFI framebuffer; 16 VGA colors.\n");
    else
        term_printf("font: VGA text mode 80x25, fixed 8x16 CP437 font, 16 colors.\n");
    return 0;
}

static void apply_layout(int mode, const char *name) {
    sh_layout_mode = mode;
    sh_apply_layout(1);
    term_printf("layout: %s (%s)\n", name,
                mode == 0 ? "single full-width shell" : (mode == 1 ? "top monitor pane / bottom shell pane" : "left shell pane / right monitor pane"));
}

int cmd_layout(int argc, char **argv) {
    if (argc < 2) {
        const char *n = sh_layout_mode == 1 ? "split-h" : (sh_layout_mode == 2 ? "split-v" : "full");
        term_printf("Current layout: %s\nUsage: layout full | stack | split-h | split-v | tiling\n", n);
        return 0;
    }
    if (strcmp(argv[1], "full") == 0 || strcmp(argv[1], "stack") == 0) { apply_layout(0, "full"); return 0; }
    if (strcmp(argv[1], "split-h") == 0 || strcmp(argv[1], "hsplit") == 0 || strcmp(argv[1], "tiling") == 0) { apply_layout(1, "split-h"); return 0; }
    if (strcmp(argv[1], "split-v") == 0 || strcmp(argv[1], "vsplit") == 0) { apply_layout(2, "split-v"); return 0; }
    term_printf("layout: unknown layout '%s' (use full, stack, split-h, split-v, tiling)\n", argv[1]);
    return 1;
}

int cmd_split_h(int argc, char **argv) { (void)argc; (void)argv; apply_layout(1, "split-h"); return 0; }
int cmd_split_v(int argc, char **argv) { (void)argc; (void)argv; apply_layout(2, "split-v"); return 0; }
int cmd_split_off(int argc, char **argv) { (void)argc; (void)argv; apply_layout(0, "full"); return 0; }

int cmd_banner(int argc, char **argv) {
    if (argc < 2) { term_printf("Banner: %s\nUsage: banner <text...> | banner reset\n", shell_banner); return 0; }
    char buf[160]; size_t p = 0;
    if (strcmp(argv[1], "reset") == 0) strcpy(buf, "Welcome to PrefixOS 1.0 (type 'help' for commands)");
    else {
        for (int i = 1; i < argc; i++) {
            int n = snprintf(buf + p, sizeof(buf) - p, "%s%s", i > 1 ? " " : "", argv[i]);
            if (n < 0 || p + (size_t)n >= sizeof(buf)) break;
            p += (size_t)n;
        }
    }
    sh_set_banner(buf);
    if (fs_lookup("/etc/banner") < 0) fs_create("/etc/banner", FS_TYPE_FILE);
    char line[170]; snprintf(line, sizeof(line), "%s\n", buf);
    fs_write_file("/etc/banner", line, strlen(line), 0);
    term_printf("Banner set: %s\n", buf);
    return 0;
}

int cmd_source(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: source file\n"); return 1; }
    char path[320];
    shell_expand_path(argv[1], path, sizeof(path));
    if (fs_lookup(path) < 0) { term_printf("source: %s: No such file or directory\n", argv[1]); return 1; }
    shell_source_file(path);
    return 0;
}




typedef struct { const char *name; const char *cat; const char *usage; const char *desc; } help_t;
static const help_t help_table[] = {

    {"ls", "Files", "ls [-la] [path]", "List directory contents (long format, all entries)."},
    {"cd", "Files", "cd [path|-]", "Change the current directory."},
    {"pwd", "Files", "pwd", "Print the current directory."},
    {"mkdir", "Files", "mkdir [-p] dir...", "Create directories."},
    {"rmdir", "Files", "rmdir dir...", "Remove empty directories."},
    {"rm", "Files", "rm [-rf] path...", "Remove files or directories recursively."},
    {"cp", "Files", "cp [-r] src... dst", "Copy files or directories."},
    {"mv", "Files", "mv src... dst", "Move or rename files and directories."},
    {"touch", "Files", "touch file...", "Create empty files or update timestamps."},
    {"cat", "Files", "cat file...", "Print file contents."},
    {"echo", "Files", "echo [-ne] text...", "Print text (supports $VARIABLE expansion by the shell)."},
    {"nano", "Files", "nano [file]", "Open the TUI text editor. Ctrl-O saves, Ctrl-X exits."},
    {"less", "Files", "less file", "Page through a text file."},
    {"read", "Files", "read [-n N] file", "Print a file one screen at a time."},
    {"find", "Files", "find [path] [-name pattern]", "Find files by name ('*' and '?' wildcards)."},
    {"chmod", "Files", "chmod mode file...", "Change permissions (octal like 755 or +x/-x)."},
    {"chown", "Files", "chown user[:group] file...", "Change owner (root=0, guest=1000, or numeric)."},
    {"df", "Files", "df", "Show RAM file system, memory and disk usage."},
    {"du", "Files", "du [path]", "Estimate file space usage."},
    {"mount", "Files", "mount | mount disk0 / | mount -a", "List mounts or load the PrefixFS snapshot from /dev/hda."},
    {"umount", "Files", "umount [/]", "Save the RAM file system as a PrefixFS snapshot to /dev/hda."},
    {"fdisk", "Files", "fdisk -l | fdisk init", "Inspect or create the MBR partition table on /dev/hda."},
    {"stat", "Files", "stat file...", "Show inode metadata."},
    {"tree", "Files", "tree [path]", "Print a directory tree."},
    {"wc", "Files", "wc file...", "Count lines, words and characters."},
    {"grep", "Files", "grep [-niv] pattern file...", "Search for a substring in files."},
    {"head", "Files", "head [-n N] file...", "Print the first N lines (default 10)."},
    {"tail", "Files", "tail [-n N] file...", "Print the last N lines (default 10)."},

    {"prefixinfo", "System", "prefixinfo", "Show kernel version, uptime, memory, scheduler, VMM and device status."},
    {"pfetch", "System", "pfetch", "Show the PrefixOS logo with system information (fastfetch-style; alias: fetch)."},
    {"pfx", "System", "pfx <command> [args]", "Run a privileged command as root (PrefixOS replacement for sudo)."},
    {"dmesg", "System", "dmesg [-c]", "Show or clear the kernel boot log ([LOG], [WARN], [ERR])."},
    {"install", "System", "install [--auto|--manual]", "Show installer guide; automatic (erase disk) or manual partition editing."},
    {"reboot", "System", "reboot", "Reset the machine."},
    {"shutdown", "System", "shutdown", "Power off the machine (ACPI)."},
    {"halt", "System", "halt", "Stop the CPU."},
    {"clear", "System", "clear", "Clear the screen and redraw the layout."},
    {"reset", "System", "reset", "Reset theme and layout, then clear the screen."},
    {"history", "System", "history", "Show command history. Use !N to run entry N."},
    {"env", "System", "env", "Show environment variables."},
    {"set", "System", "set NAME=VALUE...", "Set shell/environment variables (no arguments lists them)."},
    {"export", "System", "export NAME=VALUE...", "Same as set; variables expand as $NAME."},
    {"unset", "System", "unset NAME...", "Remove variables."},
    {"alias", "System", "alias [name=command...]", "Create or inspect command aliases."},
    {"unalias", "System", "unalias name...", "Remove aliases."},
    {"ps", "System", "ps", "List kernel tasks (round-robin scheduler)."},
    {"kill", "System", "kill [-9] pid", "Terminate a background task."},
    {"top", "System", "top", "TUI process and system monitor. Press q to quit."},
    {"source", "System", "source file", "Run shell commands from a file (.prefixrc syntax)."},
    {"help", "System", "help [command]", "Show this help or help for one command."},
    {"man", "System", "man command", "Alias for help."},
    {"whoami", "System", "whoami", "Print the current user."},
    {"hostname", "System", "hostname", "Print the host name."},
    {"date", "System", "date", "Show the current UTC date and time from the RTC/PIT."},
    {"uptime", "System", "uptime", "Show seconds since boot."},
    {"sleep", "System", "sleep seconds", "Suspend the shell for the given number of seconds."},
    {"uname", "System", "uname [-a]", "Show system name and version."},
    {"which", "System", "which command", "Show whether a command exists."},
    {"syscall", "System", "syscall", "Exercise the int 0x80 syscall table (write, pid, alloc, fs, time)."},
    {"vmmtest", "System", "vmmtest", "Map, write, read, unmap and free a test page at 256 GiB."},
    {"logout", "System", "logout | exit", "End the session and return to the login screen."},

    {"theme", "UI", "theme [name]", "Change the color theme (dark, solarized, neon, amber, matrix, light)."},
    {"font", "UI", "font", "Show display/font information."},
    {"layout", "UI", "layout [full|stack|split-h|split-v|tiling]", "Change the TUI pane layout."},
    {"split-h", "UI", "split-h", "Horizontal split: monitor pane on top, shell below."},
    {"split-v", "UI", "split-v", "Vertical split: shell on the left, monitor on the right."},
    {"split-off", "UI", "split-off", "Return to a single full-width shell pane."},
    {"banner", "UI", "banner [text...|reset]", "Show or change the welcome banner (saved in /etc/banner)."},

    {"ip", "Network", "ip [set a.b.c.d/prefix]", "Show or set the IPv4 configuration of eth0."},
    {"dhcp", "Network", "dhcp", "Run a DHCP DISCOVER/OFFER/REQUEST/ACK cycle."},
    {"ping", "Network", "ping [-c count] host", "Send ICMP echo requests."},
    {"dns", "Network", "dns host", "Resolve a host name to an IPv4 address (UDP DNS)."},
    {"wget", "Network", "wget [-O file] URL", "Download an HTTP URL to a file."},
    {"curl", "Network", "curl [-o file|-O] URL", "Fetch an HTTP URL; prints to the terminal by default."},
    {"netstat", "Network", "netstat", "Show interface, traffic and TCP state."},
    {"arp", "Network", "arp", "Show the ARP cache."},
    {"ssh", "Network", "ssh host [port]", "Connect to TCP port 22 (or port) and print the SSH banner."},
    {"pkg", "Packages", "pkg list | install name | remove name | run name", "Manage PrefixShell package scripts from PKG_REPO."},

    {"cc", "Development", "cc/gcc [-t] file.c", "Run a C program with the built-in C interpreter (-t traces)."},
    {"cpp", "Development", "cpp/g++ [-t] file.cpp", "Run a C++ program (cout << ... << endl supported)."},
    {"csharp", "Development", "csharp/csc [-t] file.cs", "Run a C# program (class wrapper and Console.* supported)."},
    {"py", "Development", "py/python3 [-t] file.py", "Run a Python script (def, if/elif/else, while, for range, print)."},
    {"run", "Development", "run file", "Auto-detect language by extension (.c .cpp .cs .py .px shell script)."},
    {"debug", "Development", "debug file", "Run a program with statement-level trace output."},
    {NULL, NULL, NULL, NULL}
};

static void help_overview(void) {
    term_printf("\033[1;36mPrefixOS %s shell commands\033[0m  (use 'help <command>' for details)\n", OS_VERSION);
    static const char *cats[] = { "Files", "System", "UI", "Network", "Packages", "Development", NULL };
    for (int c = 0; cats[c]; c++) {
        term_printf("\n\033[1;33m%s:\033[0m", cats[c]);
        int col = 0;
        for (int i = 0; help_table[i].name; i++) {
            if (strcmp(help_table[i].cat, cats[c]) != 0) continue;
            if (col % 6 == 0) term_printf("\n ");
            term_printf(" %-12s", help_table[i].name);
            col++;
        }
        term_printf("\n");
    }
    term_printf("\nShell: quotes, $VAR/${VAR} expansion, !N history, Up/Down history, Ctrl-L clear, Ctrl-C cancel.\n");
    term_printf("Config: /etc/prefixrc and ~/.prefixrc (alias, export, theme, banner, bind ^K command).\n");
}

int cmd_help(int argc, char **argv) {
    if (argc < 2) { help_overview(); return 0; }
    const char *name = argv[1];
    for (int i = 0; help_table[i].name; i++) {
        if (strcmp(help_table[i].name, name) == 0) {
            term_printf("\033[1;36m%s\033[0m  (%s)\n", help_table[i].name, help_table[i].cat);
            term_printf("Usage: %s\n%s\n", help_table[i].usage, help_table[i].desc);
            return 0;
        }
    }
    term_printf("help: no entry for '%s'. Type 'help' for the command list.\n", name);
    return 1;
}

int cmd_whoami(int argc, char **argv) { (void)argc; (void)argv; term_printf("%s\n", shell_user); return 0; }
int cmd_hostname(int argc, char **argv) { (void)argc; (void)argv; term_printf("prefixos\n"); return 0; }

int cmd_date(int argc, char **argv) {
    (void)argc; (void)argv;
    char d[16], t[16]; format_datetime(now_epoch(), d, t);
    term_printf("%s %s UTC\n", d, t);
    return 0;
}

int cmd_uptime(int argc, char **argv) {
    (void)argc; (void)argv;
    uint32_t s = timer_uptime_seconds();
    term_printf("up %u seconds, %u min %u sec\n", (unsigned)s, (unsigned)(s / 60), (unsigned)(s % 60));
    return 0;
}

int cmd_sleep(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: sleep seconds\n"); return 1; }
    int n = atoi(argv[1]);
    if (n < 0) n = 0;
    if (n > 3600) n = 3600;
    task_sleep_ms((uint32_t)n * 1000);
    return 0;
}

int cmd_uname(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "-a") == 0)
        term_printf("PrefixOS prefixos %s %s PrefixKernel x86_64\n", OS_VERSION, OS_CODENAME);
    else term_printf("PrefixOS\n");
    return 0;
}

int cmd_which(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: which command\n"); return 1; }
    for (int i = 0; help_table[i].name; i++) {
        if (strcmp(help_table[i].name, argv[1]) == 0) { term_printf("%s: shell built-in\n", argv[1]); return 0; }
    }
    term_printf("%s: not found\n", argv[1]);
    return 1;
}

int cmd_syscall(int argc, char **argv) {
    (void)argc; (void)argv;
    term_printf("int 0x80 syscall table self-test:\n");
    const char *hello = "  SYS_WRITE(1)    : hello from a syscall!\n";
    long w = ksyscall3(SYS_WRITE, 1, (long)(uintptr_t)hello, (long)strlen(hello));
    long pid = ksyscall0(SYS_GETPID);
    long t = ksyscall0(SYS_TIME);
    long mem = ksyscall1(SYS_ALLOC, 64);
    static char lbuf[256];
    long lr = ksyscall3(SYS_FS_LIST, (long)(uintptr_t)"/", (long)(uintptr_t)lbuf, (long)sizeof(lbuf));
    term_printf("  SYS_WRITE       : returned %ld\n", w);
    term_printf("  SYS_GETPID      : %ld\n", pid);
    term_printf("  SYS_TIME        : %ld\n", t);
    term_printf("  SYS_ALLOC(64)   : %p\n", (void *)(uintptr_t)mem);
    term_printf("  SYS_FS_LIST(/)  : %ld entries in root directory\n", lr);
    term_printf("  SYS_YIELD / SYS_SLEEP / SYS_FS_READ / SYS_FS_WRITE / SYS_FS_DELETE are also implemented.\n");
    return (w == (long)strlen(hello) && pid > 0 && mem != 0) ? 0 : 1;
}

int cmd_vmmtest(int argc, char **argv) {
    (void)argc; (void)argv;
    int ok = vmm_test();
    term_printf("VMM self-test at virtual address 0x4000000000: %s\n", ok ? "PASSED (map/write/read/unmap/free)" : "FAILED");
    return ok ? 0 : 1;
}

int cmd_logout(int argc, char **argv) {
    (void)argc; (void)argv;
    shell_force_login = 1;
    return 0;
}
