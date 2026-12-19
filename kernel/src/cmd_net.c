#include "kernel.h"
#include "cmd.h"

static void out_cb(const char *s) { term_printf("%s\n", s); }

static int mask_prefix(uint32_t mask) {
    int n = 0;
    while (mask & 0x80000000u) { n++; mask <<= 1; }
    return n;
}

int cmd_ip(int argc, char **argv) {
    if (!net_present()) {
        term_printf("ip: no RTL8139 network card found\n");
        return 1;
    }
    if (argc >= 3 && strcmp(argv[1], "set") == 0) {
        char addr[64]; strncpy(addr, argv[2], sizeof(addr) - 1); addr[sizeof(addr) - 1] = 0;
        char *slash = strchr(addr, '/');
        int prefix = 24;
        if (slash) { *slash = 0; prefix = atoi(slash + 1); }
        if (net_set_ip(addr, prefix) != 0) { term_printf("ip: usage: ip set a.b.c.d/prefix\n"); return 1; }
        term_printf("eth0 configured: %s/%d\n", addr, prefix);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "set") == 0) { term_printf("usage: ip set a.b.c.d/prefix\n"); return 1; }
    uint32_t ip, mask, gw, dns;
    net_config(&ip, &mask, &gw, &dns);
    char s[20], sm[20], sg[20], sd[20];
    format_ipv4(ip, s); format_ipv4(mask, sm); format_ipv4(gw, sg); format_ipv4(dns, sd);
    term_printf("eth0: %s inet %s/%d  netmask %s\n", net_has_ip() ? "UP" : "DOWN", s, mask_prefix(mask), sm);
    term_printf("      gateway %s  dns %s  mtu 1500\n", sg, sd);
    term_printf("      link/ether (RTL8139)  driver rtl8139  irq polling\n");
    if (!net_has_ip()) term_printf("hint: run 'dhcp' or 'ip set 10.0.2.15/24'\n");
    return 0;
}

int cmd_dhcp(int argc, char **argv) {
    (void)argc; (void)argv;
    if (!net_present()) { term_printf("dhcp: no network card\n"); return 1; }
    term_printf("dhcp: sending DISCOVER...\n");
    if (net_dhcp() == 0) {
        uint32_t ip, mask, gw, dns; net_config(&ip, &mask, &gw, &dns);
        char s[20], sm[20], sg[20], sd[20];
        format_ipv4(ip, s); format_ipv4(mask, sm); format_ipv4(gw, sg); format_ipv4(dns, sd);
        term_printf("dhcp: leased %s/%d gateway %s dns %s\n", s, mask_prefix(mask), sg, sd);
        ui_update_status();
        return 0;
    }
    term_printf("dhcp: no offer received (is the network up? try 'ip set 10.0.2.15/24')\n");
    return 1;
}

int cmd_ping(int argc, char **argv) {
    int count = 4, argi = 1;
    if (argi + 1 < argc && strcmp(argv[argi], "-c") == 0) { count = atoi(argv[argi + 1]); argi += 2; }
    if (argi >= argc) { term_printf("usage: ping [-c count] host\n"); return 1; }
    int got = net_ping(argv[argi], count, out_cb);
    return got > 0 ? 0 : 1;
}

int cmd_dns(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: dns host\n"); return 1; }
    uint32_t ip;
    if (parse_ipv4(argv[1], &ip) == 0) { term_printf("%s has address %s (literal)\n", argv[1], argv[1]); return 0; }
    if (!net_present() || !net_has_ip()) { term_printf("dns: network is not configured (run 'dhcp')\n"); return 1; }
    if (net_dns_lookup(argv[1], &ip) != 0) { term_printf("dns: %s: lookup failed\n", argv[1]); return 1; }
    char s[20]; format_ipv4(ip, s);
    term_printf("%s has address %s\n", argv[1], s);
    return 0;
}

static void http_err(int r) {
    if (r == -2) term_printf("http: only http:// URLs are supported (TLS/HTTPS is not implemented)\n");
    else if (r == -5) term_printf("http: cannot resolve host\n");
    else if (r == -1) term_printf("http: connection failed (check network with 'ip' / 'dhcp')\n");
    else if (r == -3) term_printf("http: empty or invalid HTTP response\n");
    else if (r == -4) term_printf("http: too many redirects\n");
    else term_printf("http: request failed (%d)\n", r);
}

static void url_basename(const char *url, char *out, size_t n) {
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    const char *slash = strchr(p, '/');
    if (!slash) { snprintf(out, n, "index.html"); return; }
    slash++;
    const char *end = slash + strlen(slash);
    const char *q = strchr(slash, '?');
    if (q && q < end) end = q;
    const char *last = slash;
    for (const char *s = slash; s < end; s++) if (*s == '/') last = s + 1;
    size_t len = (size_t)(end - last);
    if (len == 0) { snprintf(out, n, "index.html"); return; }
    if (len >= n) len = n - 1;
    memcpy(out, last, len); out[len] = 0;
    for (size_t i = 0; i < len; i++) if (out[i] == '?' || out[i] == '&') out[i] = '_';
}

static int save_body(const char *path_in, const char *body, int len) {
    char path[320];
    shell_expand_path(path_in, path, sizeof(path));
    if (fs_lookup(path) < 0) {
        if (fs_create(path, FS_TYPE_FILE) != 0) { term_printf("http: cannot create %s\n", path); return 1; }
    }
    if (fs_is_dir(path)) { term_printf("http: %s is a directory\n", path); return 1; }
    int r = fs_write_file(path, body, (size_t)len, 0);
    if (r < 0) { term_printf("http: cannot write %s\n", path); return 1; }
    term_printf("saved %d bytes to %s\n", len, path_in);
    return 0;
}

static int do_fetch(const char *url, const char *outfile, int to_terminal) {
    char *body = NULL; int len = 0;
    int r = net_http_get(url, &body, &len, 4);
    if (r != 0) { http_err(r); return 1; }
    int rc;
    if (to_terminal) {
        for (int i = 0; i < len; i++) term_putc(body[i]);
        if (len == 0 || body[len - 1] != '\n') term_putc('\n');
        rc = 0;
    } else {
        rc = save_body(outfile, body, len);
    }
    return rc;
}

int cmd_wget(int argc, char **argv) {
    const char *out = NULL, *url = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-O") == 0 || strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) { term_printf("wget: option %s needs a file name\n", argv[i]); return 1; }
            out = argv[++i];
        } else if (strcmp(argv[i], "-q") == 0) {   }
        else if (argv[i][0] == '-') { term_printf("wget: invalid option '%s'\n", argv[i]); return 1; }
        else url = argv[i];
    }
    if (!url) { term_printf("usage: wget [-O file] http://host[:port]/path\n"); return 1; }
    char name[128];
    if (!out) { url_basename(url, name, sizeof(name)); out = name; }
    return do_fetch(url, out, 0);
}

int cmd_curl(int argc, char **argv) {
    const char *out = NULL, *url = NULL;
    int remote_name = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) { term_printf("curl: option -o needs a file name\n"); return 1; }
            out = argv[++i];
        } else if (strcmp(argv[i], "-O") == 0) remote_name = 1;
        else if (strcmp(argv[i], "-s") == 0) {   }
        else if (argv[i][0] == '-') { term_printf("curl: invalid option '%s'\n", argv[i]); return 1; }
        else url = argv[i];
    }
    if (!url) { term_printf("usage: curl [-o file|-O] http://host[:port]/path\n"); return 1; }
    if (remote_name && !out) { static char name[128]; url_basename(url, name, sizeof(name)); out = name; }
    return do_fetch(url, out, out == NULL);
}

int cmd_netstat(int argc, char **argv) {
    (void)argc; (void)argv;
    net_stat_line(out_cb);
    term_printf("Routing: 0.0.0.0/0 via gateway; local subnet on eth0\n");
    return net_present() ? 0 : 1;
}

int cmd_arp(int argc, char **argv) {
    (void)argc; (void)argv;
    net_arp_table(out_cb);
    return 0;
}

int cmd_ssh(int argc, char **argv) {
    if (argc < 2) { term_printf("usage: ssh [user@]host [port]\n"); return 1; }
    if (!net_present() || !net_has_ip()) { term_printf("ssh: network is not configured (run 'dhcp')\n"); return 1; }
    const char *hostarg = argv[1];
    const char *at = strchr(hostarg, '@');
    const char *host = at ? at + 1 : hostarg;
    int port = argc >= 3 ? atoi(argv[2]) : 22;
    if (port <= 0 || port > 65535) { term_printf("ssh: invalid port\n"); return 1; }
    uint32_t ip;
    if (net_resolve(host, &ip) != 0) { term_printf("ssh: could not resolve hostname %s\n", host); return 1; }
    char ips[20]; format_ipv4(ip, ips);
    term_printf("ssh: connecting to %s (%s) port %d...\n", host, ips, port);
    if (net_tcp_connect(ip, (uint16_t)port, 5000) != 0) {
        term_printf("ssh: connect to host %s port %d: Connection failed\n", host, port);
        return 1;
    }
    char banner[257];
    int n = net_tcp_recv(banner, 256, 2500);
    net_tcp_close();
    if (n < 0) n = 0;
    banner[n] = 0;
    for (int i = 0; i < n; i++) if (banner[i] == '\r') banner[i] = ' ';
    term_printf("ssh: TCP connection established.\n");
    if (n > 0) term_printf("remote banner: %s", banner);
    else term_printf("remote sent no banner.\n");
    if (n == 0 || banner[n - 1] != '\n') term_printf("\n");
    term_printf("ssh: this minimal client implements TCP connect and banner read only.\n");
    term_printf("ssh: SSH key exchange, encryption and authentication are not implemented.\n");
    return 0;
}

int cmd_pkg(int argc, char **argv) {
    if (argc < 2) {
        term_printf("usage: pkg list | install <name> | remove <name> | run <name> | update\n");
        term_printf("Repository: PKG_REPO (default http://10.0.2.2:8000/pkgs), package file: <name>.pkg (PrefixShell script)\n");
        return 0;
    }
    if (strcmp(argv[1], "list") == 0) {
        int dir = fs_lookup("/pkg");
        if (dir < 0) { term_printf("no packages installed\n"); return 0; }
        int count = 0;
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (fs_nodes[i].used && fs_nodes[i].parent == dir && fs_nodes[i].type == FS_TYPE_FILE) {
                term_printf("%-24s %6u bytes\n", fs_nodes[i].name, fs_nodes[i].size);
                count++;
            }
        }
        if (!count) term_printf("no packages installed\n");
        return 0;
    }
    if (strcmp(argv[1], "update") == 0) {
        char repo[192]; sh_getenv("PKG_REPO", repo, sizeof(repo));
        term_printf("pkg: repository %s (no index cache; installs fetch directly)\n", repo);
        return 0;
    }
    if (argc < 3) { term_printf("pkg: '%s' needs a package name\n", argv[1]); return 1; }
    const char *name = argv[2];
    for (const char *p = name; *p; p++) {
        if (!is_alnum((uint8_t)*p) && *p != '-' && *p != '_' && *p != '.') {
            term_printf("pkg: invalid package name '%s'\n", name);
            return 1;
        }
    }
    char file[96];
    if (strstr(name, ".pkg")) snprintf(file, sizeof(file), "%s", name);
    else snprintf(file, sizeof(file), "%s.pkg", name);
    if (strcmp(argv[1], "install") == 0) {
        char repo[192]; sh_getenv("PKG_REPO", repo, sizeof(repo));
        if (!repo[0]) strcpy(repo, "http://10.0.2.2:8000/pkgs");
        char url[400];
        snprintf(url, sizeof(url), "%s/%s", repo, file);
        term_printf("pkg: fetching %s\n", url);
        char *body = NULL; int len = 0;
        int r = net_http_get(url, &body, &len, 3);
        if (r != 0) { http_err(r); term_printf("pkg: install failed\n"); return 1; }
        if (fs_lookup("/pkg") < 0) fs_create("/pkg", FS_TYPE_DIR);
        char path[160]; snprintf(path, sizeof(path), "/pkg/%s", file);
        if (fs_lookup(path) < 0) fs_create(path, FS_TYPE_FILE);
        if (fs_write_file(path, body, (size_t)len, 0) < 0) { term_printf("pkg: cannot write %s\n", path); return 1; }
        term_printf("pkg: installed %s (%d bytes) to %s; run it with 'pkg run %s'\n", name, len, path, name);
        return 0;
    }
    if (strcmp(argv[1], "remove") == 0) {
        char path[160]; snprintf(path, sizeof(path), "/pkg/%s", file);
        if (fs_lookup(path) < 0) { term_printf("pkg: package '%s' is not installed\n", name); return 1; }
        fs_remove(path);
        term_printf("pkg: removed %s\n", file);
        return 0;
    }
    if (strcmp(argv[1], "run") == 0) {
        char path[160]; snprintf(path, sizeof(path), "/pkg/%s", file);
        if (fs_lookup(path) < 0) { term_printf("pkg: package '%s' is not installed\n", name); return 1; }
        shell_source_file(path);
        return 0;
    }
    term_printf("pkg: unknown subcommand '%s'\n", argv[1]);
    return 1;
}
