#include "kernel.h"
#include "cmd.h"
#include "embed_blobs.h"

extern uint8_t __kernel_start[], __kernel_image_end[];
extern uint8_t pristine_image[];


#define PART_LBA        2048u
#define PART_SECTORS    65536u
#define PART_SPC        4u
#define PART_RESERVED   1u
#define PART_FATS       2u
#define PART_ROOT_ENTS  512u
#define PART_ROOT_SECS  ((PART_ROOT_ENTS * 32u) / 512u)
#define PART_FAT_SECS   64u
#define PART_DATA_START (PART_RESERVED + PART_FATS * PART_FAT_SECS + PART_ROOT_SECS)
#define SNAP_LBA        (PART_LBA + PART_SECTORS)
#define PART_CLUSTERS   ((PART_SECTORS - PART_DATA_START) / PART_SPC)

static uint8_t sec_buf[512];
static uint8_t fat_buf[PART_FAT_SECS * 512];
static uint8_t root_buf[PART_ROOT_SECS * 512];
static uint8_t dir_buf[PART_SPC * 512];

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static int write_sectors(uint32_t lba, const uint8_t *src, uint32_t bytes) {
    uint32_t sectors = (bytes + 511u) / 512u;
    for (uint32_t s = 0; s < sectors; s++) {
        memset(sec_buf, 0, 512);
        uint32_t off = s * 512u;
        uint32_t left = bytes - off;
        if (left > 512u) left = 512u;
        if (src && left) memcpy(sec_buf, src + off, left);
        if (ata_write_sector(lba + s, sec_buf) != 0) return -1;
    }
    return 0;
}

static void fat_set(uint32_t cluster, uint16_t val) {
    if (cluster * 2u + 1u < sizeof(fat_buf)) wr16(fat_buf + cluster * 2u, val);
}

static void fat_chain(uint32_t start, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        uint32_t c = start + i;
        fat_set(c, (i == count - 1) ? 0xFFFFu : (uint16_t)(c + 1u));
    }
}

static void dir_entry(uint8_t *e, const char *name11, uint8_t attr, uint16_t cluster, uint32_t size) {
    memset(e, 0, 32);
    memcpy(e, name11, 11);
    e[11] = attr;
    wr16(e + 26, cluster);
    wr32(e + 28, size);
}

static int fat_write_partition(uint32_t kernel_size) {
    uint32_t efi_clusters = (BOOTX64_SIZE + 2047u) / 2048u;
    uint32_t kern_clusters = (kernel_size + 2047u) / 2048u;
    if (!efi_clusters) efi_clusters = 1;
    if (!kern_clusters) kern_clusters = 1;

    uint32_t next = 2;
    uint32_t efi_dir_c = next++;
    uint32_t boot_dir_c = next++;
    uint32_t efi_file_c = next; next += efi_clusters;
    uint32_t pfx_dir_c = next++;
    uint32_t kern_file_c = next; next += kern_clusters;
    if (next > PART_CLUSTERS + 2u) return -2;

    memset(fat_buf, 0, sizeof(fat_buf));
    fat_set(0, 0xFFF8u);
    fat_set(1, 0xFFFFu);
    fat_set(efi_dir_c, 0xFFFFu);
    fat_set(boot_dir_c, 0xFFFFu);
    fat_chain(efi_file_c, efi_clusters);
    fat_set(pfx_dir_c, 0xFFFFu);
    fat_chain(kern_file_c, kern_clusters);


    memset(sec_buf, 0, 512);
    sec_buf[0] = 0xEB; sec_buf[1] = 0x3C; sec_buf[2] = 0x90;
    memcpy(sec_buf + 3, "PREFIXOS", 8);
    wr16(sec_buf + 11, 512);
    sec_buf[13] = PART_SPC;
    wr16(sec_buf + 14, PART_RESERVED);
    sec_buf[16] = PART_FATS;
    wr16(sec_buf + 17, PART_ROOT_ENTS);
    wr16(sec_buf + 19, 0);
    sec_buf[21] = 0xF8;
    wr16(sec_buf + 22, PART_FAT_SECS);
    wr16(sec_buf + 24, 32);
    wr16(sec_buf + 26, 16);
    wr32(sec_buf + 28, PART_LBA);
    wr32(sec_buf + 32, PART_SECTORS);
    sec_buf[36] = 0x80;
    sec_buf[38] = 0x29;
    wr32(sec_buf + 39, 0x50524658u);
    memcpy(sec_buf + 43, "PREFIXOS   ", 11);
    memcpy(sec_buf + 54, "FAT16   ", 8);
    sec_buf[510] = 0x55; sec_buf[511] = 0xAA;
    if (ata_write_sector(PART_LBA, sec_buf) != 0) return -1;

    uint32_t fat1 = PART_LBA + PART_RESERVED;
    uint32_t fat2 = fat1 + PART_FAT_SECS;
    for (uint32_t i = 0; i < PART_FAT_SECS; i++) {
        if (ata_write_sector(fat1 + i, fat_buf + i * 512u) != 0) return -1;
        if (ata_write_sector(fat2 + i, fat_buf + i * 512u) != 0) return -1;
    }

    uint32_t root_lba = fat2 + PART_FAT_SECS;
    memset(root_buf, 0, sizeof(root_buf));
    dir_entry(root_buf + 0,  "EFI        ", 0x10, (uint16_t)efi_dir_c, 0);
    dir_entry(root_buf + 32, "PREFIXOS   ", 0x10, (uint16_t)pfx_dir_c, 0);
    dir_entry(root_buf + 64, "PREFIXOS   ", 0x08, 0, 0);
    for (uint32_t i = 0; i < PART_ROOT_SECS; i++) {
        if (ata_write_sector(root_lba + i, root_buf + i * 512u) != 0) return -1;
    }

    uint32_t data_lba = root_lba + PART_ROOT_SECS;


    memset(dir_buf, 0, sizeof(dir_buf));
    dir_entry(dir_buf + 0,  ".          ", 0x10, (uint16_t)efi_dir_c, 0);
    dir_entry(dir_buf + 32, "..         ", 0x10, 0, 0);
    dir_entry(dir_buf + 64, "BOOT       ", 0x10, (uint16_t)boot_dir_c, 0);
    for (uint32_t i = 0; i < PART_SPC; i++)
        if (ata_write_sector(data_lba + i, dir_buf + i * 512u) != 0) return -1;
    data_lba += PART_SPC;


    memset(dir_buf, 0, sizeof(dir_buf));
    dir_entry(dir_buf + 0,  ".          ", 0x10, (uint16_t)boot_dir_c, 0);
    dir_entry(dir_buf + 32, "..         ", 0x10, (uint16_t)efi_dir_c, 0);
    dir_entry(dir_buf + 64, "BOOTX64 EFI", 0x20, (uint16_t)efi_file_c, BOOTX64_SIZE);
    for (uint32_t i = 0; i < PART_SPC; i++)
        if (ata_write_sector(data_lba + i, dir_buf + i * 512u) != 0) return -1;
    data_lba += PART_SPC;


    uint32_t efi_alloc = efi_clusters * PART_SPC * 512u;
    if (write_sectors(data_lba, bootx64, BOOTX64_SIZE) != 0) return -1;
    if (efi_alloc > ((BOOTX64_SIZE + 511u) / 512u) * 512u) {
        uint32_t pad_lba = data_lba + (BOOTX64_SIZE + 511u) / 512u;
        uint32_t pad_secs = (efi_alloc / 512u) - (BOOTX64_SIZE + 511u) / 512u;
        for (uint32_t i = 0; i < pad_secs; i++) {
            memset(sec_buf, 0, 512);
            if (ata_write_sector(pad_lba + i, sec_buf) != 0) return -1;
        }
    }
    data_lba += efi_clusters * PART_SPC;


    memset(dir_buf, 0, sizeof(dir_buf));
    dir_entry(dir_buf + 0,  ".          ", 0x10, (uint16_t)pfx_dir_c, 0);
    dir_entry(dir_buf + 32, "..         ", 0x10, 0, 0);
    dir_entry(dir_buf + 64, "KERNEL  BIN", 0x20, (uint16_t)kern_file_c, kernel_size);
    for (uint32_t i = 0; i < PART_SPC; i++)
        if (ata_write_sector(data_lba + i, dir_buf + i * 512u) != 0) return -1;
    data_lba += PART_SPC;


    const uint8_t *kimg = (const uint8_t *)pristine_image;
    if (write_sectors(data_lba, kimg, kernel_size) != 0) return -1;
    uint32_t kern_alloc = kern_clusters * PART_SPC * 512u;
    uint32_t used_secs = (kernel_size + 511u) / 512u;
    uint32_t alloc_secs = kern_alloc / 512u;
    for (uint32_t i = used_secs; i < alloc_secs; i++) {
        memset(sec_buf, 0, 512);
        if (ata_write_sector(data_lba + i, sec_buf) != 0) return -1;
    }
    return 0;
}

static void install_print_guide(void) {
    term_printf("\033[1mPrefixOS installer\033[0m\n");
    term_printf("Theme: %s (uses the terminal theme chosen with 'theme')\n\n", sh_theme_name(sh_theme_index));
    term_printf("This installer writes a bootable BIOS+UEFI PrefixOS system to /dev/hda.\n");
    term_printf("ALL DATA ON /dev/hda WILL BE ERASED in automatic mode.\n\n");
    term_printf("Data to complete the install:\n");
    term_printf("  - Target disk: /dev/hda (ATA or AHCI/SATA, IDE mode in QEMU)\n");
    term_printf("  - Minimum disk size: about 68 MiB (kernel + EFI partition + snapshot)\n");
    term_printf("  - Kernel image: embedded build/kernel.bin (clean copy saved at boot)\n");
    term_printf("  - Partitions written: MBR boot, FAT16 EFI (LBA 2048..67583), PrefixFS (LBA 67584..end)\n");
    term_printf("  - Login after install: root / prefix\n\n");
    term_printf("Installation types:\n");
    term_printf("  Automatic: erase /dev/hda and write the full bootable system.\n");
    term_printf("    Run: install --auto   (or install --yes)\n");
    term_printf("  Manual: edit the partition table yourself, then install.\n");
    term_printf("    Run: install --manual\n");
    term_printf("  Manual partition editing commands:\n");
    term_printf("    fdisk -l        list partitions on /dev/hda\n");
    term_printf("    fdisk init      create one PrefixFS partition at LBA 2048\n");
    term_printf("    rm / mv / ...   manage files inside PrefixOS\n");
    term_printf("  After manual partition work, run 'install --yes' to write the OS files.\n");
}

int cmd_install(int argc, char **argv) {
    int automatic = 0;
    int manual = 0;
    if (argc >= 2) {
        if (strcmp(argv[1], "--yes") == 0 || strcmp(argv[1], "--auto") == 0 ||
            strcmp(argv[1], "--automatic") == 0) automatic = 1;
        else if (strcmp(argv[1], "--manual") == 0) manual = 1;
        else if (strcmp(argv[1], "--guide") == 0 || strcmp(argv[1], "-h") == 0 ||
                 strcmp(argv[1], "--help") == 0) { install_print_guide(); return 0; }
        else { install_print_guide(); return 1; }
    } else {
        install_print_guide();
        term_printf("\nRun 'install --auto' for automatic installation or 'install --manual' for manual partition editing.\n");
        return 1;
    }
    if (manual) {
        install_print_guide();
        term_printf("\n\033[1mManual mode\033[0m\n");
        term_printf("No disk changes were made. Use 'fdisk -l' to inspect and 'fdisk init' to create a PrefixFS partition.\n");
        term_printf("Create or delete partitions with the available fdisk commands, then run 'install --yes'.\n");
        return 0;
    }
    if (!automatic) { install_print_guide(); return 1; }
    if (!ata_present()) {
        term_printf("install: no ATA disk /dev/hda found\n");
        return 1;
    }
    uint32_t ksize = (uint32_t)(__kernel_image_end - __kernel_start);
    uint32_t ksecs = (ksize + 511u) / 512u;
    if (ksize == 0 || ksize > (PART_LBA - 4u) * 512u) {
        term_printf("install: kernel image size %u does not fit before partition 1\n", ksize);
        return 1;
    }
    uint32_t total = ata_sectors();
    uint32_t snap_need = fs_disk_sectors_used() + 2048u;
    if (total < SNAP_LBA + snap_need) {
        term_printf("install: disk too small (%u MiB). Need at least %u MiB.\n",
                    total / 2048u, (SNAP_LBA + snap_need) / 2048u + 1u);
        return 1;
    }

    term_printf("install: kernel image %u bytes (%u sectors)\n", ksize, ksecs);
    term_printf("install: writing MBR and BIOS boot loader...\n");
    uint8_t mbr[512];
    memset(mbr, 0, sizeof(mbr));
    memcpy(mbr, stage1, 512);
    wr32(mbr + 12, 1);
    wr32(mbr + 16, ksize);
    wr32(mbr + 20, 0);
    mbr[24] = 1;
    uint8_t *p1 = mbr + 446;
    p1[0] = 0x80;
    p1[1] = 0xFE; p1[2] = 0xFF; p1[3] = 0xFF;
    p1[4] = 0xEF;
    p1[5] = 0xFE; p1[6] = 0xFF; p1[7] = 0xFF;
    wr32(p1 + 8, PART_LBA);
    wr32(p1 + 12, PART_SECTORS);
    uint8_t *p2 = mbr + 462;
    p2[0] = 0x00;
    p2[1] = 0xFE; p2[2] = 0xFF; p2[3] = 0xFF;
    p2[4] = 0x7F;
    p2[5] = 0xFE; p2[6] = 0xFF; p2[7] = 0xFF;
    wr32(p2 + 8, SNAP_LBA);
    wr32(p2 + 12, total - SNAP_LBA);
    mbr[510] = 0x55; mbr[511] = 0xAA;
    if (ata_write_sector(0, mbr) != 0) { term_printf("install: MBR write failed\n"); return 1; }

    if (write_sectors(1, stage2, STAGE2_SIZE) != 0) {
        term_printf("install: stage 2 write failed\n"); return 1;
    }
    if (write_sectors(4, (const uint8_t *)pristine_image, ksize) != 0) {
        term_printf("install: kernel write failed\n"); return 1;
    }

    term_printf("install: writing FAT16 EFI System Partition...\n");
    int r = fat_write_partition(ksize);
    if (r != 0) {
        term_printf("install: FAT partition write failed (%d)\n", r);
        return 1;
    }

    term_printf("install: saving PrefixFS snapshot to LBA %u...\n", SNAP_LBA);
    r = fs_save_disk();
    if (r != 0) {
        term_printf("install: snapshot save failed (%d)\n", r);
        return 1;
    }

    term_printf("install: complete. PrefixOS is installed on /dev/hda.\n");
    term_printf("install: reboot and boot from the disk (BIOS or UEFI).\n");
    return 0;
}
