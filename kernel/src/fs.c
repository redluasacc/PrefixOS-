#include "kernel.h"

fs_node_t fs_nodes[FS_MAX_NODES];
#define FS_DISK_LBA 2048u

typedef struct __attribute__((packed)) {
    char magic[8];
    uint32_t version;
    uint32_t count;
    uint8_t pad[496];
} disk_super_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t index;
    uint32_t type;
    uint32_t parent;
    uint32_t size;
    uint32_t cap;
    uint32_t mode;
    int32_t uid;
    int32_t gid;
    uint64_t created;
    uint64_t modified;
    char name[40];
    uint8_t pad[420];
} disk_node_t;

_Static_assert(sizeof(disk_super_t) == 512, "super sector size");
_Static_assert(sizeof(disk_node_t) == 512, "node sector size");

#define NODE_MAGIC 0x45444F4Eu

static uint8_t io_sector[512];

static fs_node_t *node(int i) { return &fs_nodes[i]; }

int fs_is_valid_name(const char *s) {
    if (!s || !*s) return 0;
    if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0) return 0;
    size_t n = strlen(s);
    if (n >= FS_NAME_LEN) return 0;
    for (size_t i = 0; i < n; i++) if (s[i] == '/' || s[i] == '\n' || s[i] == '\r') return 0;
    return 1;
}

int fs_path_join(const char *cwd, const char *path, char *out, size_t n) {
    char raw[512];
    if (!path) path = "";
    if (path[0] == '/') {
        strncpy(raw, path, sizeof(raw) - 1);
        raw[sizeof(raw) - 1] = 0;
    } else {
        snprintf(raw, sizeof(raw), "%s/%s", cwd && *cwd ? cwd : "/", path);
    }
    const char *comps[64];
    int comp_len[64];
    int depth = 0;
    size_t i = 0;
    while (raw[i]) {
        while (raw[i] == '/') i++;
        if (!raw[i]) break;
        size_t start = i;
        while (raw[i] && raw[i] != '/') i++;
        int len = (int)(i - start);
        if (len == 1 && raw[start] == '.') continue;
        if (len == 2 && raw[start] == '.' && raw[start + 1] == '.') {
            if (depth > 0) depth--;
            continue;
        }
        if (depth >= 64) return -1;
        comps[depth] = &raw[start];
        comp_len[depth] = len;
        depth++;
    }
    size_t pos = 0;
    if (n < 2) return -1;
    out[pos++] = '/';
    for (int d = 0; d < depth; d++) {
        if (pos + 1 + (size_t)comp_len[d] + 1 >= n) return -1;
        if (d > 0) out[pos++] = '/';
        for (int k = 0; k < comp_len[d]; k++) out[pos++] = comps[d][k];
    }
    out[pos] = 0;
    return 0;
}

int fs_lookup(const char *path) {
    if (!path || path[0] != '/') return -1;
    int cur = 0;
    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        int len = (int)(p - s);
        if (len >= FS_NAME_LEN) return -1;
        char name[FS_NAME_LEN];
        memcpy(name, s, (size_t)len);
        name[len] = 0;
        if (strcmp(name, ".") == 0) continue;
        if (strcmp(name, "..") == 0) { if (cur != 0) cur = node(cur)->parent; continue; }
        if (!node(cur)->used || node(cur)->type != FS_TYPE_DIR) return -1;
        int found = -1;
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (node(i)->used && node(i)->parent == cur && strcmp(node(i)->name, name) == 0) { found = i; break; }
        }
        if (found < 0) return -1;
        cur = found;
    }
    return cur;
}

int fs_lookup_parent(const char *path, int *parent_out, char *leaf, size_t leafsz) {
    if (!path || path[0] != '/') return -1;
    char tmp[512];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = 0;
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = 0;
    char *slash = strrchr(tmp, '/');
    if (!slash) return -1;
    const char *name = slash + 1;
    if (!*name) return -1;
    if (strlen(name) >= leafsz) return -1;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return -1;
    strcpy(leaf, name);
    if (slash == tmp) {
        *parent_out = 0;
    } else {
        *slash = 0;
        int p = fs_lookup(tmp);
        if (p < 0 || node(p)->type != FS_TYPE_DIR) return -1;
        *parent_out = p;
    }
    return 0;
}

static int child_exists(int parent, const char *name) {
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (node(i)->used && node(i)->parent == parent && strcmp(node(i)->name, name) == 0) return i;
    }
    return -1;
}

void fs_init(void) {
    memset(fs_nodes, 0, sizeof(fs_nodes));
    fs_node_t *r = node(0);
    r->used = 1; r->type = FS_TYPE_DIR; r->parent = 0;
    strcpy(r->name, "/");
    r->mode = 0755; r->uid = 0; r->gid = 0;
    r->created = r->modified = now_epoch();
}

int fs_create(const char *path, int type) {
    int parent; char leaf[FS_NAME_LEN];
    if (fs_lookup_parent(path, &parent, leaf, sizeof(leaf)) != 0) return -1;
    if (!fs_is_valid_name(leaf)) return -1;
    if (child_exists(parent, leaf) >= 0) return -1;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (node(i)->used) continue;
        memset(node(i), 0, sizeof(fs_node_t));
        node(i)->used = 1;
        node(i)->type = type;
        node(i)->parent = parent;
        strncpy(node(i)->name, leaf, FS_NAME_LEN - 1);
        node(i)->mode = (type == FS_TYPE_DIR) ? 0755 : 0644;
        node(i)->uid = 0; node(i)->gid = 0;
        node(i)->created = node(i)->modified = now_epoch();
        return 0;
    }
    return -1;
}

int fs_write_file(const char *path, const void *data, size_t len, int append) {
    int idx = fs_lookup(path);
    if (idx < 0 || node(idx)->type != FS_TYPE_FILE) return -1;
    fs_node_t *f = node(idx);
    uint32_t off = append ? f->size : 0;
    if ((uint64_t)off + len > FS_MAX_SIZE) return -1;
    uint32_t need = off + (uint32_t)len;
    if (need > f->cap) {
        uint32_t newcap = (need + 63) & ~63u;
        if (newcap < 64) newcap = 64;
        uint8_t *nd = (uint8_t *)kmalloc(newcap);
        if (!nd) return -1;
        if (append && f->data && f->size) memcpy(nd, f->data, f->size);
        f->data = nd;
        f->cap = newcap;
    }
    if (len) memcpy(f->data + off, data, len);
    f->size = need;
    f->modified = now_epoch();
    if (!append) f->created = f->modified;
    return (int)len;
}

int fs_read_file(const char *path, void *buf, size_t max, int append_mode) {
    (void)append_mode;
    int idx = fs_lookup(path);
    if (idx < 0 || node(idx)->type != FS_TYPE_FILE) return -1;
    fs_node_t *f = node(idx);
    size_t n = f->size < max ? f->size : max;
    if (n && f->data) memcpy(buf, f->data, n);
    return (int)n;
}

int fs_truncate(const char *path) {
    int idx = fs_lookup(path);
    if (idx < 0 || node(idx)->type != FS_TYPE_FILE) return -1;
    node(idx)->size = 0;
    node(idx)->modified = now_epoch();
    return 0;
}

static int dir_is_empty(int idx) {
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (node(i)->used && node(i)->parent == idx) return 0;
    }
    return 1;
}

int fs_remove(const char *path) {
    int idx = fs_lookup(path);
    if (idx <= 0) return -1;
    if (node(idx)->type == FS_TYPE_DIR && !dir_is_empty(idx)) return -2;
    node(idx)->used = 0;
    node(idx)->data = NULL;
    return 0;
}

int fs_rename(const char *oldpath, const char *newpath) {
    int idx = fs_lookup(oldpath);
    if (idx <= 0) return -1;
    int parent; char leaf[FS_NAME_LEN];
    if (fs_lookup_parent(newpath, &parent, leaf, sizeof(leaf)) != 0) return -1;
    if (!fs_is_valid_name(leaf)) return -1;
    int ex = child_exists(parent, leaf);
    if (ex >= 0 && ex != idx) {
        if (node(idx)->type != FS_TYPE_FILE || node(ex)->type != FS_TYPE_FILE) return -2;
        node(ex)->used = 0;
    }
    if (node(idx)->type == FS_TYPE_DIR && parent == idx) return -1;
    node(idx)->parent = parent;
    strncpy(node(idx)->name, leaf, FS_NAME_LEN - 1);
    node(idx)->name[FS_NAME_LEN - 1] = 0;
    node(idx)->modified = now_epoch();
    return 0;
}

int fs_copy(const char *src, const char *dst) {
    int s = fs_lookup(src), d = fs_lookup(dst);
    if (s < 0 || node(s)->type != FS_TYPE_FILE) return -1;
    char dest[512];
    if (d >= 0 && node(d)->type == FS_TYPE_DIR) {
        if (snprintf(dest, sizeof(dest), "%s/%s", dst, node(s)->name) >= (int)sizeof(dest)) return -1;
    } else {
        strncpy(dest, dst, sizeof(dest) - 1); dest[sizeof(dest) - 1] = 0;
    }
    d = fs_lookup(dest);
    if (d < 0) {
        if (fs_create(dest, FS_TYPE_FILE) != 0) return -1;
        d = fs_lookup(dest);
    }
    if (d < 0 || node(d)->type != FS_TYPE_FILE) return -1;
    if (node(d)->size && node(d)->cap >= node(s)->size) {
        if (node(s)->size) memcpy(node(d)->data, node(s)->data, node(s)->size);
        node(d)->size = node(s)->size;
        node(d)->modified = now_epoch();
        return 0;
    }
    return fs_write_file(dest, node(s)->data, node(s)->size, 0) < 0 ? -1 : 0;
}

int fs_is_dir(const char *path) {
    int idx = fs_lookup(path);
    return (idx >= 0 && node(idx)->type == FS_TYPE_DIR) ? 1 : 0;
}

int fs_list(const char *path, char *out, size_t outsz) {
    int idx = fs_lookup(path);
    if (idx < 0 || node(idx)->type != FS_TYPE_DIR) return -1;
    size_t pos = 0;
    int count = 0;
    if (out && outsz) out[0] = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!node(i)->used || node(i)->parent != idx) continue;
        count++;
        if (out && outsz) {
            size_t nl = strlen(node(i)->name);
            if (pos + nl + 2 < outsz) {
                memcpy(out + pos, node(i)->name, nl);
                pos += nl;
                out[pos++] = '\n';
                out[pos] = 0;
            }
        }
    }
    return count;
}

int fs_count(const char *path, int *files, int *dirs, uint64_t *bytes) {
    int idx = fs_lookup(path);
    if (idx < 0) return -1;
    int nf = 0, nd = 0;
    uint64_t nb = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!node(i)->used) continue;

        int p = i, descendant = 0;
        while (p != 0 && p != idx) p = node(p)->parent;
        if (p != idx) continue;
        if (node(i)->type == FS_TYPE_DIR) nd++;
        else { nf++; nb += node(i)->size; }
    }
    if (files) *files = nf;
    if (dirs) *dirs = nd;
    if (bytes) *bytes = nb;
    return 0;
}

void fs_stats(uint32_t *used_nodes, uint32_t *used_bytes, uint32_t *capacity) {
    uint32_t n = 0, b = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (node(i)->used) { n++; b += node(i)->size; }
    }
    if (used_nodes) *used_nodes = n;
    if (used_bytes) *used_bytes = b;
    if (capacity) *capacity = FS_MAX_SIZE;
}

const char *fs_basename(const char *path) {
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

int fs_write_sector_at(uint32_t lba, const uint8_t *buf) { return ata_write_sector(lba, buf); }
int fs_read_sector_at(uint32_t lba, uint8_t *buf) { return ata_read_sector(lba, buf); }

uint32_t fs_disk_sectors_used(void) {
    uint32_t s = 1;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!node(i)->used) continue;
        s += 1 + (node(i)->size + 511) / 512;
    }
    return s;
}

static uint32_t fs_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}


uint32_t fs_disk_base_lba(void) {
    static uint8_t mbr[512];
    if (ata_present() && ata_read_sector(0, mbr) == 0 &&
        mbr[510] == 0x55 && mbr[511] == 0xAA) {
        for (int i = 0; i < 4; i++) {
            const uint8_t *e = mbr + 446 + i * 16;
            uint32_t start = fs_rd32(e + 8);
            if (e[4] == 0x7F && start >= 2048) return start;
        }
    }
    return FS_DISK_LBA;
}

int fs_save_disk(void) {
    if (!ata_present()) return -1;
    uint32_t count = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) if (node(i)->used) count++;
    uint32_t base = fs_disk_base_lba();
    if ((uint64_t)base + fs_disk_sectors_used() >= ata_sectors()) return -2;

    disk_super_t sup;
    memset(&sup, 0, sizeof(sup));
    memcpy(sup.magic, "PRFXFS1", 7);
    sup.version = 1;
    sup.count = count;
    memcpy(io_sector, &sup, 512);
    if (ata_write_sector(base, io_sector) != 0) return -1;

    uint32_t lba = base + 1;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!node(i)->used) continue;
        disk_node_t dn;
        memset(&dn, 0, sizeof(dn));
        dn.magic = NODE_MAGIC;
        dn.index = (uint32_t)i;
        dn.type = (uint32_t)node(i)->type;
        dn.parent = (uint32_t)node(i)->parent;
        dn.size = node(i)->size;
        dn.cap = node(i)->size;
        dn.mode = node(i)->mode;
        dn.uid = node(i)->uid;
        dn.gid = node(i)->gid;
        dn.created = node(i)->created;
        dn.modified = node(i)->modified;
        strncpy(dn.name, node(i)->name, sizeof(dn.name) - 1);
        memcpy(io_sector, &dn, 512);
        if (ata_write_sector(lba++, io_sector) != 0) return -1;
        for (uint32_t off = 0; off < node(i)->size; off += 512) {
            memset(io_sector, 0, 512);
            uint32_t chunk = node(i)->size - off;
            if (chunk > 512) chunk = 512;
            if (node(i)->data) memcpy(io_sector, node(i)->data + off, chunk);
            if (ata_write_sector(lba++, io_sector) != 0) return -1;
        }
    }
    return 0;
}

int fs_load_disk(void) {
    if (!ata_present()) return -1;
    uint32_t base = fs_disk_base_lba();
    if (ata_read_sector(base, io_sector) != 0) return -1;
    disk_super_t sup;
    memcpy(&sup, io_sector, 512);
    if (memcmp(sup.magic, "PRFXFS1", 7) != 0 || sup.version != 1) return -2;
    if (sup.count == 0 || sup.count >= FS_MAX_NODES) return -2;


    uint32_t lba = base + 1;
    uint8_t seen[FS_MAX_NODES];
    memset(seen, 0, sizeof(seen));
    for (uint32_t n = 0; n < sup.count; n++) {
        if (ata_read_sector(lba, io_sector) != 0) return -1;
        disk_node_t dn;
        memcpy(&dn, io_sector, 512);
        if (dn.magic != NODE_MAGIC || dn.index == 0 || dn.index >= FS_MAX_NODES || seen[dn.index]) return -2;
        if (dn.type != FS_TYPE_FILE && dn.type != FS_TYPE_DIR) return -2;
        if (dn.size > FS_MAX_SIZE || dn.parent >= FS_MAX_NODES) return -2;
        if (dn.name[0] == 0) return -2;
        dn.name[sizeof(dn.name) - 1] = 0;
        seen[dn.index] = 1;
        lba += 1 + (dn.size + 511) / 512;
    }

    fs_init();
    lba = base + 1;
    for (uint32_t n = 0; n < sup.count; n++) {
        if (ata_read_sector(lba++, io_sector) != 0) return -1;
        disk_node_t dn;
        memcpy(&dn, io_sector, 512);
        fs_node_t *f = node((int)dn.index);
        memset(f, 0, sizeof(*f));
        f->used = 1;
        f->type = (int)dn.type;
        f->parent = (int)dn.parent;
        f->size = dn.size;
        f->cap = (dn.size + 63) & ~63u;
        f->mode = dn.mode; f->uid = dn.uid; f->gid = dn.gid;
        f->created = dn.created; f->modified = dn.modified;
        strncpy(f->name, dn.name, FS_NAME_LEN - 1);
        f->name[FS_NAME_LEN - 1] = 0;
        if (f->size) {
            f->data = (uint8_t *)kmalloc(f->cap ? f->cap : 64);
            if (!f->data) return -1;
            uint32_t got = 0;
            while (got < f->size) {
                if (ata_read_sector(lba++, io_sector) != 0) return -1;
                uint32_t chunk = f->size - got;
                if (chunk > 512) chunk = 512;
                memcpy(f->data + got, io_sector, chunk);
                got += chunk;
            }
        }
    }
    return 0;
}

void fs_format_disk(void) {
    if (!ata_present()) return;
    disk_super_t sup;
    memset(&sup, 0, sizeof(sup));
    memcpy(sup.magic, "PRFXFS1", 7);
    sup.version = 1;
    sup.count = 0;
    memcpy(io_sector, &sup, 512);
    ata_write_sector(fs_disk_base_lba(), io_sector);
}
