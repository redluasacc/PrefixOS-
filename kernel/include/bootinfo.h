
#ifndef BOOTINFO_H
#define BOOTINFO_H

#include <stdint.h>

#define BOOTINFO_ADDR   0x4000
#define BOOTINFO_MAGIC  0x544F4F42u
#define E820_COUNT_ADDR 0x5000
#define E820_BASE_ADDR  0x5010
#define E820_MAX        128

#define BOOT_MODE_BIOS 0
#define BOOT_MODE_UEFI 1

#define FB_FORMAT_RGBX   0
#define FB_FORMAT_BGRX   1
#define FB_FORMAT_BITMASK 2

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t mode;
    uint64_t fb_addr;
    uint32_t fb_width;
    uint32_t fb_height;
    uint32_t fb_pitch;
    uint32_t fb_bpp;
    uint32_t fb_red_mask;
    uint32_t fb_green_mask;
    uint32_t fb_blue_mask;
    uint32_t fb_format;
    uint64_t fb_size;
    uint64_t fb_phys;
} bootinfo_t;

#endif
