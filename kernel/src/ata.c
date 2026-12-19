#include "kernel.h"
#include "io.h"

extern int ahci_init(void);
extern int ahci_present(void);
extern uint32_t ahci_sectors(void);
extern int ahci_read_sector(uint32_t lba, void *buf);
extern int ahci_write_sector(uint32_t lba, const void *buf);
extern void ahci_info(char *out, size_t n);

#define ATA_DATA   0x1F0
#define ATA_ERR    0x1F1
#define ATA_SECCNT 0x1F2
#define ATA_LBA0   0x1F3
#define ATA_LBA1   0x1F4
#define ATA_LBA2   0x1F5
#define ATA_HDDEV  0x1F6
#define ATA_STATUS 0x1F7
#define ATA_CMD    0x1F7
#define ATA_ALT    0x3F6

#define ATA_SR_BSY 0x80
#define ATA_SR_DRDY 0x40
#define ATA_SR_DF  0x20
#define ATA_SR_DRQ 0x08
#define ATA_SR_ERR 0x01

static int present;
static int ahci_mode;
static uint32_t total_sectors;
static char model[48];

static void ata_delay(void) {
    (void)inb(ATA_ALT); (void)inb(ATA_ALT); (void)inb(ATA_ALT); (void)inb(ATA_ALT);
}

static int wait_not_busy(void) {
    for (int i = 0; i < 1000000; i++) {
        uint8_t s = inb(ATA_STATUS);
        if (!(s & ATA_SR_BSY)) return 0;
    }
    return -1;
}

static int wait_drq(void) {
    for (int i = 0; i < 1000000; i++) {
        uint8_t s = inb(ATA_STATUS);
        if (s & (ATA_SR_ERR | ATA_SR_DF)) return -1;
        if (!(s & ATA_SR_BSY) && (s & ATA_SR_DRQ)) return 0;
    }
    return -1;
}

static int ata_init_legacy(void) {
    outb(ATA_HDDEV, 0xA0);
    ata_delay();
    outb(ATA_SECCNT, 0);
    outb(ATA_LBA0, 0);
    outb(ATA_LBA1, 0);
    outb(ATA_LBA2, 0);
    outb(ATA_CMD, 0xEC);
    ata_delay();

    uint8_t st = inb(ATA_STATUS);
    if (st == 0 || st == 0xFF) return -1;
    if (wait_not_busy() != 0) return -1;
    if (inb(ATA_LBA1) != 0 || inb(ATA_LBA2) != 0) return -1;
    if (wait_drq() != 0) return -1;

    uint16_t id[256];
    insw(ATA_DATA, id, 256);
    total_sectors = (uint32_t)id[60] | ((uint32_t)id[61] << 16);
    uint64_t lba48 = (uint64_t)id[100] | ((uint64_t)id[101] << 16) |
                     ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
    if (lba48) total_sectors = (uint32_t)(lba48 > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : lba48);
    for (int i = 0; i < 20; i++) {
        model[i * 2] = (char)(id[27 + i] >> 8);
        model[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    model[40] = 0;
    int end = 39;
    while (end > 0 && (model[end] == ' ' || model[end] == 0)) model[end--] = 0;
    present = total_sectors > 0;
    return present ? 0 : -1;
}

int ata_init(void) {
    present = 0;
    ahci_mode = 0;
    total_sectors = 0;
    memset(model, 0, sizeof(model));
    if (ata_init_legacy() == 0) return 0;

    if (ahci_init() == 0 && ahci_present()) {
        ahci_mode = 1;
        present = 1;
        total_sectors = ahci_sectors();
        return 0;
    }
    return -1;
}

int ata_present(void) { return present; }
uint32_t ata_sectors(void) { return total_sectors; }

static int ata_select(uint32_t lba) {
    if (!present) return -1;
    if (wait_not_busy() != 0) return -1;
    outb(ATA_HDDEV, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    ata_delay();
    outb(ATA_SECCNT, 1);
    outb(ATA_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA2, (uint8_t)((lba >> 16) & 0xFF));
    return 0;
}

int ata_read_sector(uint32_t lba, void *buf) {
    if (lba >= total_sectors) return -1;
    if (ahci_mode) return ahci_read_sector(lba, buf);
    if (ata_select(lba) != 0) return -1;
    outb(ATA_CMD, 0x20);
    ata_delay();
    if (wait_drq() != 0) return -1;
    insw(ATA_DATA, buf, 256);
    return 0;
}

int ata_write_sector(uint32_t lba, const void *buf) {
    if (lba >= total_sectors) return -1;
    if (ahci_mode) return ahci_write_sector(lba, buf);
    if (ata_select(lba) != 0) return -1;
    outb(ATA_CMD, 0x30);
    ata_delay();
    if (wait_drq() != 0) return -1;
    outsw(ATA_DATA, buf, 256);
    if (wait_not_busy() != 0) return -1;
    outb(ATA_CMD, 0xE7);
    ata_delay();
    if (wait_not_busy() != 0) return -1;
    if (inb(ATA_STATUS) & (ATA_SR_ERR | ATA_SR_DF)) return -1;
    return 0;
}

void ata_info(char *out, size_t n) {
    if (!present) { snprintf(out, n, "none"); return; }
    if (ahci_mode) { ahci_info(out, n); return; }
    uint32_t mb = total_sectors / 2048;
    snprintf(out, n, "%s (%u MiB, %u sectors)", model, mb, total_sectors);
}
