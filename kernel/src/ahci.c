
#include "kernel.h"
#include "io.h"

#define AHCI_PRESENT 0x00000101u

static volatile uint8_t *abar;
static int port_base;
static uint32_t total_sectors;
static char model[41];
static uint8_t present;

static uint8_t cmd_list[1024] __attribute__((aligned(1024)));
static uint8_t fis_buf[256] __attribute__((aligned(256)));
static uint8_t cmd_tbl[256] __attribute__((aligned(128)));
static uint8_t id_buf[512] __attribute__((aligned(512)));

static inline void barrier(void) { __asm__ volatile("mfence" ::: "memory"); }
static inline uint32_t mr(uint32_t off) { return *(volatile uint32_t *)(abar + off); }
static inline void mw(uint32_t off, uint32_t v) { *(volatile uint32_t *)(abar + off) = v; barrier(); }

static uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    uint32_t a = 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                 ((uint32_t)fn << 8) | (off & 0xFC);
    outl(0xCF8, a);
    return inl(0xCFC);
}
static void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v) {
    uint32_t a = 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                 ((uint32_t)fn << 8) | (off & 0xFC);
    outl(0xCF8, a);
    outl(0xCFC, v);
}

static int ahci_wait_idle(void) {
    for (int i = 0; i < 50000000; i++) {
        if (!(mr(port_base + 0x38) & 1u)) return 0;
    }
    return -1;
}

static int ahci_cmd(uint8_t command, uint64_t lba, uint16_t count,
                    void *buf, int write, int use_prdt) {
    memset(cmd_list, 0, 1024);
    memset(cmd_tbl, 0, 208);

    uint8_t *f = cmd_tbl;
    f[0] = 0x27;
    f[1] = 0x80;
    f[2] = command;
    f[3] = 0;
    f[4] = (uint8_t)(lba & 0xFF);
    f[5] = (uint8_t)((lba >> 8) & 0xFF);
    f[6] = (uint8_t)((lba >> 16) & 0xFF);
    f[7] = (command == 0xEC) ? 0x00 : 0x40;
    f[8] = (uint8_t)((lba >> 24) & 0xFF);
    f[9] = (uint8_t)((lba >> 32) & 0xFF);
    f[10] = (uint8_t)((lba >> 40) & 0xFF);
    f[11] = 0;
    f[12] = (uint8_t)(count & 0xFF);
    f[13] = (uint8_t)((count >> 8) & 0xFF);

    uint32_t dw0 = 5u | (use_prdt ? (1u << 16) : 0u) | (write ? 0x40u : 0u);
    memcpy(cmd_list, &dw0, 4);
    cmd_list[4] = 0; cmd_list[5] = 0; cmd_list[6] = 0; cmd_list[7] = 0;
    uint64_t ctba = (uint64_t)(uintptr_t)cmd_tbl;
    memcpy(cmd_list + 8, &ctba, 8);

    if (use_prdt) {
        uint64_t addr = (uint64_t)(uintptr_t)buf;
        memcpy(cmd_tbl + 0x80, &addr, 8);
        *(uint32_t *)(cmd_tbl + 0x88) = 0;
        *(uint32_t *)(cmd_tbl + 0x8C) = 512u - 1u;
    }
    barrier();
    mw(port_base + 0x10, 0xFFFFFFFFu);
    mw(port_base + 0x30, 0xFFFFFFFFu);
    mw(port_base + 0x38, 1u);

    if (ahci_wait_idle() != 0) return -1;
    uint32_t is = mr(port_base + 0x10);
    uint32_t tfd = mr(port_base + 0x20);
    mw(port_base + 0x10, is);
    if (is & (1u << 30)) return -1;
    if (tfd & 0x01) return -1;
    return 0;
}

int ahci_init(void) {
    present = 0;
    abar = NULL;

    for (int bus = 0; bus < 8 && !abar; bus++) {
        for (int dev = 0; dev < 32 && !abar; dev++) {
            for (int fn = 0; fn < 8 && !abar; fn++) {
                uint32_t id = pci_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) { if (fn == 0) break; continue; }
                uint32_t cls = pci_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x08);
                if ((cls >> 24) == 0x01 && ((cls >> 16) & 0xFF) == 0x06 && ((cls >> 8) & 0xFF) == 0x01) {
                    uint32_t cmd = pci_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x04);
                    pci_write32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x04, cmd | 0x06);
                    uint32_t bar = pci_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x24);
                    uint32_t type = (bar >> 1) & 3;
                    uint32_t base = bar & ~0xFu;
                    if (type == 2) {
                        uint32_t hi = pci_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x28);
                        if (hi != 0) base = 0;
                    }
                    if (type == 0 || type == 2) {
                        if (base) abar = (volatile uint8_t *)(uintptr_t)base;
                    }
                }
            }
        }
    }
    if (!abar) return -1;

    uint32_t ghc = mr(0x04);
    if (!(ghc & (1u << 31))) { mw(0x04, ghc | (1u << 31) | (1u << 2)); }
    uint32_t pi = mr(0x0C);
    for (int p = 0; p < 32; p++) {
        if (!(pi & (1u << p))) continue;
        uint32_t pb = 0x100u + (uint32_t)p * 0x80u;
        uint32_t ssts = mr(pb + 0x28);
        if ((ssts & 0x0F) != 3) continue;
        if (mr(pb + 0x24) != AHCI_PRESENT) continue;
        port_base = (int)pb;
        break;
    }
    if (!port_base) return -1;


    uint32_t cmd = mr(port_base + 0x18);
    cmd &= ~1u; mw(port_base + 0x18, cmd);
    for (int i = 0; i < 1000000 && (mr(port_base + 0x18) & (1u << 15)); i++) {}
    cmd = mr(port_base + 0x18);
    cmd &= ~(1u << 4); mw(port_base + 0x18, cmd);
    for (int i = 0; i < 1000000 && (mr(port_base + 0x18) & (1u << 14)); i++) {}

    mw(port_base + 0x00, (uint32_t)(uintptr_t)cmd_list);
    mw(port_base + 0x04, 0);
    mw(port_base + 0x08, (uint32_t)(uintptr_t)fis_buf);
    mw(port_base + 0x0C, 0);
    mw(port_base + 0x14, 0);
    mw(port_base + 0x10, 0xFFFFFFFFu);
    mw(port_base + 0x30, 0xFFFFFFFFu);

    cmd = mr(port_base + 0x18);
    cmd |= (1u << 4) | 1u;
    mw(port_base + 0x18, cmd);

    memset(id_buf, 0, sizeof(id_buf));
    if (ahci_cmd(0xEC, 0, 0, id_buf, 0, 1) != 0) return -1;
    uint16_t *id = (uint16_t *)id_buf;
    total_sectors = (uint32_t)id[60] | ((uint32_t)id[61] << 16);
    uint64_t lba48 = (uint64_t)id[100] | ((uint64_t)id[101] << 16) |
                     ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
    if (lba48) total_sectors = (uint32_t)(lba48 > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : lba48);
    for (int i = 0; i < 20; i++) {
        model[i * 2] = (char)(id[27 + i] >> 8);
        model[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    model[40] = 0;
    for (int i = 39; i > 0 && (model[i] == ' ' || model[i] == 0); i--) model[i] = 0;
    present = 1;
    return 0;
}

int ahci_present(void) { return present; }
uint32_t ahci_sectors(void) { return total_sectors; }

int ahci_read_sector(uint32_t lba, void *buf) {
    if (!present || lba >= total_sectors) return -1;
    return ahci_cmd(0x24, lba, 1, buf, 0, 1);
}

int ahci_write_sector(uint32_t lba, const void *buf) {
    if (!present || lba >= total_sectors) return -1;
    if (ahci_cmd(0x34, lba, 1, (void *)buf, 1, 1) != 0) return -1;
    return ahci_cmd(0xE7, 0, 0, NULL, 0, 0);
}

void ahci_info(char *out, size_t n) {
    if (!present) { snprintf(out, n, "none"); return; }
    snprintf(out, n, "%s [AHCI] (%u MiB, %u sectors)", model, total_sectors / 2048u, total_sectors);
}
