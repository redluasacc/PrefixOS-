#include "kernel.h"
#include "cmd.h"




int app_top(void) {
    term_set_region(0, 24);
    term_show_cursor(0);
    for (;;) {
        term_clear();
        char date[16], time[16];
        format_datetime(now_epoch(), date, time);
        uint32_t load = 0; cpu_stats(&load);
        uint64_t total, used, fr;
        pmm_stats(&total, &used, &fr);
        uint32_t nodes = 0, bytes = 0, cap = 0;
        fs_stats(&nodes, &bytes, &cap);
        char head[96];
        snprintf(head, sizeof(head), " PrefixOS TOP  |  %s %s UTC  |  uptime %u s  |  CPU %u%%  |  MEM %u/%u MiB",
                 date, time, (unsigned)timer_uptime_seconds(), (unsigned)load,
                 (unsigned)(used / 1024), (unsigned)(total / 1024));
        for (int x = (int)strlen(head); x < 80; x++) { if (x < 80) head[x] = ' '; }
        head[80] = 0;
        term_put_at(0, 0, term_make_attr(0, 7), head);

        uint8_t title = term_make_attr(11, 0);
        uint8_t normal = term_make_attr(7, 0);
        uint8_t hi = term_make_attr(10, 0);
        char line[96];
        snprintf(line, sizeof(line), "  PID  NAME                 STATE      TICKS   WAIT   ENTRY");
        term_put_at(2, 0, title, line);
        int row = 3;
        for (int i = 0; i < MAX_TASKS && row < 13; i++) {
            if (!tasks[i].used) continue;
            const char *st = tasks[i].state == 2 ? "running" : (tasks[i].state == 1 ? "ready" : (tasks[i].state == 3 ? "dead" : "unused"));
            snprintf(line, sizeof(line), "  %3d  %-20s %-9s %7llu   %-4s   %s%s",
                     tasks[i].pid, tasks[i].name, st, (unsigned long long)tasks[i].runtime_ticks,
                     tasks[i].waiting ? "hlt" : "run", i == current_task ? "*" : "", i == 0 ? " (shell/main)" : "");
            term_put_at(row++, 0, i == current_task ? hi : normal, line);
        }
        term_put_at(14, 0, title, "  SYSTEM");
        snprintf(line, sizeof(line), "  Scheduler : round-robin preemptive, 5-tick quantum, timer IRQ0 at %d Hz, %d runnable tasks",
                 TIMER_HZ, sched_count_running());
        term_put_at(15, 0, normal, line);
        snprintf(line, sizeof(line), "  Memory    : %llu MiB total, %llu MiB used, %llu MiB free; heap %llu/%llu KiB",
                 (unsigned long long)(total / 1024), (unsigned long long)(used / 1024), (unsigned long long)(fr / 1024),
                 (unsigned long long)(heap_used() / 1024), (unsigned long long)(heap_size() / 1024));
        term_put_at(16, 0, normal, line);
        snprintf(line, sizeof(line), "  RAM FS    : %u/%u nodes, %u bytes of file data; disk: %s", (unsigned)nodes, (unsigned)(FS_MAX_NODES - 1),
                 (unsigned)bytes, ata_present() ? "ATA present" : "not attached");
        term_put_at(17, 0, normal, line);
        snprintf(line, sizeof(line), "  Network   : %s, IP %s", net_present() ? "RTL8139" : "no NIC", net_has_ip() ? net_ip_str() : "unassigned");
        term_put_at(18, 0, normal, line);
        term_put_at(19, 0, normal, "  Keys      : q or Ctrl-C quits, r refreshes now, Up/Down not needed (auto refresh 0.5 s)");
        term_put_at(24, 0, term_make_attr(0, 7), " q / Ctrl-C: quit top                                                                              ");

        int k = kbd_tryget();
        if (k == 'q' || k == 'Q' || k == 3) break;
        if (k == 'r' || k == 'R') continue;
        task_sleep_ms(500);
    }
    term_show_cursor(1);
    term_reset_region();
    return 0;
}




static char pager_buf[FS_MAX_SIZE + 1];

int app_less(const char *path) {
    int n = fs_read_file(path, pager_buf, FS_MAX_SIZE, 0);
    if (n < 0) { term_printf("less: %s: cannot open\n", path); return 1; }
    pager_buf[n] = 0;
    int pos = 0, page = 1;
    for (;;) {
        term_clear();
        term_set_region(0, 24);
        char head[96];
        snprintf(head, sizeof(head), " PrefixOS less: %s   (page %d)   Space/Enter: next  b: back  q: quit", path, page);
        for (int x = (int)strlen(head); x < 80; x++) head[x] = ' ';
        head[80] = 0;
        term_put_at(0, 0, term_make_attr(0, 7), head);
        int row = 1, shown = 0;
        while (row < 24 && pos < n) {
            char line[96]; int li = 0;
            while (pos < n && pager_buf[pos] != '\n') {
                if (li < 79) line[li++] = pager_buf[pos];
                pos++;
            }
            if (pos < n && pager_buf[pos] == '\n') pos++;
            line[li] = 0;

            char out[96]; int oi = 0;
            for (int k = 0; k < li && oi < 79; k++) {
                if (line[k] == '\t') { int spaces = 4 - (oi & 3); while (spaces-- && oi < 79) out[oi++] = ' '; }
                else out[oi++] = line[k];
            }
            out[oi] = 0;
            term_put_at(row++, 0, term_make_attr(7, 0), out);
            shown++;
        }
        term_put_at(24, 0, term_make_attr(0, 7), " -- Press Space/Enter for more, b for previous page, q to quit -------------------------------");
        if (pos >= n) {
            term_put_at(24, 0, term_make_attr(0, 7), " -- End of file. Press any key to return to the shell ---------------------------------------");
            (void)kbd_getkey();
            break;
        }
        (void)shown;
        int k = kbd_getkey();
        if (k == 'q' || k == 'Q' || k == 3) break;
        if (k == 'b' || k == 'B') {
            int back = 0, target = pos;
            while (target > 0 && back < 23) { target--; if (pager_buf[target] == '\n') back++; }
            pos = target; if (page > 1) page--;
        } else if (k == 'g' || k == KEY_HOME) { pos = 0; page = 1; }
        else page++;
    }
    term_clear();
    term_reset_region();
    term_show_cursor(1);
    return 0;
}

int cmd_less(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: less file\n"); return 1; }
    char path[320];
    shell_expand_path(argv[1], path, sizeof(path));
    int r = app_less(path);
    sh_clear_screen();
    return r;
}

int cmd_read(int argc, char **argv) {
    int argi = 1;
    if (argi + 1 < argc && strcmp(argv[argi], "-n") == 0) argi += 2;
    if (argi >= argc) { term_printf("usage: read [-n N] file\n"); return 1; }
    return cmd_less(1, &argv[argi - 1]);
}




#define NANO_LINES 300
#define NANO_LINE_LEN 100
#define NANO_ROWS 22

static char nano_lines[NANO_LINES][NANO_LINE_LEN + 1];
static char nano_file[FS_MAX_SIZE + 1];
static char nano_path[320];
static char nano_original[320];
static int nano_nlines;
static int nano_cr, nano_cc, nano_top, nano_hscroll;
static int nano_modified, nano_confirm_exit;
static char nano_msg[96];

static void nano_load(const char *path) {
    strncpy(nano_path, path, sizeof(nano_path) - 1); nano_path[sizeof(nano_path) - 1] = 0;
    nano_nlines = 1;
    memset(nano_lines[0], 0, NANO_LINE_LEN + 1);
    nano_cr = nano_cc = nano_top = nano_hscroll = 0;
    nano_modified = 0; nano_confirm_exit = 0;
    strcpy(nano_msg, "New file. Ctrl-O saves, Ctrl-X exits.");
    int n = fs_read_file(path, nano_original, FS_MAX_SIZE, 0);
    if (n < 0) return;
    nano_original[n] = 0;
    if (n > 0) {
        nano_nlines = 0;
        int p = 0;
        while (p < n) {
            if (nano_nlines >= NANO_LINES) break;
            int len = 0;
            while (p < n && nano_original[p] != '\n') {
                char c = nano_original[p++];
                if (c != '\r' && len < NANO_LINE_LEN) nano_lines[nano_nlines][len++] = c;
            }
            if (p < n && nano_original[p] == '\n') p++;
            nano_lines[nano_nlines][len] = 0;
            nano_nlines++;
            if (p >= n) break;
        }
        if (nano_nlines == 0) { nano_nlines = 1; nano_lines[0][0] = 0; }
        strcpy(nano_msg, "Loaded file. Ctrl-O saves, Ctrl-X exits.");
    }
}

static int nano_save(void) {
    size_t p = 0;
    for (int i = 0; i < nano_nlines; i++) {
        size_t l = strlen(nano_lines[i]);
        if (p + l + 1 > FS_MAX_SIZE) { strcpy(nano_msg, "Error: file is too large to save (limit 48 KiB)."); return -1; }
        memcpy(nano_file + p, nano_lines[i], l);
        p += l;
        if (i + 1 < nano_nlines || 1) {
            if (p + 1 > FS_MAX_SIZE) { strcpy(nano_msg, "Error: file is too large to save (limit 48 KiB)."); return -1; }
            nano_file[p++] = '\n';
        }
    }
    nano_file[p] = 0;
    int idx = fs_lookup(nano_path);
    if (idx < 0) {
        if (fs_create(nano_path, FS_TYPE_FILE) != 0) { strcpy(nano_msg, "Error: cannot create file."); return -1; }
    } else if (fs_nodes[idx].type != FS_TYPE_FILE) {
        strcpy(nano_msg, "Error: target is not a regular file."); return -1;
    }
    int r = fs_write_file(nano_path, nano_file, p, 0);
    if (r < 0) { strcpy(nano_msg, "Error: write failed."); return -1; }
    nano_modified = 0;
    snprintf(nano_msg, sizeof(nano_msg), "Saved %u bytes to %s.", (unsigned)p, nano_path);
    return 0;
}

static void nano_draw(void) {
    term_clear();
    term_set_region(0, 24);
    term_reset_attr();
    char head[96];
    snprintf(head, sizeof(head), " PrefixOS nano  %s%s   [Ctrl-O Save | Ctrl-X Exit | Arrows/Home/End/Delete]",
             nano_path, nano_modified ? " [modified]" : "");
    for (int x = (int)strlen(head); x < 80; x++) head[x] = ' ';
    head[80] = 0;
    term_put_at(0, 0, term_make_attr(0, 7), head);
    for (int r = 0; r < NANO_ROWS; r++) {
        int li = nano_top + r;
        if (li < nano_nlines) {
            int len = (int)strlen(nano_lines[li]);
            int start = nano_hscroll;
            if (start > len) start = len;
            char out[81]; int n = len - start;
            if (n > 80) n = 80;
            if (n < 0) n = 0;
            memcpy(out, nano_lines[li] + start, (size_t)n);
            out[n] = 0;
            term_put_at(1 + r, 0, term_make_attr(7, 0), out);
        } else {
            term_put_at(1 + r, 0, term_make_attr(8, 0), "~");
        }
    }
    char st[96];
    int cur = nano_cr + 1;
    snprintf(st, sizeof(st), " line %d/%d  col %d  | %s", cur, nano_nlines, nano_cc + 1, nano_msg);
    for (int x = (int)strlen(st); x < 80; x++) st[x] = ' ';
    st[80] = 0;
    term_put_at(24, 0, term_make_attr(0, 7), st);
    term_set_cursor(1 + (nano_cr - nano_top), nano_cc - nano_hscroll);
    term_show_cursor(1);
}

int app_nano(const char *path) {
    nano_load(path);
    for (;;) {
        if (nano_cr < nano_top) nano_top = nano_cr;
        if (nano_cr >= nano_top + NANO_ROWS) nano_top = nano_cr - NANO_ROWS + 1;
        if (nano_cc < nano_hscroll) nano_hscroll = nano_cc;
        if (nano_cc > nano_hscroll + 70) nano_hscroll = nano_cc - 70;
        nano_draw();
        int k = kbd_getkey();
        int line_len = (int)strlen(nano_lines[nano_cr]);
        if (k == 24 || k == 17) {
            if (nano_modified && !nano_confirm_exit) {
                nano_confirm_exit = 1;
                strcpy(nano_msg, "Unsaved changes! Press Ctrl-X again to discard, Ctrl-O to save.");
                continue;
            }
            break;
        }
        nano_confirm_exit = 0;
        if (k == 15 || k == 19) { nano_save(); continue; }
        if (k == KEY_UP) { if (nano_cr > 0) nano_cr--; nano_cc = (int)strlen(nano_lines[nano_cr]) < nano_cc ? (int)strlen(nano_lines[nano_cr]) : nano_cc; continue; }
        if (k == KEY_DOWN) { if (nano_cr + 1 < nano_nlines) nano_cr++; nano_cc = (int)strlen(nano_lines[nano_cr]) < nano_cc ? (int)strlen(nano_lines[nano_cr]) : nano_cc; continue; }
        if (k == KEY_LEFT) { if (nano_cc > 0) nano_cc--; else if (nano_cr > 0) { nano_cr--; nano_cc = (int)strlen(nano_lines[nano_cr]); } continue; }
        if (k == KEY_RIGHT) { if (nano_cc < line_len) nano_cc++; else if (nano_cr + 1 < nano_nlines) { nano_cr++; nano_cc = 0; } continue; }
        if (k == KEY_HOME) { nano_cc = 0; continue; }
        if (k == KEY_END) { nano_cc = line_len; continue; }
        if (k == KEY_PGUP) { nano_cr -= NANO_ROWS; if (nano_cr < 0) nano_cr = 0; if (nano_cc > (int)strlen(nano_lines[nano_cr])) nano_cc = (int)strlen(nano_lines[nano_cr]); continue; }
        if (k == KEY_PGDN) { nano_cr += NANO_ROWS; if (nano_cr >= nano_nlines) nano_cr = nano_nlines - 1; if (nano_cc > (int)strlen(nano_lines[nano_cr])) nano_cc = (int)strlen(nano_lines[nano_cr]); continue; }
        if (k == '\t') k = ' ';
        if (k == '\b' || k == 127) {
            if (nano_cc > 0) {
                memmove(nano_lines[nano_cr] + nano_cc - 1, nano_lines[nano_cr] + nano_cc, (size_t)(line_len - nano_cc + 1));
                nano_cc--; nano_modified = 1;
            } else if (nano_cr > 0) {
                int prev = nano_cr - 1, plen = (int)strlen(nano_lines[prev]);
                if (plen + line_len <= NANO_LINE_LEN) {
                    memcpy(nano_lines[prev] + plen, nano_lines[nano_cr], (size_t)line_len + 1);
                    for (int i = nano_cr; i + 1 < nano_nlines; i++) memcpy(nano_lines[i], nano_lines[i + 1], NANO_LINE_LEN + 1);
                    nano_nlines--; nano_cr = prev; nano_cc = plen; nano_modified = 1;
                } else strcpy(nano_msg, "Cannot join: line would exceed 100 characters.");
            }
            continue;
        }
        if (k == KEY_DELETE) {
            if (nano_cc < line_len) {
                memmove(nano_lines[nano_cr] + nano_cc, nano_lines[nano_cr] + nano_cc + 1, (size_t)(line_len - nano_cc));
                nano_modified = 1;
            } else if (nano_cr + 1 < nano_nlines) {
                int nlen = (int)strlen(nano_lines[nano_cr + 1]);
                if (line_len + nlen <= NANO_LINE_LEN) {
                    memcpy(nano_lines[nano_cr] + line_len, nano_lines[nano_cr + 1], (size_t)nlen + 1);
                    for (int i = nano_cr + 1; i + 1 < nano_nlines; i++) memcpy(nano_lines[i], nano_lines[i + 1], NANO_LINE_LEN + 1);
                    nano_nlines--; nano_modified = 1;
                } else strcpy(nano_msg, "Cannot join: line would exceed 100 characters.");
            }
            continue;
        }
        if (k == '\n' || k == '\r') {
            if (nano_nlines >= NANO_LINES) { strcpy(nano_msg, "Line limit reached (300 lines)."); continue; }
            for (int i = nano_nlines; i > nano_cr + 1; i--) memcpy(nano_lines[i], nano_lines[i - 1], NANO_LINE_LEN + 1);
            nano_nlines++;
            int tail = line_len - nano_cc;
            memcpy(nano_lines[nano_cr + 1], nano_lines[nano_cr] + nano_cc, (size_t)tail + 1);
            nano_lines[nano_cr][nano_cc] = 0;
            nano_cr++; nano_cc = 0; nano_modified = 1;
            strcpy(nano_msg, "Edited. Ctrl-O saves.");
            continue;
        }
        if (k >= 32 && k < 127) {
            if (line_len >= NANO_LINE_LEN) { strcpy(nano_msg, "Line limit reached (100 characters); press Enter for a new line."); continue; }
            memmove(nano_lines[nano_cr] + nano_cc + 1, nano_lines[nano_cr] + nano_cc, (size_t)(line_len - nano_cc + 1));
            nano_lines[nano_cr][nano_cc] = (char)k;
            nano_cc++; nano_modified = 1;
            snprintf(nano_msg, sizeof(nano_msg), "Modified (line %d, col %d). Ctrl-O saves.", nano_cr + 1, nano_cc + 1);
            continue;
        }
    }
    term_show_cursor(1);
    term_reset_region();
    return 0;
}

int cmd_nano(int argc, char **argv) {
    char path[320];
    if (argc >= 2) shell_expand_path(argv[1], path, sizeof(path));
    else snprintf(path, sizeof(path), "%s/untitled.txt", shell_get_cwd());
    int r = app_nano(path);
    sh_clear_screen();
    if (nano_modified) term_printf("nano: changes to %s were not saved\n", path);
    return r;
}
