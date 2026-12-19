#include "kernel.h"
#include "cmd.h"
#include "io.h"
#include "syscall.h"
#include "logo.h"

int shell_logged_in;
char shell_user[32] = "root";
char shell_banner[128] = "Welcome to PrefixOS 1.0 (type 'help' for commands)";
volatile int shell_force_login;
volatile int shell_running_cmd;
volatile int system_halted;

int sh_layout_mode;
int sh_theme_index;

static char cwd[256] = "/home/root";
static char oldpwd[256] = "/home/root";




#define ENV_MAX 64
typedef struct { char name[32]; char value[192]; } env_t;
static env_t envs[ENV_MAX];
static int env_count;

#define ALIAS_MAX 32
typedef struct { char name[24]; char value[160]; } alias_t;
static alias_t aliases[ALIAS_MAX];
static int alias_count;

#define BIND_MAX 24
typedef struct { int key; char action[160]; } bind_t;
static bind_t binds[BIND_MAX];
static int bind_count;

#define HIST_MAX 64
static char history[HIST_MAX][256];
static int hist_count;
static int hist_head;

int sh_getenv(const char *name, char *out, size_t n) {
    for (int i = 0; i < env_count; i++) {
        if (strcmp(envs[i].name, name) == 0) {
            if (out && n) { strncpy(out, envs[i].value, n - 1); out[n - 1] = 0; }
            return 1;
        }
    }
    if (out && n) out[0] = 0;
    return 0;
}

void sh_setenv(const char *name, const char *value) {
    if (!name || !*name) return;
    for (int i = 0; i < env_count; i++) {
        if (strcmp(envs[i].name, name) == 0) {
            strncpy(envs[i].value, value ? value : "", sizeof(envs[i].value) - 1);
            envs[i].value[sizeof(envs[i].value) - 1] = 0;
            return;
        }
    }
    if (env_count >= ENV_MAX) return;
    env_t *e = &envs[env_count++];
    strncpy(e->name, name, sizeof(e->name) - 1); e->name[sizeof(e->name) - 1] = 0;
    strncpy(e->value, value ? value : "", sizeof(e->value) - 1); e->value[sizeof(e->value) - 1] = 0;
}

void sh_unsetenv(const char *name) {
    for (int i = 0; i < env_count; i++) {
        if (strcmp(envs[i].name, name) == 0) {
            for (int j = i; j + 1 < env_count; j++) envs[j] = envs[j + 1];
            env_count--;
            return;
        }
    }
}

static void sh_env_reset(void) {
    env_count = 0;
    sh_setenv("USER", "root");
    sh_setenv("HOME", "/home/root");
    sh_setenv("SHELL", "/bin/psh");
    sh_setenv("PATH", "/bin:/pkg");
    sh_setenv("EDITOR", "nano");
    sh_setenv("TERM", "prefix-vga");
    sh_setenv("PKG_REPO", "http://10.0.2.2:8000/pkgs");
    sh_setenv("THEME", "dark");
    sh_setenv("LANG", "en");
    sh_setenv("?", "0");
}

void sh_add_alias(const char *name, const char *value) {
    if (!name || !*name) return;
    for (int i = 0; i < alias_count; i++) {
        if (strcmp(aliases[i].name, name) == 0) {
            strncpy(aliases[i].value, value ? value : "", sizeof(aliases[i].value) - 1);
            aliases[i].value[sizeof(aliases[i].value) - 1] = 0;
            return;
        }
    }
    if (alias_count >= ALIAS_MAX) return;
    strncpy(aliases[alias_count].name, name, sizeof(aliases[0].name) - 1);
    aliases[alias_count].name[sizeof(aliases[0].name) - 1] = 0;
    strncpy(aliases[alias_count].value, value ? value : "", sizeof(aliases[0].value) - 1);
    aliases[alias_count].value[sizeof(aliases[0].value) - 1] = 0;
    alias_count++;
}

int sh_alias_count(void) { return alias_count; }
const char *sh_alias_name(int idx) { return (idx >= 0 && idx < alias_count) ? aliases[idx].name : ""; }
const char *sh_alias_value(int idx) { return (idx >= 0 && idx < alias_count) ? aliases[idx].value : ""; }

int sh_remove_alias(const char *name) {
    for (int i = 0; i < alias_count; i++) {
        if (strcmp(aliases[i].name, name) == 0) {
            for (int j = i; j + 1 < alias_count; j++) aliases[j] = aliases[j + 1];
            alias_count--;
            return 0;
        }
    }
    return -1;
}

int sh_add_bind(int key, const char *action) {
    if (key < 1 || key > 26 || !action || !*action) return -1;
    for (int i = 0; i < bind_count; i++) {
        if (binds[i].key == key) {
            strncpy(binds[i].action, action, sizeof(binds[i].action) - 1);
            binds[i].action[sizeof(binds[i].action) - 1] = 0;
            return 0;
        }
    }
    if (bind_count >= BIND_MAX) return -1;
    binds[bind_count].key = key;
    strncpy(binds[bind_count].action, action, sizeof(binds[0].action) - 1);
    binds[bind_count].action[sizeof(binds[0].action) - 1] = 0;
    bind_count++;
    return 0;
}

const char *sh_lookup_bind(int key) {
    for (int i = 0; i < bind_count; i++) if (binds[i].key == key) return binds[i].action;
    return NULL;
}


static int sh_try_bind_line(const char *t, int verbose) {
    if (strncmp(t, "bind", 4) != 0 || (t[4] != ' ' && t[4] != '\t')) return 0;
    const char *p = t + 4;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '^' || !p[1]) {
        if (verbose) term_printf("bind: usage: bind ^K command\n");
        return 1;
    }
    char c = p[1];
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (c < 'a' || c > 'z') {
        if (verbose) term_printf("bind: key must be ^A through ^Z\n");
        return 1;
    }
    int key = c - 'a' + 1;
    p += 2;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) {
        if (verbose) term_printf("bind: missing command after key\n");
        return 1;
    }
    sh_add_bind(key, p);
    if (verbose) term_printf("bind: ^%c -> %s\n", c - 'a' + 'A', p);
    return 1;
}

void sh_add_history(const char *line) {
    if (!line || !*line) return;
    if (hist_count > 0) {
        int last = (hist_head - 1 + HIST_MAX) % HIST_MAX;
        if (strcmp(history[last], line) == 0) return;
    }
    strncpy(history[hist_head], line, 255);
    history[hist_head][255] = 0;
    hist_head = (hist_head + 1) % HIST_MAX;
    if (hist_count < HIST_MAX) hist_count++;
}

int sh_history_count(void) { return hist_count; }

const char *sh_history_get(int index) {
    int start = (hist_head - hist_count + HIST_MAX) % HIST_MAX;
    if (index < 0 || index >= hist_count) return "";
    return history[(start + index) % HIST_MAX];
}




typedef struct {
    const char *name;
    uint8_t pal[16];
    uint8_t fg, bg;
    uint8_t status_fg, status_bg;
} theme_t;

static const theme_t themes[] = {
    { "dark",      { 0, 4, 2, 6, 1, 5, 3, 7, 8, 12, 10, 14, 9, 13, 11, 15 }, 7, 0, 0, 7 },
    { "solarized", { 0, 4, 2, 3, 4, 5, 14, 7, 8, 12, 10, 11, 9, 13, 6, 15 }, 7, 1, 3, 7 },
    { "neon",      { 0, 12, 10, 14, 9, 13, 11, 15, 8, 12, 10, 14, 9, 13, 11, 15 }, 10, 0, 0, 10 },
    { "amber",     { 0, 4, 6, 6, 6, 6, 6, 14, 8, 12, 14, 14, 6, 6, 14, 15 }, 6, 0, 0, 6 },
    { "matrix",    { 0, 2, 10, 10, 2, 2, 10, 15, 8, 10, 10, 10, 2, 10, 10, 15 }, 10, 0, 0, 10 },
    { "light",     { 0, 4, 2, 6, 1, 5, 3, 7, 8, 12, 10, 14, 9, 13, 11, 15 }, 0, 7, 7, 0 },
};
#define THEME_COUNT ((int)(sizeof(themes) / sizeof(themes[0])))

int sh_theme_count(void) { return THEME_COUNT; }
const char *sh_theme_name(int idx) { return (idx >= 0 && idx < THEME_COUNT) ? themes[idx].name : "dark"; }

int sh_set_theme(const char *name) {
    if (!name) return -1;
    for (int i = 0; i < THEME_COUNT; i++) {
        if (strcasecmp(themes[i].name, name) == 0) {
            sh_theme_index = i;
            term_set_palette(themes[i].pal, themes[i].fg, themes[i].bg);
            sh_setenv("THEME", themes[i].name);
            return i;
        }
    }
    return -1;
}

void sh_show_theme(void) {
    term_printf("Current theme: \033[1m%s\033[0m\nAvailable themes:", sh_theme_name(sh_theme_index));
    for (int i = 0; i < THEME_COUNT; i++) term_printf(" %s%s", i == sh_theme_index ? "*" : "", themes[i].name);
    term_printf("\n");
}

static uint8_t text_attr(void) {
    return term_make_attr(themes[sh_theme_index].fg, themes[sh_theme_index].bg);
}
static uint8_t title_attr(void) {
    return term_make_attr((uint8_t)(themes[sh_theme_index].fg < 8 ? themes[sh_theme_index].fg + 8 : themes[sh_theme_index].fg), themes[sh_theme_index].bg);
}
static uint8_t status_attr(void) {
    return term_make_attr(themes[sh_theme_index].status_fg, themes[sh_theme_index].status_bg);
}

const char *sh_home(void) {
    static char home[96];
    if (!sh_getenv("HOME", home, sizeof(home)) || home[0] != '/') strcpy(home, "/home/root");
    return home;
}

void shell_set_cwd(const char *path) { strncpy(cwd, path, sizeof(cwd) - 1); cwd[sizeof(cwd) - 1] = 0; }
const char *shell_get_cwd(void) { return cwd; }

void shell_expand_path(const char *in, char *out, size_t outsz) {
    char tmp[384];
    if (!in || !*in) { strncpy(tmp, cwd, sizeof(tmp) - 1); tmp[sizeof(tmp) - 1] = 0; }
    else if (in[0] == '~' && (in[1] == '/' || in[1] == 0)) snprintf(tmp, sizeof(tmp), "%s%s", sh_home(), in + 1);
    else { strncpy(tmp, in, sizeof(tmp) - 1); tmp[sizeof(tmp) - 1] = 0; }
    if (fs_path_join(cwd, tmp, out, outsz) != 0) {
        strncpy(out, "/", outsz); out[outsz - 1] = 0;
    }
}




static void draw_monitor_pane(int top, int bottom, int left, int right) {
    int width = right - left + 1;
    char date[16], time[16];
    format_datetime(now_epoch(), date, time);
    uint32_t load = 0; cpu_stats(&load);
    uint64_t total, used, fr;
    pmm_stats(&total, &used, &fr);
    int running = sched_count_running();
    char ip[20]; strncpy(ip, net_ip_str(), sizeof(ip) - 1); ip[sizeof(ip) - 1] = 0;
    char rows[24][96];
    int n = 0;
    snprintf(rows[n++], 96, "PREFIXOS MONITOR");
    snprintf(rows[n++], 96, "%s %s UTC", date, time);
    snprintf(rows[n++], 96, "Uptime : %u sec", (unsigned)timer_uptime_seconds());
    snprintf(rows[n++], 96, "CPU    : %u%%", (unsigned)load);
    snprintf(rows[n++], 96, "Memory : %u / %u MiB", (unsigned)(used / 1024), (unsigned)(total / 1024));
    snprintf(rows[n++], 96, "Tasks  : %d runnable", running);
    snprintf(rows[n++], 96, "Network: %s", ip);
    snprintf(rows[n++], 96, "NAV    : help | ls | top");
    if (sh_layout_mode == 1) snprintf(rows[n++], 96, "Layout : horizontal split");
    else snprintf(rows[n++], 96, "Layout : vertical split");
    snprintf(rows[n++], 96, "Active : shell pane (focus)");
    snprintf(rows[n++], 96, "Detach : split-off");

    for (int r = top; r <= bottom && r < 24; r++) {
        char line[96];
        memset(line, ' ', (size_t)width);
        line[width] = 0;
        int idx = r - top;
        if (idx < n) {
            const char *s = rows[idx];
            int sl = (int)strlen(s);
            if (sl > width) sl = width;
            memcpy(line, s, (size_t)sl);
        }
        term_put_at(r, left, idx == 0 ? title_attr() : text_attr(), line);
        if (idx == 0) {
            for (int x = left; x <= right; x++) {
                char ch[2] = { rows[0][x - left] ? rows[0][x - left] : ' ', 0 };
                term_put_at(r, x, title_attr(), ch);
            }
        }
    }
}

void sh_refresh_panes(void) {
    if (!shell_logged_in) return;
    if (sh_layout_mode == 1) {
        for (int x = 0; x < 80; x++) term_put_at(12, x, status_attr(), " ");
        term_put_at(12, 0, status_attr(), "--- split-h: monitor above, shell below ---");
        draw_monitor_pane(1, 11, 0, 79);
    } else if (sh_layout_mode == 2) {
        for (int r = 1; r < 25; r++) {
            term_put_at(r, 40, status_attr(), "|");
            term_put_at(r, 41, status_attr(), " ");
        }
        draw_monitor_pane(1, 24, 42, 79);
    }
}

void ui_update_status(void) {
    if (!shell_logged_in) return;
    char left[200], line[81];
    char date[16], time[16];
    format_datetime(now_epoch(), date, time);
    uint32_t load = 0; cpu_stats(&load);
    uint64_t total, used, fr;
    pmm_stats(&total, &used, &fr);
    char ip[20]; strncpy(ip, net_ip_str(), sizeof(ip) - 1); ip[sizeof(ip) - 1] = 0;
    snprintf(left, sizeof(left), " PrefixOS %s | %s@prefixos | %s %s | CPU %u%% | MEM %uM/%uM | NET %s ",
             OS_VERSION, shell_user, date, time, (unsigned)load,
             (unsigned)(used / 1024), (unsigned)(total / 1024), net_has_ip() ? ip : "down");
    int len = (int)strlen(left);
    if (len > 80) len = 80;
    memset(line, ' ', 80);
    memcpy(line, left, (size_t)len);
    line[80] = 0;
    term_put_at(0, 0, status_attr(), line);
    if (sh_layout_mode) sh_refresh_panes();
}

void sh_apply_layout(int clear_shell) {
    if (clear_shell) { term_clear(); term_reset_attr(); }
    ui_update_status();
    if (sh_layout_mode == 1) {

        draw_monitor_pane(1, 11, 0, 79);
        for (int x = 0; x < 80; x++) term_put_at(12, x, status_attr(), " ");
        term_put_at(12, 0, status_attr(), "--- split-h: monitor above, shell below (focus) ---");
        term_set_region_ex(13, 24, 0, 79);
    } else if (sh_layout_mode == 2) {
        for (int r = 1; r < 25; r++) {
            term_put_at(r, 40, status_attr(), "|");
            term_put_at(r, 41, status_attr(), " ");
        }
        draw_monitor_pane(1, 24, 42, 79);
        term_set_region_ex(1, 24, 0, 39);
    } else {
        term_set_region_ex(1, 24, 0, 79);
    }
}

void sh_clear_screen(void) {
    term_clear();
    term_reset_attr();
    term_show_cursor(1);
    sh_apply_layout(0);
    ui_update_status();
}

void sh_set_banner(const char *text) {
    if (!text) return;
    strncpy(shell_banner, text, sizeof(shell_banner) - 1);
    shell_banner[sizeof(shell_banner) - 1] = 0;
}

void sh_load_banner(void) {
    char buf[160];
    int n = fs_read_file("/etc/banner", buf, sizeof(buf) - 1, 0);
    if (n > 0) {
        buf[n] = 0;
        char *nl = strchr(buf, '\n');
        if (nl) *nl = 0;
        sh_set_banner(buf);
    }
}

void sh_print_kv(const char *key, const char *value) {
    term_printf("\033[1;36m%-12s\033[0m %s\n", key, value);
}




static int split_line(const char *line, char **argv, int maxargs, int expand) {
    int argc = 0;
    const char *p = line;
    static char argbuf[SH_MAX_ARGS][512];
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (argc >= maxargs) break;
        char *o = argbuf[argc];
        size_t oi = 0;
        int quote = 0, started = 0;
        while (*p) {
            char c = *p;
            if (!quote && (c == ' ' || c == '\t')) break;
            if (!quote && c == '#') { p = ""; break; }
            if (!quote && c == '/' && p[1] == '/') { p = ""; break; }
            if (c == '\'' && quote != '"') {
                if (quote == '\'') { quote = 0; p++; continue; }
                quote = '\''; started = 1; p++; continue;
            }
            if (c == '"' && quote != '\'') {
                if (quote == '"') { quote = 0; p++; continue; }
                quote = '"'; started = 1; p++; continue;
            }
            if (c == '\\' && quote != '\'' && p[1]) { p++; c = *p; }
            if (c == '~' && expand && oi == 0 && !quote && (p[1] == '/' || p[1] == 0 || p[1] == ' ' || p[1] == '\t')) {
                const char *h = sh_home();
                while (*h && oi < 500) o[oi++] = *h++;
                started = 1; p++;
                continue;
            }
            if (c == '$' && quote != '\'' && expand) {
                p++;
                char name[48]; int ni = 0;
                if (*p == '{') {
                    p++;
                    while (*p && *p != '}' && ni < 47) name[ni++] = *p++;
                    if (*p == '}') p++;
                } else if (*p == '?') {
                    name[ni++] = '?'; p++;
                } else {
                    while ((is_alnum((uint8_t)*p) || *p == '_') && ni < 47) name[ni++] = *p++;
                }
                name[ni] = 0;
                char val[192];
                if (ni && sh_getenv(name, val, sizeof(val))) {
                    for (size_t k = 0; val[k] && oi < 500; k++) o[oi++] = val[k];
                }
                started = 1;
                continue;
            }
            if (oi < 500) o[oi++] = c;
            started = 1;
            p++;
        }
        o[oi] = 0;
        if (started) argv[argc++] = o;
    }
    return argc;
}




static int visible_len(const char *s) {
    int n = 0;
    while (*s) {
        if (*s == 27) {
            s++;
            if (*s == '[') {
                s++;
                while (*s && !(*s >= '@' && *s <= '~')) s++;
                if (*s) s++;
            } else if (*s) s++;
        } else { n++; s++; }
    }
    return n;
}

static void set_waiting(int on) {
    int c = current_task;
    if (c >= 0 && tasks[c].used) tasks[c].waiting = on;
}

static void wait_one_tick(void) {
    set_waiting(1);
    __asm__ volatile("sti; hlt" ::: "memory");
    set_waiting(0);
}


static void rl_render(const char *prompt, int plen, int mask, const char *buf, int len, int cur,
                      int *start_row, int old_len) {
    int top, bottom, left, right;
    term_get_region(&top, &bottom, &left, &right);
    int width = right - left + 1;
    int total = plen + len;
    int end_row = *start_row + total / width;
    if (end_row > bottom) {
        int need = end_row - bottom;
        for (int i = 0; i < need; i++) term_scroll_up();
        *start_row -= need;
        if (*start_row < top) *start_row = top;
        old_len = 0;
    }
    term_set_cursor(*start_row, left);
    term_write(prompt);
    for (int i = 0; i < len; i++) term_putc(mask ? '*' : buf[i]);

    int old_total = plen + old_len;
    if (old_total > total) {
        uint8_t a = text_attr();
        for (int p = total; p < old_total; p++) {
            int r = *start_row + p / width;
            int c = left + p % width;
            if (r <= bottom) term_put_at(r, c, a, " ");
        }
    }
    int cpos = plen + cur;
    term_set_cursor(*start_row + cpos / width, left + cpos % width);
}


static int read_line(const char *prompt, char *buf, size_t max, int echo, int use_history,
                     char *forced, size_t forcedsz) {
    int plen = visible_len(prompt);
    int len = 0, cur = 0, old_len = 0;
    int start_row, start_col;
    term_get_cursor(&start_row, &start_col);
    int top, bottom, left, right;
    term_get_region(&top, &bottom, &left, &right);
    if (start_col != left) {
        term_putc('\n');
        term_get_cursor(&start_row, &start_col);
    }
    if (start_row < top || start_row > bottom) start_row = top;
    buf[0] = 0;
    int hidx = hist_count;
    char nav_saved[256];
    nav_saved[0] = 0;
    int in_nav = 0;
    uint64_t last_sec = now_epoch();

    rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
    for (;;) {
        int w = mouse_wheel_delta();
        if (w != 0) { term_scroll_view(w); continue; }
        int k = kbd_tryget();
        if (k < 0) {
            wait_one_tick();
            uint64_t s = now_epoch();
            if (shell_logged_in && s != last_sec) {
                last_sec = s;
                if (!term_view_active()) ui_update_status();
            }
            continue;
        }
        if (k == '\n' || k == '\r') {
            rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
            term_putc('\n');
            buf[len] = 0;
            return 0;
        }
        if (k == '\b' || k == 127) {
            if (cur > 0) {
                memmove(buf + cur - 1, buf + cur, (size_t)(len - cur));
                cur--; len--;
                old_len = len + 1;
                buf[len] = 0;
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
            }
            continue;
        }
        if (k == KEY_DELETE) {
            if (cur < len) {
                memmove(buf + cur, buf + cur + 1, (size_t)(len - cur - 1));
                len--;
                old_len = len + 1;
                buf[len] = 0;
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
            }
            continue;
        }
        if (k == KEY_LEFT) { if (cur > 0) cur--; rl_render(prompt, plen, !echo, buf, len, cur, &start_row, len); continue; }
        if (k == KEY_RIGHT) { if (cur < len) cur++; rl_render(prompt, plen, !echo, buf, len, cur, &start_row, len); continue; }
        if (k == KEY_HOME) { cur = 0; rl_render(prompt, plen, !echo, buf, len, cur, &start_row, len); continue; }
        if (k == KEY_END) { cur = len; rl_render(prompt, plen, !echo, buf, len, cur, &start_row, len); continue; }
        if (k == KEY_F2) { term_scroll_view(1); continue; }
        if (k == KEY_F1) { term_scroll_view(-1); continue; }

        if (k == 27) {
            rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
            term_putc('\n');
            return -1;
        }
        if (k >= 1 && k <= 26) {
            const char *act = sh_lookup_bind(k);
            if (act) {
                if (forced && forcedsz) { strncpy(forced, act, forcedsz - 1); forced[forcedsz - 1] = 0; }
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
                term_putc('\n');
                return 1;
            }
            if (k == 3) {
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
                term_write("^C\n");
                buf[0] = 0;
                return -1;
            }
            if (k == 12) {
                sh_clear_screen();
                term_get_region(&top, &bottom, &left, &right);
                start_row = top; old_len = 0;
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
                continue;
            }
            if (k == 21) {
                old_len = len; len = 0; cur = 0; buf[0] = 0;
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
                continue;
            }
            if (k == 4) {
                if (len == 0) { term_putc('\n'); return 2; }
                if (cur < len) {
                    memmove(buf + cur, buf + cur + 1, (size_t)(len - cur - 1));
                    len--; old_len = len + 1; buf[len] = 0;
                    rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
                }
                continue;
            }
            if (k == 1) { cur = 0; rl_render(prompt, plen, !echo, buf, len, cur, &start_row, len); continue; }
            if (k == 5) { cur = len; rl_render(prompt, plen, !echo, buf, len, cur, &start_row, len); continue; }
            if (k == 11) {
                old_len = len; len = cur; buf[len] = 0;
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
                continue;
            }
            continue;
        }
        if (k == KEY_UP || k == KEY_DOWN) {
            if (!use_history || hist_count == 0) continue;
            if (!in_nav) { strncpy(nav_saved, buf, sizeof(nav_saved) - 1); nav_saved[sizeof(nav_saved) - 1] = 0; in_nav = 1; hidx = hist_count; }
            if (k == KEY_UP) {
                if (hidx > 0) hidx--;
            } else {
                if (hidx < hist_count - 1) hidx++;
                else hidx = hist_count;
            }
            old_len = len;
            if (hidx >= hist_count) { strncpy(buf, nav_saved, max - 1); }
            else { strncpy(buf, sh_history_get(hidx), max - 1); }
            buf[max - 1] = 0;
            len = (int)strlen(buf); cur = len;
            rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
            continue;
        }
        if (k == '\t') {

            k = ' ';
        }
        if (k >= 32 && k < 127) {
            if (len + 1 < (int)max) {
                memmove(buf + cur + 1, buf + cur, (size_t)(len - cur));
                buf[cur] = (char)k;
                len++; cur++;
                buf[len] = 0;
                old_len = len - 1;
                rl_render(prompt, plen, !echo, buf, len, cur, &start_row, old_len);
            }
        }
    }
}




int shell_execute_args(int argc, char **argv) {
    if (argc <= 0 || !argv[0]) return 0;
    if (argv[0][0] == '\0') return 0;
    int rc = 127;
    const char *c = argv[0];


    if (!strcmp(c, "ls") || !strcmp(c, "dir")) rc = cmd_ls(argc, argv);
    else if (!strcmp(c, "cd") || !strcmp(c, "chdir")) rc = cmd_cd(argc, argv);
    else if (!strcmp(c, "pwd")) rc = cmd_pwd(argc, argv);
    else if (!strcmp(c, "mkdir")) rc = cmd_mkdir(argc, argv);
    else if (!strcmp(c, "rmdir")) rc = cmd_rmdir(argc, argv);
    else if (!strcmp(c, "rm") || !strcmp(c, "del")) rc = cmd_rm(argc, argv);
    else if (!strcmp(c, "cp") || !strcmp(c, "copy")) rc = cmd_cp(argc, argv);
    else if (!strcmp(c, "mv") || !strcmp(c, "move") || !strcmp(c, "ren")) rc = cmd_mv(argc, argv);
    else if (!strcmp(c, "touch")) rc = cmd_touch(argc, argv);
    else if (!strcmp(c, "cat") || !strcmp(c, "type")) rc = cmd_cat(argc, argv);
    else if (!strcmp(c, "echo")) rc = cmd_echo(argc, argv);
    else if (!strcmp(c, "find")) rc = cmd_find(argc, argv);
    else if (!strcmp(c, "chmod")) rc = cmd_chmod(argc, argv);
    else if (!strcmp(c, "chown")) rc = cmd_chown(argc, argv);
    else if (!strcmp(c, "df")) rc = cmd_df(argc, argv);
    else if (!strcmp(c, "du")) rc = cmd_du(argc, argv);
    else if (!strcmp(c, "mount")) rc = cmd_mount(argc, argv);
    else if (!strcmp(c, "umount")) rc = cmd_umount(argc, argv);
    else if (!strcmp(c, "fdisk")) rc = cmd_fdisk(argc, argv);
    else if (!strcmp(c, "stat")) rc = cmd_stat(argc, argv);
    else if (!strcmp(c, "tree")) rc = cmd_tree(argc, argv);
    else if (!strcmp(c, "wc")) rc = cmd_wc(argc, argv);
    else if (!strcmp(c, "grep")) rc = cmd_grep(argc, argv);
    else if (!strcmp(c, "head")) rc = cmd_head(argc, argv);
    else if (!strcmp(c, "tail")) rc = cmd_tail(argc, argv);
    else if (!strcmp(c, "nano") || !strcmp(c, "edit")) rc = cmd_nano(argc, argv);
    else if (!strcmp(c, "less") || !strcmp(c, "more")) rc = cmd_less(argc, argv);
    else if (!strcmp(c, "read")) rc = cmd_read(argc, argv);

    else if (!strcmp(c, "prefixinfo") || !strcmp(c, "sysinfo")) rc = cmd_prefixinfo(argc, argv);
    else if (!strcmp(c, "pfetch") || !strcmp(c, "fastfetch") || !strcmp(c, "neofetch")) rc = cmd_pfetch(argc, argv);
    else if (!strcmp(c, "pfx")) rc = cmd_pfx(argc, argv);
    else if (!strcmp(c, "dmesg")) rc = cmd_dmesg(argc, argv);
    else if (!strcmp(c, "install") || !strcmp(c, "installer") || !strcmp(c, "setup")) rc = cmd_install(argc, argv);
    else if (!strcmp(c, "reboot")) rc = cmd_reboot(argc, argv);
    else if (!strcmp(c, "shutdown") || !strcmp(c, "poweroff")) rc = cmd_shutdown(argc, argv);
    else if (!strcmp(c, "halt")) rc = cmd_halt(argc, argv);
    else if (!strcmp(c, "clear") || !strcmp(c, "cls")) rc = cmd_clear(argc, argv);
    else if (!strcmp(c, "reset")) rc = cmd_reset(argc, argv);
    else if (!strcmp(c, "history")) rc = cmd_history(argc, argv);
    else if (!strcmp(c, "env") || !strcmp(c, "printenv")) rc = cmd_env(argc, argv);
    else if (!strcmp(c, "set")) rc = cmd_set(argc, argv);
    else if (!strcmp(c, "export")) rc = cmd_export(argc, argv);
    else if (!strcmp(c, "unset")) rc = cmd_unset(argc, argv);
    else if (!strcmp(c, "alias")) rc = cmd_alias(argc, argv);
    else if (!strcmp(c, "unalias")) rc = cmd_unalias(argc, argv);
    else if (!strcmp(c, "ps")) rc = cmd_ps(argc, argv);
    else if (!strcmp(c, "kill")) rc = cmd_kill(argc, argv);
    else if (!strcmp(c, "top")) rc = cmd_top(argc, argv);
    else if (!strcmp(c, "theme")) rc = cmd_theme(argc, argv);
    else if (!strcmp(c, "font")) rc = cmd_font(argc, argv);
    else if (!strcmp(c, "layout")) rc = cmd_layout(argc, argv);
    else if (!strcmp(c, "banner")) rc = cmd_banner(argc, argv);
    else if (!strcmp(c, "source") || !strcmp(c, ".")) rc = cmd_source(argc, argv);
    else if (!strcmp(c, "help") || !strcmp(c, "?")) rc = cmd_help(argc, argv);
    else if (!strcmp(c, "man")) rc = cmd_help(argc, argv);
    else if (!strcmp(c, "whoami")) rc = cmd_whoami(argc, argv);
    else if (!strcmp(c, "hostname")) rc = cmd_hostname(argc, argv);
    else if (!strcmp(c, "date")) rc = cmd_date(argc, argv);
    else if (!strcmp(c, "uptime")) rc = cmd_uptime(argc, argv);
    else if (!strcmp(c, "sleep")) rc = cmd_sleep(argc, argv);
    else if (!strcmp(c, "uname")) rc = cmd_uname(argc, argv);
    else if (!strcmp(c, "which")) rc = cmd_which(argc, argv);
    else if (!strcmp(c, "syscall")) rc = cmd_syscall(argc, argv);
    else if (!strcmp(c, "vmmtest")) rc = cmd_vmmtest(argc, argv);
    else if (!strcmp(c, "logout") || !strcmp(c, "exit")) rc = cmd_logout(argc, argv);
    else if (!strcmp(c, "split-h")) rc = cmd_split_h(argc, argv);
    else if (!strcmp(c, "split-v")) rc = cmd_split_v(argc, argv);
    else if (!strcmp(c, "split-off")) rc = cmd_split_off(argc, argv);

    else if (!strcmp(c, "ip") || !strcmp(c, "ifconfig")) rc = cmd_ip(argc, argv);
    else if (!strcmp(c, "dhcp")) rc = cmd_dhcp(argc, argv);
    else if (!strcmp(c, "ping")) rc = cmd_ping(argc, argv);
    else if (!strcmp(c, "dns") || !strcmp(c, "nslookup")) rc = cmd_dns(argc, argv);
    else if (!strcmp(c, "wget")) rc = cmd_wget(argc, argv);
    else if (!strcmp(c, "curl")) rc = cmd_curl(argc, argv);
    else if (!strcmp(c, "netstat")) rc = cmd_netstat(argc, argv);
    else if (!strcmp(c, "arp")) rc = cmd_arp(argc, argv);
    else if (!strcmp(c, "ssh")) rc = cmd_ssh(argc, argv);
    else if (!strcmp(c, "pkg")) rc = cmd_pkg(argc, argv);

    else if (!strcmp(c, "cc") || !strcmp(c, "gcc")) rc = cmd_cc(argc, argv);
    else if (!strcmp(c, "cpp") || !strcmp(c, "c++") || !strcmp(c, "g++")) rc = cmd_cpp(argc, argv);
    else if (!strcmp(c, "csharp") || !strcmp(c, "csc") || !strcmp(c, "cs")) rc = cmd_csharp(argc, argv);
    else if (!strcmp(c, "py") || !strcmp(c, "python") || !strcmp(c, "python3")) rc = cmd_py(argc, argv);
    else if (!strcmp(c, "run")) rc = cmd_run(argc, argv);
    else if (!strcmp(c, "debug")) rc = cmd_debug(argc, argv);
    else {
        term_printf("%s: command not found (type 'help')\n", c);
        return 127;
    }
    return rc;
}

static void resolve_alias(char *line, size_t linesz) {
    char *argv[SH_MAX_ARGS];
    for (int depth = 0; depth < 8; depth++) {
        int argc = split_line(line, argv, SH_MAX_ARGS, 0);
        if (argc == 0) return;
        int found = -1;
        for (int i = 0; i < alias_count; i++) if (strcmp(aliases[i].name, argv[0]) == 0) { found = i; break; }
        if (found < 0) return;
        char next[768];
        int p = snprintf(next, sizeof(next), "%s", aliases[found].value);
        for (int i = 1; i < argc; i++) {
            if (p < (int)sizeof(next) - 2) p += snprintf(next + p, sizeof(next) - (size_t)p, " %s", argv[i]);
        }
        if (p >= (int)sizeof(next)) return;
        strncpy(line, next, linesz - 1);
        line[linesz - 1] = 0;
    }
}

int shell_execute_args(int argc, char **argv);

static int shell_execute_internal(const char *original, int add_hist) {
    char line[768];
    strncpy(line, original, sizeof(line) - 1);
    line[sizeof(line) - 1] = 0;
    char *t = line;
    while (*t == ' ' || *t == '\t') t++;
    if (!*t) return 0;
    if (sh_try_bind_line(t, add_hist)) return 0;

    if (add_hist) sh_add_history(t);
    if (t[0] == '!' && is_digit((uint8_t)t[1])) {
        int n = atoi(t + 1);
        if (n == 0) n = hist_count;
        if (n < 1 || n > hist_count) {
            term_printf("history: event not found: %s\n", t);
            return 1;
        }
        const char *h = sh_history_get(n - 1);
        term_printf("%s\n", h);
        strncpy(line, h, sizeof(line) - 1);
        line[sizeof(line) - 1] = 0;
        t = line;
        while (*t == ' ' || *t == '\t') t++;
    }

    char expanded[768];
    strcpy(expanded, t);
    resolve_alias(expanded, sizeof(expanded));

    char *argv[SH_MAX_ARGS];
    int argc = split_line(expanded, argv, SH_MAX_ARGS, 1);
    if (argc == 0) return 0;
    shell_running_cmd = 1;
    int rc = shell_execute_args(argc, argv);
    shell_running_cmd = 0;
    char status[16];
    itoa_dec(rc, status);
    sh_setenv("?", status);
    return rc;
}

int shell_execute(const char *line) {
    return shell_execute_internal(line, 1);
}

void shell_apply_rc_line(const char *line) {
    char tmp[768];
    strncpy(tmp, line, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = 0;
    char *t = tmp;
    while (*t == ' ' || *t == '\t') t++;
    if (!*t || *t == '#' || (*t == '/' && (t[1] == '/' || t[1] == '*'))) return;
    shell_execute_internal(t, 0);
}

void shell_source_file(const char *path) {
    static char buf[16384];
    int n = fs_read_file(path, buf, sizeof(buf) - 1, 0);
    if (n < 0) { term_printf("source: cannot read %s\n", path); return; }
    buf[n] = 0;
    char *p = buf;
    while (*p) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        shell_apply_rc_line(p);
        if (!e) break;
        p = e + 1;
    }
}




static void login_banner(void) {
    term_printf("\033[1;36m" PREFIXOS_LOGO "\033[0m");
    term_printf("  %s %s \"%s\"  -  terminal-only operating system  (%s)\n\n", OS_NAME, OS_VERSION, OS_CODENAME, OS_ARCH);
    term_printf("  Default login: \033[1mroot\033[0m   password: \033[1mprefix\033[0m\n");
    term_printf("  Type 'help' after login.  Type 'pfetch' for system info.  Ctrl-L clears.\n\n");
}

static void session_begin(void) {
    sh_set_theme("dark");
    sh_env_reset();
    alias_count = 0;
    bind_count = 0;
    sh_load_banner();
    shell_logged_in = 1;
    sh_layout_mode = sh_layout_mode;
    if (sh_layout_mode < 0 || sh_layout_mode > 2) sh_layout_mode = 0;
    shell_source_file("/etc/prefixrc");
    char home[128];
    sh_getenv("HOME", home, sizeof(home));
    char rc[192];
    snprintf(rc, sizeof(rc), "%s/.prefixrc", home[0] ? home : "/home/root");
    shell_source_file(rc);
    char th[32];
    if (sh_getenv("THEME", th, sizeof(th))) sh_set_theme(th);
    sh_apply_layout(1);
    ui_update_status();
    term_printf("\033[1;32m%s\033[0m\n", shell_banner);
    char motd[512];
    int n = fs_read_file("/etc/motd", motd, sizeof(motd) - 1, 0);
    if (n > 0) { motd[n] = 0; term_write(motd); }
    term_printf("\n");
}

void shell_login_screen(void) {
    term_show_cursor(1);
    term_reset_region();
    sh_set_theme("dark");
    term_clear();
    term_reset_attr();
    sh_setenv("THEME", "dark");
    login_banner();
    char user[48] = "root";
    char pass[48];
    for (;;) {
        user[0] = 0;
        int r = read_line("prefixos login: ", user, sizeof(user), 1, 0, NULL, 0);
        if (r == 2 || r == -1) { term_putc('\n'); continue; }
        if (r != 0 || !user[0]) continue;
        pass[0] = 0;
        r = read_line("Password: ", pass, sizeof(pass), 0, 0, NULL, 0);
        if (r == 2 || r == -1) { term_putc('\n'); continue; }
        if (strcmp(user, "root") == 0 && strcmp(pass, "prefix") == 0) {
            strncpy(shell_user, "root", sizeof(shell_user) - 1);
            shell_logged_in = 1;
            strcpy(cwd, "/home/root");
            strcpy(oldpwd, "/home/root");
            sh_setenv("USER", "root");
            sh_setenv("HOME", "/home/root");
            return;
        }
        term_printf("\nLogin incorrect. Try again (root / prefix).\n\n");
        task_sleep_ms(700);
    }
}

static void make_prompt(char *out, size_t n, int *vis) {
    const char *home = sh_home();
    char disp[160];
    size_t hl = strlen(home);
    if (strcmp(cwd, home) == 0) strcpy(disp, "~");
    else if (strncmp(cwd, home, hl) == 0 && cwd[hl] == '/') snprintf(disp, sizeof(disp), "~%s", cwd + hl);
    else { strncpy(disp, cwd, sizeof(disp) - 1); disp[sizeof(disp) - 1] = 0; }
    snprintf(out, n, "\033[1;32m[%s@prefixos %s]\033[0m$ ", shell_user, disp);
    if (vis) *vis = (int)strlen(shell_user) + (int)strlen(disp) + 13;
}

void shell_run(void) {
    sh_env_reset();
    char line[512], forced[192];
    sh_theme_index = 0;
    sh_layout_mode = 0;
    for (;;) {
        if (!shell_logged_in) {
            shell_login_screen();
            session_begin();
        }
        char prompt[256]; int vis = 0;
        make_prompt(prompt, sizeof(prompt), &vis);
        int r = read_line(prompt, line, sizeof(line), 1, 1, forced, sizeof(forced));
        (void)vis;
        if (shell_force_login) {
            shell_force_login = 0;
            shell_logged_in = 0;
            term_printf("logout\n");
            sh_setenv("?", "0");
            continue;
        }
        if (r == 2) {
            shell_logged_in = 0;
            term_printf("logout\n");
            continue;
        }
        if (r == 1) {
            shell_execute(forced);
        } else if (r == 0) {
            if (line[0]) shell_execute(line);
        }
        if (shell_force_login) {
            shell_force_login = 0;
            shell_logged_in = 0;
            term_printf("logout\n");
        }
    }
}
