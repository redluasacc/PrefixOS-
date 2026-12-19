#ifndef PREFIX_CMD_H
#define PREFIX_CMD_H

#include "kernel.h"

#define SH_MAX_ARGS 32


int  sh_getenv(const char *name, char *out, size_t n);
void sh_setenv(const char *name, const char *value);
void sh_unsetenv(const char *name);
void sh_add_alias(const char *name, const char *value);
int  sh_remove_alias(const char *name);
int  sh_alias_count(void);
const char *sh_alias_name(int idx);
const char *sh_alias_value(int idx);
int  sh_add_bind(int key, const char *action);
const char *sh_lookup_bind(int key);
void sh_add_history(const char *line);
const char *sh_history_get(int index);
int  sh_history_count(void);
void sh_apply_layout(int clear_shell);
void sh_clear_screen(void);
void sh_redraw_status(void);
int  sh_set_theme(const char *name);
void sh_show_theme(void);
int  sh_theme_count(void);
const char *sh_theme_name(int idx);
void sh_set_banner(const char *text);
void sh_load_banner(void);
void sh_print_kv(const char *key, const char *value);
const char *sh_home(void);
void sh_refresh_panes(void);
int  shell_execute_args(int argc, char **argv);
extern int sh_layout_mode;
extern int sh_theme_index;
extern char shell_banner[128];


int cmd_ls(int argc, char **argv);
int cmd_cd(int argc, char **argv);
int cmd_pwd(int argc, char **argv);
int cmd_mkdir(int argc, char **argv);
int cmd_rmdir(int argc, char **argv);
int cmd_rm(int argc, char **argv);
int cmd_cp(int argc, char **argv);
int cmd_mv(int argc, char **argv);
int cmd_touch(int argc, char **argv);
int cmd_cat(int argc, char **argv);
int cmd_echo(int argc, char **argv);
int cmd_find(int argc, char **argv);
int cmd_chmod(int argc, char **argv);
int cmd_chown(int argc, char **argv);
int cmd_df(int argc, char **argv);
int cmd_du(int argc, char **argv);
int cmd_mount(int argc, char **argv);
int cmd_umount(int argc, char **argv);
int cmd_fdisk(int argc, char **argv);
int cmd_stat(int argc, char **argv);
int cmd_tree(int argc, char **argv);
int cmd_wc(int argc, char **argv);
int cmd_grep(int argc, char **argv);
int cmd_head(int argc, char **argv);
int cmd_tail(int argc, char **argv);


int cmd_prefixinfo(int argc, char **argv);
int cmd_pfetch(int argc, char **argv);
int cmd_pfx(int argc, char **argv);
int cmd_dmesg(int argc, char **argv);
int cmd_install(int argc, char **argv);
int cmd_reboot(int argc, char **argv);
int cmd_shutdown(int argc, char **argv);
int cmd_halt(int argc, char **argv);
int cmd_clear(int argc, char **argv);
int cmd_reset(int argc, char **argv);
int cmd_history(int argc, char **argv);
int cmd_env(int argc, char **argv);
int cmd_set(int argc, char **argv);
int cmd_export(int argc, char **argv);
int cmd_unset(int argc, char **argv);
int cmd_alias(int argc, char **argv);
int cmd_unalias(int argc, char **argv);
int cmd_ps(int argc, char **argv);
int cmd_kill(int argc, char **argv);
int cmd_top(int argc, char **argv);
int cmd_theme(int argc, char **argv);
int cmd_font(int argc, char **argv);
int cmd_layout(int argc, char **argv);
int cmd_banner(int argc, char **argv);
int cmd_source(int argc, char **argv);
int cmd_help(int argc, char **argv);
int cmd_whoami(int argc, char **argv);
int cmd_hostname(int argc, char **argv);
int cmd_date(int argc, char **argv);
int cmd_uptime(int argc, char **argv);
int cmd_sleep(int argc, char **argv);
int cmd_uname(int argc, char **argv);
int cmd_which(int argc, char **argv);
int cmd_syscall(int argc, char **argv);
int cmd_vmmtest(int argc, char **argv);
int cmd_logout(int argc, char **argv);
int cmd_split_h(int argc, char **argv);
int cmd_split_v(int argc, char **argv);
int cmd_split_off(int argc, char **argv);
int cmd_nano(int argc, char **argv);
int cmd_less(int argc, char **argv);
int cmd_read(int argc, char **argv);


int cmd_ip(int argc, char **argv);
int cmd_dhcp(int argc, char **argv);
int cmd_ping(int argc, char **argv);
int cmd_dns(int argc, char **argv);
int cmd_wget(int argc, char **argv);
int cmd_curl(int argc, char **argv);
int cmd_netstat(int argc, char **argv);
int cmd_arp(int argc, char **argv);
int cmd_ssh(int argc, char **argv);
int cmd_pkg(int argc, char **argv);


int cmd_cc(int argc, char **argv);
int cmd_cpp(int argc, char **argv);
int cmd_csharp(int argc, char **argv);
int cmd_py(int argc, char **argv);
int cmd_run(int argc, char **argv);
int cmd_debug(int argc, char **argv);

#endif
