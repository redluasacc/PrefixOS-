#include "kernel.h"
#include "cmd.h"

static int run_lang_cmd(const char *cmdname, const char *forced_lang, int argc, char **argv) {
    int trace = 0, argi = 1;
    while (argi < argc && argv[argi][0] == '-' && argv[argi][1]) {
        if (strcmp(argv[argi], "-t") == 0) { trace = 1; argi++; }
        else if (strcmp(argv[argi], "--trace") == 0) { trace = 1; argi++; }
        else if (strcmp(argv[argi], "--") == 0) { argi++; break; }
        else { term_printf("%s: unknown option '%s' (supported: -t for trace)\n", cmdname, argv[argi]); return 1; }
    }
    if (argi >= argc) {
        term_printf("usage: %s [-t] file.%s\n", cmdname,
                    strcmp(forced_lang, "c") == 0 ? "c" : (strcmp(forced_lang, "cpp") == 0 ? "cpp" : (strcmp(forced_lang, "csharp") == 0 ? "cs" : "py")));
        return 1;
    }
    char path[320];
    shell_expand_path(argv[argi], path, sizeof(path));
    int idx = fs_lookup(path);
    if (idx < 0) { term_printf("%s: %s: No such file or directory\n", cmdname, argv[argi]); return 1; }
    if (fs_nodes[idx].type == FS_TYPE_DIR) { term_printf("%s: %s: Is a directory\n", cmdname, argv[argi]); return 1; }
    char err[200];
    int code = 0;
    if (lang_run_file(path, forced_lang, trace, &code, err, sizeof(err)) != 0) {
        term_printf("\033[1;31m%s: %s\033[0m\n", cmdname, err);
        return 1;
    }
    if (trace) term_printf("\033[90m[%s: finished, return value %d]\033[0m\n", cmdname, code);
    return code;
}

int cmd_cc(int argc, char **argv) { return run_lang_cmd("cc", "c", argc, argv); }
int cmd_cpp(int argc, char **argv) { return run_lang_cmd("cpp", "cpp", argc, argv); }
int cmd_csharp(int argc, char **argv) { return run_lang_cmd("csharp", "csharp", argc, argv); }
int cmd_py(int argc, char **argv) { return run_lang_cmd("py", "py", argc, argv); }

int cmd_run(int argc, char **argv) {
    int trace = 0, argi = 1;
    while (argi < argc && argv[argi][0] == '-' && argv[argi][1]) {
        if (strcmp(argv[argi], "-t") == 0) { trace = 1; argi++; }
        else { term_printf("run: unknown option '%s'\n", argv[argi]); return 1; }
    }
    if (argi >= argc) { term_printf("usage: run [-t] file (.c .cpp .cs .py .px)\n"); return 1; }
    char path[320];
    shell_expand_path(argv[argi], path, sizeof(path));
    int idx = fs_lookup(path);
    if (idx < 0) { term_printf("run: %s: No such file or directory\n", argv[argi]); return 1; }
    if (fs_nodes[idx].type == FS_TYPE_DIR) { term_printf("run: %s: Is a directory\n", argv[argi]); return 1; }
    const char *lang = lang_from_ext(path);
    if (strcmp(lang, "px") == 0) {
        shell_source_file(path);
        return 0;
    }
    char err[200]; int code = 0;
    if (lang_run_file(path, lang, trace, &code, err, sizeof(err)) != 0) {
        term_printf("\033[1;31mrun: %s\033[0m\n", err);
        return 1;
    }
    if (trace) term_printf("\033[90m[run: finished, return value %d]\033[0m\n", code);
    return code;
}

int cmd_debug(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: debug file (.c .cpp .cs .py)\n"); return 1; }
    char path[320];
    shell_expand_path(argv[1], path, sizeof(path));
    int idx = fs_lookup(path);
    if (idx < 0) { term_printf("debug: %s: No such file or directory\n", argv[1]); return 1; }
    if (fs_nodes[idx].type == FS_TYPE_DIR) { term_printf("debug: %s: Is a directory\n", argv[1]); return 1; }
    const char *lang = lang_from_ext(path);
    if (strcmp(lang, "px") == 0) { term_printf("debug: shell scripts cannot be traced statement by statement\n"); return 1; }
    term_printf("\033[1;35m[debug] tracing %s as %s\033[0m\n", argv[1], lang);
    char err[200]; int code = 0;
    if (lang_run_file(path, lang, 1, &code, err, sizeof(err)) != 0) {
        term_printf("\033[1;31mdebug: %s\033[0m\n", err);
        return 1;
    }
    term_printf("\033[1;35m[debug] program finished, return value %d\033[0m\n", code);
    return code;
}
