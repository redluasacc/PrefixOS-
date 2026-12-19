#include "kernel.h"
#include "cmd.h"

static const char *uid_name(int uid, char *buf, size_t n) {
    if (uid == 0) return "root";
    if (uid == 1000) return "guest";
    snprintf(buf, n, "%d", uid);
    return buf;
}

static void mode_str(int type, uint32_t mode, char out[11]) {
    out[0] = (type == FS_TYPE_DIR) ? 'd' : '-';
    const char *rwx = "rwxrwxrwx";
    for (int i = 0; i < 9; i++) out[i + 1] = (mode & (1u << (8 - i))) ? rwx[i] : '-';
    out[10] = 0;
}

static int get_path_arg(const char *arg, char *out, size_t n) {
    char tmp[320];
    int r = fs_path_join(shell_get_cwd(), arg, tmp, sizeof(tmp));
    if (r != 0) return -1;
    strncpy(out, tmp, n - 1); out[n - 1] = 0;
    return 0;
}

static int ends_icase(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcasecmp(s + a - b, suf) == 0;
}

static int glob_match(const char *pat, const char *s) {
    while (*pat) {
        if (*pat == '*') {
            pat++;
            if (!*pat) return 1;
            while (*s) { if (glob_match(pat, s)) return 1; s++; }
            return 0;
        }
        if (!*s) return 0;
        if (*pat != '?' && *pat != *s) return 0;
        pat++; s++;
    }
    return *s == 0;
}




int cmd_ls(int argc, char **argv) {
    int long_fmt = 0, show_all = 0;
    const char *target = NULL;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] && !argv[i][2]) {
            for (const char *f = argv[i] + 1; *f; f++) {
                if (*f == 'l') long_fmt = 1;
                else if (*f == 'a') show_all = 1;
                else if (*f == '1') {   }
                else { term_printf("ls: invalid option -- '%c'\n", *f); return 1; }
            }
        } else if (argv[i][0] == '-' && argv[i][1] && argv[i][2]) {
            for (const char *f = argv[i] + 1; *f; f++) {
                if (*f == 'l') long_fmt = 1;
                else if (*f == 'a') show_all = 1;
                else { term_printf("ls: invalid option -- '%c'\n", *f); return 1; }
            }
        } else target = argv[i];
    }
    char path[320];
    if (!target) get_path_arg(".", path, sizeof(path));
    else if (get_path_arg(target, path, sizeof(path)) != 0) { term_printf("ls: invalid path\n"); return 1; }
    int idx = fs_lookup(path);
    if (idx < 0) { term_printf("ls: cannot access '%s': No such file or directory\n", target ? target : "."); return 1; }

    if (fs_nodes[idx].type != FS_TYPE_DIR) {
        if (long_fmt) {
            char ub[16], gb[16], m[11], db[16], tb[16];
            mode_str(fs_nodes[idx].type, fs_nodes[idx].mode, m);
            format_datetime(fs_nodes[idx].modified, db, tb);
            term_printf("%s %2d %-6s %-6s %8u %s %s %s\n", m, 1,
                        uid_name(fs_nodes[idx].uid, ub, sizeof(ub)), uid_name(fs_nodes[idx].gid, gb, sizeof(gb)),
                        fs_nodes[idx].size, db, tb, fs_nodes[idx].name);
        } else {
            term_printf("%s\n", fs_nodes[idx].name);
        }
        return 0;
    }

    int order[FS_MAX_NODES];
    int count = 0;
    if (show_all) {
        order[count++] = idx;
        order[count++] = idx;
    }
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (fs_nodes[i].used && fs_nodes[i].parent == idx) order[count++] = i;
    }

    for (int i = 2; i < count; i++) {
        int key = order[i];
        int j = i - 1;
        while (j >= 2 && strcmp(fs_nodes[order[j]].name, fs_nodes[key].name) > 0) {
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }
    if (long_fmt) term_printf("total %d\n", count);
    for (int i = 0; i < count; i++) {
        int n = order[i];
        const char *name;
        if (show_all && i == 0) name = ".";
        else if (show_all && i == 1) name = "..";
        else name = fs_nodes[n].name;
        if (long_fmt) {
            char ub[16], gb[16], m[11], db[16], tb[16];
            mode_str(fs_nodes[n].type, fs_nodes[n].mode, m);
            format_datetime(fs_nodes[n].modified, db, tb);
            term_printf("%s %2d %-6s %-6s %8u %s %s ", m, 1,
                        uid_name(fs_nodes[n].uid, ub, sizeof(ub)), uid_name(fs_nodes[n].gid, gb, sizeof(gb)),
                        fs_nodes[n].size, db, tb);
            if (fs_nodes[n].type == FS_TYPE_DIR) term_printf("\033[1;34m%s\033[0m\n", name);
            else if ((fs_nodes[n].mode & 0111) || ends_icase(name, ".c") || ends_icase(name, ".py") || ends_icase(name, ".cs"))
                term_printf("\033[1;32m%s\033[0m\n", name);
            else term_printf("%s\n", name);
        } else {
            if (fs_nodes[n].type == FS_TYPE_DIR) term_printf("\033[1;34m%s\033[0m\n", name);
            else term_printf("%s\n", name);
        }
    }
    return 0;
}

int cmd_cd(int argc, char **argv) {
    char target[256];
    char raw[320];
    const char *shown = argc >= 2 ? argv[1] : "~";
    if (argc < 2) { strncpy(raw, sh_home(), sizeof(raw) - 1); raw[sizeof(raw) - 1] = 0; }
    else {
        strncpy(raw, argv[1], sizeof(raw) - 1); raw[sizeof(raw) - 1] = 0;
    }
    if (argc >= 2 && strcmp(argv[1], "-") == 0) {
        if (!sh_getenv("OLDPWD", target, sizeof(target)) || !target[0]) { term_printf("cd: OLDPWD not set\n"); return 1; }
    } else {
        char tmp[420];
        if (raw[0] == '~' && (raw[1] == '/' || raw[1] == 0)) snprintf(tmp, sizeof(tmp), "%s%s", sh_home(), raw + 1);
        else { strncpy(tmp, raw, sizeof(tmp) - 1); tmp[sizeof(tmp) - 1] = 0; }
        if (fs_path_join(shell_get_cwd(), tmp, target, sizeof(target)) != 0) { term_printf("cd: invalid path\n"); return 1; }
    }
    int idx = fs_lookup(target);
    if (idx < 0) { term_printf("cd: %s: No such file or directory\n", shown); return 1; }
    if (fs_nodes[idx].type != FS_TYPE_DIR) { term_printf("cd: %s: Not a directory\n", shown); return 1; }
    sh_setenv("OLDPWD", shell_get_cwd());
    shell_set_cwd(target);
    sh_setenv("PWD", target);
    if (argc >= 2 && strcmp(argv[1], "-") == 0) term_printf("%s\n", target);
    return 0;
}

int cmd_pwd(int argc, char **argv) {
    (void)argc; (void)argv;
    term_printf("%s\n", shell_get_cwd());
    return 0;
}

static int mkdir_p(const char *path) {
    char tmp[320];
    strncpy(tmp, path, sizeof(tmp) - 1); tmp[sizeof(tmp) - 1] = 0;
    for (char *p = tmp + 1; ; p++) {
        if (*p == '/' || *p == 0) {
            char saved = *p;
            *p = 0;
            if (fs_lookup(tmp) < 0) {
                if (fs_create(tmp, FS_TYPE_DIR) != 0) {
                    int idx = fs_lookup(tmp);
                    if (idx < 0 || fs_nodes[idx].type != FS_TYPE_DIR) { *p = saved; return -1; }
                }
            }
            *p = saved;
            if (!saved) break;
        }
    }
    return 0;
}

int cmd_mkdir(int argc, char **argv) {
    int parents = 0;
    int argi = 1;
    if (argc > 1 && strcmp(argv[1], "-p") == 0) { parents = 1; argi = 2; }
    if (argi >= argc) { term_printf("usage: mkdir [-p] directory...\n"); return 1; }
    int rc = 0;
    for (; argi < argc; argi++) {
        char path[320], joined[320];
        if (fs_path_join(shell_get_cwd(), argv[argi], joined, sizeof(joined)) != 0) { term_printf("mkdir: invalid path\n"); rc = 1; continue; }
        strcpy(path, joined);
        int idx = fs_lookup(path);
        if (idx >= 0) {
            if (parents && fs_nodes[idx].type == FS_TYPE_DIR) continue;
            term_printf("mkdir: cannot create directory '%s': File exists\n", argv[argi]);
            rc = 1; continue;
        }
        if (parents) {
            if (mkdir_p(path) != 0) { term_printf("mkdir: cannot create '%s'\n", argv[argi]); rc = 1; }
        } else {
            if (fs_create(path, FS_TYPE_DIR) != 0) { term_printf("mkdir: cannot create directory '%s'\n", argv[argi]); rc = 1; }
        }
    }
    return rc;
}

int cmd_rmdir(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: rmdir directory...\n"); return 1; }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char path[320];
        if (get_path_arg(argv[i], path, sizeof(path)) != 0) { term_printf("rmdir: invalid path\n"); rc = 1; continue; }
        if (strcmp(path, "/") == 0) { term_printf("rmdir: refusing to remove /\n"); rc = 1; continue; }
        int idx = fs_lookup(path);
        if (idx < 0) { term_printf("rmdir: failed to remove '%s': No such directory\n", argv[i]); rc = 1; continue; }
        if (fs_nodes[idx].type != FS_TYPE_DIR) { term_printf("rmdir: failed to remove '%s': Not a directory\n", argv[i]); rc = 1; continue; }
        int r = fs_remove(path);
        if (r == -2) { term_printf("rmdir: failed to remove '%s': Directory not empty\n", argv[i]); rc = 1; }
        else if (r != 0) { term_printf("rmdir: failed to remove '%s'\n", argv[i]); rc = 1; }
    }
    return rc;
}

static int rm_recursive(int idx) {
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (fs_nodes[i].used && fs_nodes[i].parent == idx) rm_recursive(i);
    }
    fs_nodes[idx].used = 0;
    return 0;
}

int cmd_rm(int argc, char **argv) {
    int force = 0, recursive = 0, argi = 1;
    while (argi < argc && argv[argi][0] == '-') {
        if (strcmp(argv[argi], "--") == 0) { argi++; break; }
        for (const char *f = argv[argi] + 1; *f; f++) {
            if (*f == 'f') force = 1;
            else if (*f == 'r' || *f == 'R') recursive = 1;
            else { term_printf("rm: invalid option -- '%c'\n", *f); return 1; }
        }
        argi++;
    }
    if (argi >= argc) { if (!force) term_printf("usage: rm [-rf] file...\n"); return force ? 0 : 1; }
    int rc = 0;
    for (; argi < argc; argi++) {
        char path[320];
        if (get_path_arg(argv[argi], path, sizeof(path)) != 0) { term_printf("rm: invalid path\n"); rc = 1; continue; }
        if (strcmp(path, "/") == 0) { term_printf("rm: refusing to remove /\n"); rc = 1; continue; }
        int idx = fs_lookup(path);
        if (idx < 0) {
            if (!force) { term_printf("rm: cannot remove '%s': No such file or directory\n", argv[argi]); rc = 1; }
            continue;
        }
        if (fs_nodes[idx].type == FS_TYPE_DIR) {
            if (!recursive) { term_printf("rm: cannot remove '%s': Is a directory (use -r)\n", argv[argi]); rc = 1; continue; }
            rm_recursive(idx);
        } else {
            fs_remove(path);
        }
    }
    return rc;
}

static int copy_tree(const char *src, const char *dst, int depth) {
    if (depth > 12) return -1;
    int si = fs_lookup(src);
    if (si < 0) return -1;
    if (fs_nodes[si].type == FS_TYPE_FILE) {
        if (fs_lookup(dst) >= 0) {
            if (fs_nodes[fs_lookup(dst)].type == FS_TYPE_DIR) return -1;
            fs_remove(dst);
        }
        return fs_copy(src, dst);
    }
    int di = fs_lookup(dst);
    if (di < 0) {
        if (fs_create(dst, FS_TYPE_DIR) != 0) return -1;
        di = fs_lookup(dst);
    } else if (fs_nodes[di].type != FS_TYPE_DIR) return -1;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_nodes[i].used || fs_nodes[i].parent != si) continue;
        char s2[320], d2[320];
        snprintf(s2, sizeof(s2), "%s/%s", src, fs_nodes[i].name);
        snprintf(d2, sizeof(d2), "%s/%s", dst, fs_nodes[i].name);
        if (copy_tree(s2, d2, depth + 1) != 0) return -1;
    }
    return 0;
}

int cmd_cp(int argc, char **argv) {
    int recursive = 0, argi = 1;
    if (argc > 1 && strcmp(argv[1], "-r") == 0) { recursive = 1; argi = 2; }
    if (argc - argi < 2) { term_printf("usage: cp [-r] source... destination\n"); return 1; }
    char dst[320];
    if (get_path_arg(argv[argc - 1], dst, sizeof(dst)) != 0) { term_printf("cp: invalid destination\n"); return 1; }
    int dst_is_dir = fs_is_dir(dst);
    if (argc - argi > 2 && !dst_is_dir) { term_printf("cp: target '%s' is not a directory\n", argv[argc - 1]); return 1; }
    int rc = 0;
    for (int i = argi; i < argc - 1; i++) {
        char src[320], target[640];
        if (get_path_arg(argv[i], src, sizeof(src)) != 0) { term_printf("cp: invalid source\n"); rc = 1; continue; }
        int si = fs_lookup(src);
        if (si < 0) { term_printf("cp: cannot stat '%s': No such file or directory\n", argv[i]); rc = 1; continue; }
        if (dst_is_dir) snprintf(target, sizeof(target), "%s/%s", dst, fs_nodes[si].name);
        else snprintf(target, sizeof(target), "%s", dst);
        if (strcmp(src, target) == 0) { term_printf("cp: '%s' and '%s' are the same file\n", src, target); rc = 1; continue; }
        if (fs_nodes[si].type == FS_TYPE_DIR && !recursive) { term_printf("cp: -r not specified; omitting directory '%s'\n", argv[i]); rc = 1; continue; }
        if (copy_tree(src, target, 0) != 0) { term_printf("cp: cannot copy '%s' to '%s'\n", argv[i], argv[argc - 1]); rc = 1; }
    }
    return rc;
}

int cmd_mv(int argc, char **argv) {
    if (argc < 3) { term_printf("usage: mv source... destination\n"); return 1; }
    char dst[320];
    if (get_path_arg(argv[argc - 1], dst, sizeof(dst)) != 0) { term_printf("mv: invalid destination\n"); return 1; }
    int dst_is_dir = fs_is_dir(dst);
    if (argc > 3 && !dst_is_dir) { term_printf("mv: target '%s' is not a directory\n", argv[argc - 1]); return 1; }
    int rc = 0;
    for (int i = 1; i < argc - 1; i++) {
        char src[320], target[640];
        if (get_path_arg(argv[i], src, sizeof(src)) != 0) { term_printf("mv: invalid source\n"); rc = 1; continue; }
        int si = fs_lookup(src);
        if (si < 0) { term_printf("mv: cannot stat '%s': No such file or directory\n", argv[i]); rc = 1; continue; }
        if (strcmp(src, "/") == 0) { term_printf("mv: cannot move /\n"); rc = 1; continue; }
        snprintf(target, sizeof(target), "%s", dst);
        if (dst_is_dir) snprintf(target, sizeof(target), "%s/%s", dst, fs_nodes[si].name);
        if (strcmp(src, target) == 0) continue;
        int r = fs_rename(src, target);
        if (r != 0) { term_printf("mv: cannot move '%s' to '%s'%s\n", argv[i], argv[argc - 1], r == -2 ? " (directory conflict)" : ""); rc = 1; }
    }
    return rc;
}

int cmd_touch(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: touch file...\n"); return 1; }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char path[320];
        if (get_path_arg(argv[i], path, sizeof(path)) != 0) { term_printf("touch: invalid path\n"); rc = 1; continue; }
        int idx = fs_lookup(path);
        if (idx < 0) {
            if (fs_create(path, FS_TYPE_FILE) != 0) { term_printf("touch: cannot touch '%s'\n", argv[i]); rc = 1; }
        } else {
            fs_nodes[idx].modified = now_epoch();
        }
    }
    return rc;
}

int cmd_cat(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: cat file...\n"); return 1; }
    static char buf[FS_MAX_SIZE + 1];
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char path[320];
        if (get_path_arg(argv[i], path, sizeof(path)) != 0) { term_printf("cat: invalid path\n"); rc = 1; continue; }
        int n = fs_read_file(path, buf, FS_MAX_SIZE, 0);
        if (n < 0) {
            int idx = fs_lookup(path);
            if (idx >= 0 && fs_nodes[idx].type == FS_TYPE_DIR) term_printf("cat: %s: Is a directory\n", argv[i]);
            else term_printf("cat: %s: No such file or directory\n", argv[i]);
            rc = 1; continue;
        }
        for (int k = 0; k < n; k++) term_putc(buf[k]);
        if (n > 0 && buf[n - 1] != '\n') term_putc('\n');
    }
    return rc;
}

int cmd_echo(int argc, char **argv) {
    int newline = 1, escapes = 0, argi = 1;
    while (argi < argc && argv[argi][0] == '-' && argv[argi][1]) {
        if (strcmp(argv[argi], "-n") == 0) { newline = 0; argi++; }
        else if (strcmp(argv[argi], "-e") == 0) { escapes = 1; argi++; }
        else if (strcmp(argv[argi], "-ne") == 0 || strcmp(argv[argi], "-en") == 0) { newline = 0; escapes = 1; argi++; }
        else break;
    }
    for (int i = argi; i < argc; i++) {
        if (i > argi) term_putc(' ');
        const char *s = argv[i];
        for (; *s; s++) {
            if (escapes && *s == '\\' && s[1]) {
                s++;
                if (*s == 'n') term_putc('\n');
                else if (*s == 't') term_putc('\t');
                else if (*s == 'r') term_putc('\r');
                else if (*s == '\\') term_putc('\\');
                else if (*s == 'e') term_putc(27);
                else { term_putc('\\'); term_putc(*s); }
            } else term_putc(*s);
        }
    }
    if (newline) term_putc('\n');
    return 0;
}

static void find_walk(const char *path, const char *name, const char *pattern, int has_pat) {
    int idx = fs_lookup(path);
    if (idx < 0) return;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (!has_pat || glob_match(pattern, base[0] ? base : "/")) term_printf("%s\n", path);
    if (fs_nodes[idx].type != FS_TYPE_DIR) return;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_nodes[i].used || fs_nodes[i].parent != idx) continue;
        char child[320];
        if (strcmp(path, "/") == 0) snprintf(child, sizeof(child), "/%s", fs_nodes[i].name);
        else snprintf(child, sizeof(child), "%s/%s", path, fs_nodes[i].name);
        find_walk(child, name, pattern, has_pat);
    }
    (void)name;
}

int cmd_find(int argc, char **argv) {
    char start[320];
    const char *pattern = NULL;
    int argi = 1;
    if (argi < argc && argv[argi][0] != '-') {
        if (get_path_arg(argv[argi], start, sizeof(start)) != 0) { term_printf("find: invalid path\n"); return 1; }
        argi++;
    } else get_path_arg(".", start, sizeof(start));
    if (argi + 1 < argc && strcmp(argv[argi], "-name") == 0) { pattern = argv[argi + 1]; argi += 2; }
    if (fs_lookup(start) < 0) { term_printf("find: '%s': No such file or directory\n", start); return 1; }
    find_walk(start, "name", pattern, pattern != NULL);
    return 0;
}

int cmd_chmod(int argc, char **argv) {
    if (argc < 3) { term_printf("usage: chmod MODE file...\n"); return 1; }
    const char *ms = argv[1];
    int numeric = 1;
    for (const char *p = ms; *p; p++) if (*p < '0' || *p > '7') numeric = 0;
    int rc = 0;
    for (int i = 2; i < argc; i++) {
        char path[320];
        if (get_path_arg(argv[i], path, sizeof(path)) != 0) { term_printf("chmod: invalid path\n"); rc = 1; continue; }
        int idx = fs_lookup(path);
        if (idx < 0) { term_printf("chmod: cannot access '%s': No such file or directory\n", argv[i]); rc = 1; continue; }
        if (numeric) {
            uint32_t m = 0;
            for (const char *p = ms; *p; p++) m = (m << 3) | (uint32_t)(*p - '0');
            fs_nodes[idx].mode = m & 0777;
        } else {
            uint32_t m = fs_nodes[idx].mode;
            const char *p = ms;
            int who = 0;
            while (*p == 'u' || *p == 'g' || *p == 'o' || *p == 'a') {
                if (*p == 'u') who |= 0700;
                if (*p == 'g') who |= 0070;
                if (*p == 'o') who |= 0007;
                if (*p == 'a') who |= 0777;
                p++;
            }
            if (!who) who = 0777;
            while (*p) {
                char op = *p++;
                uint32_t bits = 0;
                while (*p == 'r' || *p == 'w' || *p == 'x') {
                    if (*p == 'r') bits |= 0444;
                    if (*p == 'w') bits |= 0222;
                    if (*p == 'x') bits |= 0111;
                    p++;
                }
                bits &= who;
                if (op == '+') m |= bits;
                else if (op == '-') m &= ~bits;
                else if (op == '=') m = (m & ~who) | bits;
                else { term_printf("chmod: invalid mode '%s'\n", ms); return 1; }
            }
            fs_nodes[idx].mode = m & 0777;
        }
    }
    return rc;
}

static int parse_uid(const char *s) {
    if (strcmp(s, "root") == 0) return 0;
    if (strcmp(s, "guest") == 0) return 1000;
    return atoi(s);
}

int cmd_chown(int argc, char **argv) {
    if (argc < 3) { term_printf("usage: chown user[:group] file...\n"); return 1; }
    char spec[64];
    strncpy(spec, argv[1], sizeof(spec) - 1); spec[sizeof(spec) - 1] = 0;
    char *colon = strchr(spec, ':');
    const char *gs = NULL;
    if (colon) { *colon = 0; gs = colon + 1; }
    int uid = parse_uid(spec);
    int gid = gs && *gs ? parse_uid(gs) : uid;
    int rc = 0;
    for (int i = 2; i < argc; i++) {
        char path[320];
        if (get_path_arg(argv[i], path, sizeof(path)) != 0) { term_printf("chown: invalid path\n"); rc = 1; continue; }
        int idx = fs_lookup(path);
        if (idx < 0) { term_printf("chown: cannot access '%s': No such file or directory\n", argv[i]); rc = 1; continue; }
        fs_nodes[idx].uid = uid;
        fs_nodes[idx].gid = gid;
    }
    return rc;
}

int cmd_df(int argc, char **argv) {
    (void)argc; (void)argv;
    uint32_t nodes = 0, bytes = 0, cap = 0;
    fs_stats(&nodes, &bytes, &cap);
    uint64_t total, used, fr;
    pmm_stats(&total, &used, &fr);
    term_printf("%-12s %10s %10s %10s  %s\n", "Filesystem", "Size", "Used", "Avail", "Mounted on");
    term_printf("%-12s %9uN %9uN %9uN  /\n", "ramfs", (unsigned)FS_MAX_NODES - 1, nodes, (unsigned)FS_MAX_NODES - 1 - nodes);
    term_printf("%-12s %9lluK %9lluK %9lluK  /dev/ram0 (data bytes)\n", "ramfs-data",
                (unsigned long long)((uint64_t)FS_MAX_NODES * FS_MAX_SIZE / 1024),
                (unsigned long long)(bytes / 1024),
                (unsigned long long)((uint64_t)FS_MAX_NODES * FS_MAX_SIZE / 1024 - bytes / 1024));
    term_printf("%-12s %9lluK %9lluK %9lluK  physical memory\n", "mem", (unsigned long long)total,
                (unsigned long long)used, (unsigned long long)fr);
    if (ata_present()) {
        uint32_t snap = fs_disk_sectors_used();
        uint32_t total_mib = ata_sectors() / 2048;
        uint32_t avail_mib = total_mib > (snap + 2047) / 2048 ? total_mib - (snap + 2047) / 2048 : 0;
        term_printf("%-12s %9uM %9uK %9uM  /dev/hda (disk0)\n", "prefixfs", total_mib,
                    snap / 2, avail_mib);
    } else {
        term_printf("%-12s %10s %10s %10s  /dev/hda (not attached)\n", "disk0", "-", "-", "-");
    }
    return 0;
}

int cmd_du(int argc, char **argv) {
    const char *target = argc > 1 ? argv[argc - 1] : ".";
    char path[320];
    if (get_path_arg(target, path, sizeof(path)) != 0) { term_printf("du: invalid path\n"); return 1; }
    int files = 0, dirs = 0; uint64_t bytes = 0;
    if (fs_count(path, &files, &dirs, &bytes) != 0) { term_printf("du: cannot access '%s'\n", target); return 1; }
    term_printf("%lluK\t%s (%d files, %d dirs)\n", (unsigned long long)((bytes + 1023) / 1024), target, files, dirs);
    return 0;
}

int cmd_mount(int argc, char **argv) {
    if (argc == 1) {
        term_printf("ramfs on / type ramfs (rw,relatime,nodes=%d,max_file=%uK)\n", FS_MAX_NODES - 1, FS_MAX_SIZE / 1024);
        if (ata_present()) term_printf("disk0 (/dev/hda) ready: 'mount disk0 /' loads the PrefixFS snapshot, 'umount /' saves it\n");
        else term_printf("disk0 is not attached\n");
        return 0;
    }
    if (strcmp(argv[1], "-a") == 0 || strcmp(argv[1], "disk0") == 0 || strcmp(argv[1], "/dev/hda") == 0 ||
        (argc >= 3 && (strcmp(argv[1], "disk0") == 0 || strcmp(argv[1], "/dev/hda") == 0))) {
        if (!ata_present()) { term_printf("mount: /dev/hda not present (start QEMU with -drive file=prefix.img,format=raw,if=ide)\n"); return 1; }
        int r = fs_load_disk();
        if (r == 0) {
            int n = 0; for (int i = 1; i < FS_MAX_NODES; i++) if (fs_nodes[i].used) n++;
            term_printf("mounted prefixfs snapshot from /dev/hda on / (%d nodes)\n", n);
            sh_load_banner();
            return 0;
        }
        if (r == -2) term_printf("mount: /dev/hda has no valid PrefixFS snapshot\n");
        else term_printf("mount: failed to read /dev/hda\n");
        return 1;
    }
    term_printf("usage: mount [disk0 /] | mount -a | mount\n");
    return 1;
}

int cmd_umount(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "-") != 0 && strcmp(argv[1], "/") != 0 &&
        strcmp(argv[1], "disk0") != 0 && strcmp(argv[1], "/dev/hda") != 0) {
        term_printf("umount: %s is not mounted by PrefixOS\n", argv[1]);
        return 1;
    }
    if (!ata_present()) { term_printf("umount: /dev/hda not present\n"); return 1; }
    int r = fs_save_disk();
    if (r == 0) {
        term_printf("umount: saved PrefixFS snapshot to /dev/hda LBA %u (%u KiB)\n", fs_disk_base_lba(), fs_disk_sectors_used() / 2);
        return 0;
    }
    if (r == -2) term_printf("umount: snapshot does not fit on disk\n");
    else term_printf("umount: disk write failed\n");
    return 1;
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void fdisk_list(void) {
    if (!ata_present()) { term_printf("fdisk: no ATA disk (attach -drive file=prefix.img,format=raw,if=ide)\n"); return; }
    char info[96]; ata_info(info, sizeof(info));
    term_printf("Disk /dev/hda: %s\n", info);
    static uint8_t mbr[512];
    if (ata_read_sector(0, mbr) != 0) { term_printf("fdisk: cannot read MBR\n"); return; }
    int sig_ok = mbr[510] == 0x55 && mbr[511] == 0xAA;
    term_printf("Units: sectors of 1 * 512 bytes; MBR signature %s\n", sig_ok ? "OK (0xAA55)" : "missing");
    if (!sig_ok) { term_printf("No MBR found. Run 'fdisk init' to write a PrefixFS partition table.\n"); return; }
    term_printf("Device      Boot Start       End     Sectors   Size  Type\n");
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = mbr + 446 + i * 16;
        uint8_t type = e[4];
        uint32_t start = rd32(e + 8), count = rd32(e + 12);
        if (!type || !count) continue;
        uint32_t end = start + count - 1;
        char tname[16];
        if (type == 0x7F) strcpy(tname, "PrefixFS");
        else if (type == 0x83) strcpy(tname, "Linux");
        else if (type == 0x0C || type == 0x0B) strcpy(tname, "FAT32");
        else if (type == 0x0E || type == 0x06 || type == 0x04) strcpy(tname, "FAT16");
        else if (type == 0xEF) strcpy(tname, "EFI");
        else snprintf(tname, sizeof(tname), "0x%02x", type);
        term_printf("/dev/hda%-2d  %-4s %6u %9u %9u %5uM  %s\n", i + 1, (e[0] & 0x80) ? "*" : "",
                    start, end, count, count / 2048, tname);
        if (type == 0x7F)
            term_printf("  PrefixFS snapshot area: LBA %u (%u KiB used by current RAM file system)\n", start, fs_disk_sectors_used() / 2);
    }
}

static int fdisk_init(void) {
    if (!ata_present()) { term_printf("fdisk: no ATA disk\n"); return 1; }
    if (ata_sectors() < 8192) { term_printf("fdisk: disk is too small (need at least 4 MiB)\n"); return 1; }
    static uint8_t mbr[512];
    memset(mbr, 0, sizeof(mbr));
    uint8_t *e = mbr + 446;
    e[0] = 0x00;
    e[1] = 0xFE; e[2] = 0xFF; e[3] = 0xFF;
    e[4] = 0x7F;
    e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF;
    wr32(e + 8, 2048);
    wr32(e + 12, ata_sectors() - 2048);
    mbr[510] = 0x55; mbr[511] = 0xAA;
    if (ata_write_sector(0, mbr) != 0) { term_printf("fdisk: failed to write MBR\n"); return 1; }
    term_printf("fdisk: wrote MBR with partition 1 (PrefixFS, type 0x7f, LBA 2048..%u)\n", ata_sectors() - 1);
    return 0;
}

int cmd_fdisk(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "-l") == 0) { fdisk_list(); return 0; }
    if (argc >= 2 && strcmp(argv[1], "init") == 0) return fdisk_init();
    term_printf("usage: fdisk -l      list MBR partitions on /dev/hda\n");
    term_printf("       fdisk init    write one PrefixFS partition starting at LBA 2048\n");
    return argc >= 2 ? 1 : 0;
}

int cmd_stat(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: stat file...\n"); return 1; }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char path[320];
        if (get_path_arg(argv[i], path, sizeof(path)) != 0) { rc = 1; continue; }
        int idx = fs_lookup(path);
        if (idx < 0) { term_printf("stat: cannot stat '%s': No such file or directory\n", argv[i]); rc = 1; continue; }
        fs_node_t *f = &fs_nodes[idx];
        char m[11], db[16], tb[16], ub[16], gb[16];
        mode_str(f->type, f->mode, m);
        format_datetime(f->modified, db, tb);
        term_printf("  File: %s\n  Size: %u\tType: %s\nAccess: (%04o/%s)  Uid: %d(%s)  Gid: %d(%s)\nModify: %s %s UTC\n",
                    path, f->size, f->type == FS_TYPE_DIR ? "directory" : "regular file",
                    f->mode, m, f->uid, uid_name(f->uid, ub, sizeof(ub)), f->gid, uid_name(f->gid, gb, sizeof(gb)), db, tb);
    }
    return rc;
}

static void tree_walk(const char *path, int depth, int *dirs, int *files) {
    int idx = fs_lookup(path);
    if (idx < 0 || fs_nodes[idx].type != FS_TYPE_DIR) return;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_nodes[i].used || fs_nodes[i].parent != idx) continue;
        for (int d = 0; d < depth; d++) term_printf("    ");
        term_printf("|-- ");
        if (fs_nodes[i].type == FS_TYPE_DIR) { term_printf("\033[1;34m%s/\033[0m\n", fs_nodes[i].name); (*dirs)++; }
        else { term_printf("%s\n", fs_nodes[i].name); (*files)++; }
        if (fs_nodes[i].type == FS_TYPE_DIR && depth < 5) {
            char child[320];
            if (strcmp(path, "/") == 0) snprintf(child, sizeof(child), "/%s", fs_nodes[i].name);
            else snprintf(child, sizeof(child), "%s/%s", path, fs_nodes[i].name);
            tree_walk(child, depth + 1, dirs, files);
        }
    }
}

int cmd_tree(int argc, char **argv) {
    char path[320];
    const char *shown = argc > 1 ? argv[1] : ".";
    if (get_path_arg(shown, path, sizeof(path)) != 0) { term_printf("tree: invalid path\n"); return 1; }
    int idx = fs_lookup(path);
    if (idx < 0) { term_printf("tree: '%s': No such file or directory\n", shown); return 1; }
    int dirs = 0, files = 0;
    if (fs_nodes[idx].type == FS_TYPE_DIR) {
        term_printf("\033[1;34m%s\033[0m\n", shown);
        tree_walk(path, 0, &dirs, &files);
    } else { term_printf("%s\n", shown); files = 1; }
    term_printf("\n%d directories, %d files\n", dirs, files);
    return 0;
}

int cmd_wc(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: wc file...\n"); return 1; }
    static char buf[FS_MAX_SIZE + 1];
    int total_l = 0, total_w = 0, total_c = 0;
    for (int i = 1; i < argc; i++) {
        char path[320];
        if (get_path_arg(argv[i], path, sizeof(path)) != 0) { term_printf("wc: invalid path\n"); continue; }
        int n = fs_read_file(path, buf, FS_MAX_SIZE, 0);
        if (n < 0) { term_printf("wc: %s: cannot read\n", argv[i]); continue; }
        int lines = 0, words = 0, inword = 0;
        for (int k = 0; k < n; k++) {
            char c = buf[k];
            if (c == '\n') lines++;
            if (is_space((uint8_t)c)) inword = 0; else if (!inword) { inword = 1; words++; }
        }
        term_printf("%7d %7d %7d %s\n", lines, words, n, argv[i]);
        total_l += lines; total_w += words; total_c += n;
    }
    if (argc > 2) term_printf("%7d %7d %7d total\n", total_l, total_w, total_c);
    return 0;
}

int cmd_grep(int argc, char **argv) {
    int show_num = 0, icase = 0, invert = 0, argi = 1;
    while (argi < argc && argv[argi][0] == '-' && argv[argi][1]) {
        for (const char *f = argv[argi] + 1; *f; f++) {
            if (*f == 'n') show_num = 1;
            else if (*f == 'i') icase = 1;
            else if (*f == 'v') invert = 1;
            else { term_printf("grep: invalid option -- '%c'\n", *f); return 1; }
        }
        argi++;
    }
    if (argc - argi < 2) { term_printf("usage: grep [-niv] pattern file...\n"); return 1; }
    const char *pat = argv[argi++];
    static char buf[FS_MAX_SIZE + 1];
    int found = 0;
    for (int fi = argi; fi < argc; fi++) {
        char path[320];
        if (get_path_arg(argv[fi], path, sizeof(path)) != 0) { term_printf("grep: invalid path\n"); continue; }
        int n = fs_read_file(path, buf, FS_MAX_SIZE, 0);
        if (n < 0) { term_printf("grep: %s: cannot read\n", argv[fi]); continue; }
        int line_no = 1; char *p = buf;
        while (p < buf + n) {
            char *e = p;
            while (e < buf + n && *e != '\n') e++;
            char saved = (e < buf + n) ? *e : 0;
            if (e < buf + n) *e = 0;
            int match;
            if (icase) {

                static char lbuf[FS_MAX_SIZE + 1];
                strncpy(lbuf, p, FS_MAX_SIZE); lbuf[FS_MAX_SIZE] = 0;
                for (char *q = lbuf; *q; q++) *q = (char)to_lower((uint8_t)*q);
                char lpat[128]; strncpy(lpat, pat, sizeof(lpat) - 1); lpat[sizeof(lpat) - 1] = 0;
                for (char *q = lpat; *q; q++) *q = (char)to_lower((uint8_t)*q);
                match = strstr(lbuf, lpat) != NULL;
            } else {
                match = strstr(p, pat) != NULL;
            }
            if (invert) match = !match;
            if (match) {
                found = 1;
                if (argc - argi > 1) term_printf("%s:", argv[fi]);
                if (show_num) term_printf("%d:", line_no);
                term_printf("%s\n", p);
            }
            if (e < buf + n) { *e = saved; p = e + 1; } else break;
            line_no++;
        }
    }
    return found ? 0 : 1;
}

static int print_head_lines(const char *path, const char *shown, int nlines, int tail) {
    static char buf[FS_MAX_SIZE + 1];
    int n = fs_read_file(path, buf, FS_MAX_SIZE, 0);
    if (n < 0) { term_printf("%s: %s: cannot read\n", tail ? "tail" : "head", shown); return 1; }
    if (n) buf[n] = 0;
    int start = 0, line = 1;
    if (tail) {

        char *p = buf;
        char *starts[512]; int count = 0;
        starts[count++] = p;
        while (*p) {
            if (*p == '\n' && p[1]) { if (count < 512) starts[count++] = p + 1; }
            p++;
        }
        if (count > nlines) start = (int)(starts[count - nlines] - buf);
    }
    for (int i = start; i < n; i++) {
        if (!tail && line > nlines) break;
        term_putc(buf[i]);
        if (buf[i] == '\n') line++;
    }
    if (n > 0 && buf[n - 1] != '\n') term_putc('\n');
    return 0;
}

int cmd_head(int argc, char **argv) {
    int nlines = 10, argi = 1;
    if (argi + 1 < argc && strcmp(argv[argi], "-n") == 0) { nlines = atoi(argv[argi + 1]); argi += 2; }
    else if (argi < argc && argv[argi][0] == '-' && is_digit((uint8_t)argv[argi][1])) { nlines = atoi(argv[argi] + 1); argi++; }
    if (nlines < 1) nlines = 1;
    if (argi >= argc) { term_printf("usage: head [-n N] file...\n"); return 1; }
    int rc = 0;
    for (; argi < argc; argi++) {
        char path[320];
        if (get_path_arg(argv[argi], path, sizeof(path)) != 0) { rc = 1; continue; }
        if (print_head_lines(path, argv[argi], nlines, 0) != 0) rc = 1;
    }
    return rc;
}

int cmd_tail(int argc, char **argv) {
    int nlines = 10, argi = 1;
    if (argi + 1 < argc && strcmp(argv[argi], "-n") == 0) { nlines = atoi(argv[argi + 1]); argi += 2; }
    else if (argi < argc && argv[argi][0] == '-' && is_digit((uint8_t)argv[argi][1])) { nlines = atoi(argv[argi] + 1); argi++; }
    if (nlines < 1) nlines = 1;
    if (argi >= argc) { term_printf("usage: tail [-n N] file...\n"); return 1; }
    int rc = 0;
    for (; argi < argc; argi++) {
        char path[320];
        if (get_path_arg(argv[argi], path, sizeof(path)) != 0) { rc = 1; continue; }
        if (print_head_lines(path, argv[argi], nlines, 1) != 0) rc = 1;
    }
    return rc;
}
