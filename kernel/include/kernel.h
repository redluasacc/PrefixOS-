#ifndef PREFIX_KERNEL_H
#define PREFIX_KERNEL_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdbool.h>

#define OS_NAME    "PrefixOS"
#define OS_VERSION "1.0"
#define OS_CODENAME "Aurora"
#define OS_ARCH    "x86_64"


void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, size_t n);
int   strcasecmp(const char *a, const char *b);
int   strncasecmp(const char *a, const char *b, size_t n);
char *strcpy(char *dst, const char *src);
char *strncpy(char *dst, const char *src, size_t n);
char *strcat(char *dst, const char *src);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *hay, const char *needle);
int   vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int   snprintf(char *buf, size_t size, const char *fmt, ...);
int   sprintf(char *buf, const char *fmt, ...);
long  atol(const char *s);
int   atoi(const char *s);
int   is_digit(int c);
int   is_space(int c);
int   is_alpha(int c);
int   is_alnum(int c);
int   to_lower(int c);
int   to_upper(int c);
void  itoa_dec(long v, char *out);
void  itoa_hex(uint64_t v, char *out);


#define KEY_UP     0x100
#define KEY_DOWN   0x101
#define KEY_LEFT   0x102
#define KEY_RIGHT  0x103
#define KEY_DELETE 0x104
#define KEY_HOME   0x105
#define KEY_END    0x106
#define KEY_PGUP   0x107
#define KEY_PGDN   0x108
#define KEY_F1     0x109
#define KEY_F2     0x10A
#define KEY_F3     0x10B
#define KEY_F4     0x10C
#define KEY_F5     0x10D
#define KEY_F6     0x10E
#define KEY_F7     0x10F
#define KEY_F8     0x110
#define KEY_F9     0x111
#define KEY_F10    0x112
#define KEY_F11    0x113
#define KEY_F12    0x114

void term_init(void);
void term_putc(char c);
void term_write(const char *s);
void term_printf(const char *fmt, ...);
void term_clear(void);
void term_set_region(int top, int bottom);
void term_set_region_ex(int top, int bottom, int left, int right);
void term_get_region(int *top, int *bottom, int *left, int *right);
void term_get_cursor(int *row, int *col);
void term_reset_region(void);
void term_set_cursor(int row, int col);
int  term_rows(void);
int  term_cols(void);
int  term_fb_active(void);
void term_display_info(char *out, size_t n);
void term_show_cursor(int show);
void term_set_attr(uint8_t fg, uint8_t bg);
void term_reset_attr(void);
void term_put_at(int row, int col, uint8_t attr, const char *s);
uint8_t term_make_attr(uint8_t fg, uint8_t bg);
void term_set_palette(const uint8_t pal[16], uint8_t fg, uint8_t bg);
void term_copy_row(int dst, int src, int n);
void term_scroll_up(void);
void term_scroll_view(int lines);
int  term_view_active(void);


void klog(const char *level, const char *fmt, ...);
void klog_clear(void);
void klog_dump(void);
void syscall_report(void);


void kbd_init(void);
void kbd_irq(void);
int  kbd_tryget(void);
int  kbd_getkey(void);
void kbd_flush(void);


void mouse_init(void);
void mouse_irq(void);
int  mouse_get(int *x, int *y, uint8_t *buttons);
int  mouse_wheel_delta(void);


#define TIMER_HZ 100
void timer_init(void);
void timer_irq(void);
uint64_t timer_ticks(void);
uint32_t timer_uptime_seconds(void);
uint64_t rtc_epoch_at_boot(void);
uint64_t now_epoch(void);
void format_datetime(uint64_t epoch, char *datebuf, char *timebuf);


void pmm_init(void);
uint64_t pmm_alloc_frame(void);
void pmm_free_frame(uint64_t addr);
void pmm_stats(uint64_t *total_kb, uint64_t *used_kb, uint64_t *free_kb);
void vmm_init(void);
int  vmm_map_page(uint64_t vaddr, uint64_t paddr, uint64_t flags);
void vmm_unmap_page(uint64_t vaddr);
uint64_t vmm_get_phys(uint64_t vaddr);
int  vmm_test(void);
void heap_init(void);
void *kmalloc(size_t size);
void *kzalloc(size_t size);
uint64_t heap_used(void);
uint64_t heap_size(void);


#define MAX_TASKS 8
#define TASK_NAME_LEN 20
typedef struct task {
    int used;
    int pid;
    char name[TASK_NAME_LEN];
    uint64_t rsp;
    volatile int state;
    volatile int waiting;
    volatile uint64_t runtime_ticks;
    uint64_t wake_tick;
    void *entry;
} task_t;
extern task_t tasks[MAX_TASKS];
extern volatile int current_task;
extern volatile int sched_need_resched;
void sched_init(void);
int  task_create(const char *name, void (*entry)(void));
void schedule(void);
void sched_yield(void);
void task_exit(void);
int  sched_kill(int pid);
void task_sleep_ms(uint32_t ms);
int  sched_count_running(void);
void cpu_stats(uint32_t *load_percent);


int  ata_init(void);
int  ata_present(void);
uint32_t ata_sectors(void);
int  ata_read_sector(uint32_t lba, void *buf);
int  ata_write_sector(uint32_t lba, const void *buf);
void ata_info(char *out, size_t n);


#define FS_MAX_NODES 256
#define FS_NAME_LEN  32
#define FS_MAX_SIZE  49152
#define FS_TYPE_FILE 1
#define FS_TYPE_DIR  2

typedef struct fs_node {
    int used;
    int type;
    int parent;
    char name[FS_NAME_LEN];
    uint32_t size;
    uint32_t cap;
    uint32_t mode;
    int uid, gid;
    uint8_t *data;
    uint64_t created;
    uint64_t modified;
} fs_node_t;

extern fs_node_t fs_nodes[FS_MAX_NODES];
void fs_init(void);
int  fs_resolve(const char *cwd, const char *path, char *outpath, size_t outsz);
int  fs_lookup(const char *path);
int  fs_lookup_parent(const char *path, int *parent_out, char *leaf, size_t leafsz);
int  fs_create(const char *path, int type);
int  fs_write_file(const char *path, const void *data, size_t len, int append);
int  fs_read_file(const char *path, void *buf, size_t max, int append_mode);
int  fs_truncate(const char *path);
int  fs_remove(const char *path);
int  fs_rename(const char *oldpath, const char *newpath);
int  fs_copy(const char *src, const char *dst);
int  fs_is_dir(const char *path);
int  fs_list(const char *path, char *out, size_t outsz);
int  fs_count(const char *path, int *files, int *dirs, uint64_t *bytes);
int  fs_save_disk(void);
int  fs_load_disk(void);
void fs_format_disk(void);
int  fs_write_sector_at(uint32_t lba, const uint8_t *buf);
int  fs_read_sector_at(uint32_t lba, uint8_t *buf);
uint32_t fs_disk_sectors_used(void);
uint32_t fs_disk_base_lba(void);
void fs_stats(uint32_t *used_nodes, uint32_t *used_bytes, uint32_t *capacity);
int  fs_path_join(const char *cwd, const char *path, char *out, size_t n);
const char *fs_basename(const char *path);
int  fs_is_valid_name(const char *s);


void net_init(void);
int  net_present(void);
const char *net_ip_str(void);
int  net_has_ip(void);
int  net_set_ip(const char *ip, int prefix);
int  net_dhcp(void);
int  net_ping(const char *host, int count, void (*line)(const char *));
int  net_dns_lookup(const char *name, uint32_t *ip_out);
int  net_resolve(const char *host, uint32_t *ip_out);
int  net_http_get(const char *url, char **body_out, int *len_out, int max_redirects);
void net_poll(void);
int  net_tcp_connect(uint32_t ip, uint16_t port, int timeout_ms);
int  net_tcp_send(const void *data, int len);
int  net_tcp_recv(void *buf, int max, int timeout_ms);
void net_tcp_close(void);
void net_stat_line(void (*out)(const char *));
void net_arp_table(void (*out)(const char *));
void net_config(uint32_t *ip, uint32_t *mask, uint32_t *gw, uint32_t *dns);
int  parse_ipv4(const char *s, uint32_t *out);
void format_ipv4(uint32_t ip, char *out);


int lang_run_source(const char *lang, const char *source, int trace, int argc, char **argv, char *err, size_t errsz);
int lang_run_file(const char *path, const char *forced_lang, int trace, int *exit_code, char *err, size_t errsz);
const char *lang_from_ext(const char *path);


void shell_run(void);
void shell_login_screen(void);
void cmd_register_all(void);
int  shell_execute(const char *line);
int  shell_execute_args(int argc, char **argv);
void shell_source_file(const char *path);
void shell_apply_rc_line(const char *line);
void ui_update_status(void);
uint32_t shell_status_refresh_needed(void);
void shell_set_cwd(const char *path);
const char *shell_get_cwd(void);
void shell_expand_path(const char *in, char *out, size_t outsz);
extern int shell_logged_in;
extern char shell_user[32];
extern char shell_banner[128];
extern volatile int shell_force_login;
extern volatile int shell_running_cmd;
extern volatile int system_halted;


int app_nano(const char *path);
int app_top(void);
int app_less(const char *path);
void app_help(const char *topic);
int app_debug_run(const char *path, int argc, char **argv);


void kworker_task(void);
void idle_task(void);
void clock_task(void);

#endif
