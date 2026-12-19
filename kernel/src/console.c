#include "kernel.h"
#include "io.h"
#include "bootinfo.h"
#include "font8x16.h"

#define VGA_COLS 80
#define VGA_ROWS 25
#define VGA_MEM  ((volatile uint16_t *)0xB8000)


static uint16_t shadow[VGA_COLS * VGA_ROWS];
static int cur_x, cur_y;
static int reg_top, reg_bottom, reg_left, reg_right;
static int fg_idx = 7, bg_idx = 0;
static int def_fg = 7, def_bg = 0;
static uint8_t palette[16] = { 0, 4, 2, 6, 1, 5, 3, 7, 8, 12, 10, 14, 9, 13, 11, 15 };
const uint8_t vga_default_palette[16] = { 0, 4, 2, 6, 1, 5, 3, 7, 8, 12, 10, 14, 9, 13, 11, 15 };
static int cursor_visible = 1;
static int saved_x, saved_y;


#define SCROLLBACK_LINES 400
static uint16_t sb_lines[SCROLLBACK_LINES][VGA_COLS];
static int sb_count = 0;
static int view_offset = 0;
static int view_mode = 0;
static uint16_t saved_shadow[VGA_COLS * VGA_ROWS];
static int saved_cur_x = 0, saved_cur_y = 0;
static int saved_reg_top = 0, saved_reg_bottom = VGA_ROWS - 1, saved_reg_left = 0, saved_reg_right = VGA_COLS - 1;
static int saved_cursor_visible = 1;


static int esc_state;
static char csi_buf[24];
static int csi_len;


static int fb_active;
static uint8_t *fb_base;
static uint32_t fb_w, fb_h, fb_pitch, fb_bpp;
static uint32_t fb_red_mask, fb_green_mask, fb_blue_mask, fb_format;
static uint32_t fb_scale;
static int fb_x0, fb_y0;
static int fb_cursor_idx = -1;
static int fb_bytes;
static uint32_t fb_native[16];

static const uint32_t vga_rgb[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
    0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
    0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF
};

static uint32_t fb_scale_mask(uint32_t c, uint32_t mask) {
    if (!mask) return 0;
    uint32_t sh = 0;
    while (!(mask & 1)) { mask >>= 1; sh++; }
    return (((c * (mask + 1)) >> 8) << sh) & (mask << sh);
}

static uint32_t fb_color_native(uint32_t rgb) {
    if (fb_bpp == 32) {
        if (fb_format == FB_FORMAT_BGRX) return rgb;
        if (fb_format == FB_FORMAT_RGBX)
            return ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
        return fb_scale_mask((rgb >> 16) & 0xFF, fb_red_mask) |
               fb_scale_mask((rgb >> 8) & 0xFF, fb_green_mask) |
               fb_scale_mask(rgb & 0xFF, fb_blue_mask);
    }
    return rgb;
}

static void fb_put_pixel(int x, int y, uint32_t rgb) {
    if (!fb_active || x < 0 || y < 0 || (uint32_t)x >= fb_w || (uint32_t)y >= fb_h) return;
    uint32_t bytes = fb_bytes ? fb_bytes : (fb_bpp / 8);
    if (bytes < 3) return;
    uint8_t *p = fb_base + (uint32_t)y * fb_pitch * bytes + (uint32_t)x * bytes;
    if (fb_bpp == 32) {
        *(uint32_t *)p = fb_color_native(rgb);
    } else if (fb_bpp == 24) {
        if (fb_format == FB_FORMAT_RGBX) {
            p[0] = (uint8_t)((rgb >> 16) & 0xFF);
            p[1] = (uint8_t)((rgb >> 8) & 0xFF);
            p[2] = (uint8_t)(rgb & 0xFF);
        } else {
            p[0] = (uint8_t)(rgb & 0xFF);
            p[1] = (uint8_t)((rgb >> 8) & 0xFF);
            p[2] = (uint8_t)((rgb >> 16) & 0xFF);
        }
    }
}

static void fb_fill_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!fb_active || w <= 0 || h <= 0) return;
    uint32_t px = fb_color_native(rgb);
    if (fb_bpp == 32) {
        for (int yy = 0; yy < h; yy++) {
            uint32_t *row = (uint32_t *)(fb_base + (uint32_t)(y + yy) * fb_pitch * 4 + (uint32_t)x * 4);
            for (int xx = 0; xx < w; xx++) row[xx] = px;
        }
    } else {
        for (int yy = 0; yy < h; yy++)
            for (int xx = 0; xx < w; xx++)
                fb_put_pixel(x + xx, y + yy, rgb);
    }
}

static uint32_t fb_ansi_color(int idx) {
    return vga_rgb[palette[idx & 15] & 15];
}

static void fb_clear_screen(void) {
    if (!fb_active) return;
    if (fb_bpp == 32)
        memset(fb_base, 0, (size_t)fb_pitch * fb_h * 4);
    else
        memset(fb_base, 0, (size_t)fb_pitch * fb_h * 3);
    fb_cursor_idx = -1;
}

static void fb_draw_cell(int idx) {
    if (!fb_active || idx < 0 || idx >= VGA_COLS * VGA_ROWS) return;
    uint16_t cell = shadow[idx];
    uint8_t ch = (uint8_t)(cell & 0xFF);
    uint8_t a = (uint8_t)(cell >> 8);
    uint32_t fg = fb_native[a & 15];
    uint32_t bg = fb_native[(a >> 4) & 15];
    int row = idx / VGA_COLS, col = idx % VGA_COLS;
    int px = fb_x0 + col * 8 * (int)fb_scale;
    int py = fb_y0 + row * 16 * (int)fb_scale;
    int sc = (int)fb_scale;
    if (fb_bpp == 32) {
        for (int gy = 0; gy < 16; gy++) {
            uint8_t bits = font8x16[ch][gy];
            for (int vs = 0; vs < sc; vs++) {
                uint32_t *p = (uint32_t *)(fb_base + (uint32_t)(py + gy * sc + vs) * fb_pitch * 4 + (uint32_t)px * 4);
                for (int gx = 0; gx < 8; gx++) {
                    uint32_t color = (bits & (0x80 >> gx)) ? fg : bg;
                    for (int hs = 0; hs < sc; hs++) *p++ = color;
                }
            }
        }
    } else {
        for (int gy = 0; gy < 16; gy++) {
            uint8_t bits = font8x16[ch][gy];
            for (int gx = 0; gx < 8; gx++) {
                uint32_t color = (bits & (0x80 >> gx)) ? fg : bg;
                fb_fill_rect(px + gx * sc, py + gy * sc, sc, sc, color);
            }
        }
    }
}

static void fb_refresh_cursor(void) {
    if (!fb_active) return;
    if (fb_cursor_idx >= 0 && fb_cursor_idx != cur_y * VGA_COLS + cur_x)
        fb_draw_cell(fb_cursor_idx);
    fb_cursor_idx = -1;
    if (!cursor_visible) return;
    int idx = cur_y * VGA_COLS + cur_x;
    fb_draw_cell(idx);
    uint16_t cell = shadow[idx];
    uint8_t a = (uint8_t)(cell >> 8);
    uint32_t fg = fb_ansi_color(a & 15);
    int row = idx / VGA_COLS, col = idx % VGA_COLS;
    int sc = (int)fb_scale;
    int px = fb_x0 + col * 8 * sc;
    int py = fb_y0 + row * 16 * sc;
    fb_fill_rect(px, py + 14 * sc, 8 * sc, 2 * sc, fg);
    fb_cursor_idx = idx;
}

static void fb_recompute_colors(void) {
    if (!fb_active) return;
    for (int i = 0; i < 16; i++) fb_native[i] = fb_color_native(fb_ansi_color(i));
}

static void fb_set_pat_wc(void) {

    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d & (1u << 16))) return;
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0x277));
    uint64_t pat = ((uint64_t)hi << 32) | lo;
    __asm__ volatile("wbinvd");
    pat &= ~(0xFFULL << 8);
    pat |= (0x01ULL << 8);
    lo = (uint32_t)pat;
    hi = (uint32_t)(pat >> 32);
    __asm__ volatile("wrmsr" :: "a"(lo), "d"(hi), "c"(0x277));
    __asm__ volatile("wbinvd");
}

static void fb_set_mtrr_wc(uint64_t base, uint64_t size) {
    if (!base || !size) return;
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    if (!(d & (1u << 12))) return;
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xFE));
    uint64_t cap = ((uint64_t)hi << 32) | lo;
    if (!(cap & (1ULL << 10))) return;
    int n = (int)(cap & 0xFF);
    if (n <= 0) return;

    uint64_t sz = 1;
    while (sz < size) sz <<= 1;
    if (sz < 4096) sz = 4096;
    uint64_t aligned = base & ~(sz - 1);
    while (base + size > aligned + sz) { sz <<= 1; aligned = base & ~(sz - 1); }

    for (int i = 0; i < n; i++) {
        uint32_t mlo, mhi;
        __asm__ volatile("rdmsr" : "=a"(mlo), "=d"(mhi) : "c"(0x201 + 2 * i));
        if (mlo & (1u << 11)) continue;

        uint64_t cr0;
        __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
        uint64_t cr0_off = cr0 | (1ULL << 30);
        cr0_off &= ~(1ULL << 29);
        __asm__ volatile("wbinvd");
        __asm__ volatile("mov %0, %%cr0" :: "r"(cr0_off));

        uint64_t base_msr = aligned | 1ULL;
        uint32_t blo = (uint32_t)base_msr;
        uint32_t bhi = (uint32_t)(base_msr >> 32);
        __asm__ volatile("wrmsr" :: "a"(blo), "d"(bhi), "c"(0x200 + 2 * i));

        uint64_t mask_val = (~(sz - 1)) | (1ULL << 11);
        uint32_t mlo2 = (uint32_t)mask_val;
        uint32_t mhi2 = (uint32_t)(mask_val >> 32);
        __asm__ volatile("wrmsr" :: "a"(mlo2), "d"(mhi2), "c"(0x201 + 2 * i));

        __asm__ volatile("wbinvd");
        __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));
        return;
    }
}

static void fb_init(void) {
    fb_active = 0;
    const bootinfo_t *bi = (const bootinfo_t *)BOOTINFO_ADDR;
    if (bi->magic != BOOTINFO_MAGIC || bi->mode != BOOT_MODE_UEFI) return;
    if (!bi->fb_addr || !bi->fb_width || !bi->fb_height || !bi->fb_pitch) return;
    if (bi->fb_bpp != 32 && bi->fb_bpp != 24) return;
    fb_base = (uint8_t *)bi->fb_addr;
    fb_w = bi->fb_width;
    fb_h = bi->fb_height;
    fb_pitch = bi->fb_pitch;
    fb_bpp = bi->fb_bpp;
    fb_red_mask = bi->fb_red_mask;
    fb_green_mask = bi->fb_green_mask;
    fb_blue_mask = bi->fb_blue_mask;
    fb_format = bi->fb_format;
    fb_bytes = fb_bpp / 8;

    const bootinfo_t *bi2 = (const bootinfo_t *)BOOTINFO_ADDR;
    fb_set_pat_wc();
    fb_set_mtrr_wc(bi2->fb_phys ? bi2->fb_phys : bi2->fb_addr, bi2->fb_size);
    uint32_t sx = fb_w / (VGA_COLS * 8);
    uint32_t sy = fb_h / (VGA_ROWS * 16);
    fb_scale = sx < sy ? sx : sy;
    if (fb_scale < 1) fb_scale = 1;
    if (fb_scale > 4) fb_scale = 4;
    fb_active = 1;
    fb_recompute_colors();
    int used_w = VGA_COLS * 8 * (int)fb_scale;
    int used_h = VGA_ROWS * 16 * (int)fb_scale;
    fb_x0 = ((int)fb_w - used_w) / 2;
    fb_y0 = ((int)fb_h - used_h) / 2;
    if (fb_x0 < 0) fb_x0 = 0;
    if (fb_y0 < 0) fb_y0 = 0;
    fb_active = 1;
    fb_clear_screen();
}


static uint8_t map_attr(int fg, int bg) {
    return (uint8_t)((palette[bg & 15] << 4) | (palette[fg & 15] & 15));
}

static uint16_t make_cell(char c, int fg, int bg) {
    return (uint16_t)((uint8_t)c) | (uint16_t)((uint16_t)((fg & 15) | ((bg & 15) << 4)) << 8);
}

static void sync_cell(int idx) {
    if (fb_active) { fb_draw_cell(idx); return; }
    uint16_t cell = shadow[idx];
    uint8_t ch = (uint8_t)(cell & 0xFF);
    uint8_t a = (uint8_t)(cell >> 8);
    VGA_MEM[idx] = (uint16_t)ch | (uint16_t)((uint16_t)map_attr(a & 15, (a >> 4) & 15) << 8);
}

static void sync_all(void) {
    for (int i = 0; i < VGA_ROWS * VGA_COLS; i++) sync_cell(i);
}

static void cursor_update(void) {
    if (fb_active) { fb_refresh_cursor(); return; }
    uint16_t pos;
    if (cursor_visible) pos = (uint16_t)(cur_y * VGA_COLS + cur_x);
    else pos = 0x0F00;
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

static void clear_row(int row, int fg, int bg) {
    uint16_t blank = make_cell(' ', fg, bg);
    for (int x = 0; x < VGA_COLS; x++) {
        shadow[row * VGA_COLS + x] = blank;
        sync_cell(row * VGA_COLS + x);
    }
}

static void clear_region_row(int row) {
    uint16_t blank = make_cell(' ', fg_idx, bg_idx);
    for (int x = reg_left; x <= reg_right; x++) {
        shadow[row * VGA_COLS + x] = blank;
        sync_cell(row * VGA_COLS + x);
    }
}

static void scroll_up_region(void) {
    if (reg_left == 0 && reg_right == VGA_COLS - 1) {
        if (sb_count == SCROLLBACK_LINES) {
            memmove(sb_lines[0], sb_lines[1], (SCROLLBACK_LINES - 1) * VGA_COLS * sizeof(uint16_t));
            sb_count--;
        }
        memcpy(sb_lines[sb_count], &shadow[reg_top * VGA_COLS], VGA_COLS * sizeof(uint16_t));
        sb_count++;
    }
    if (fb_active && reg_left == 0 && reg_right == VGA_COLS - 1) {

        int rows = reg_bottom - reg_top;
        if (rows > 0) {
            memmove(&shadow[reg_top * VGA_COLS], &shadow[(reg_top + 1) * VGA_COLS],
                    (size_t)rows * VGA_COLS * sizeof(uint16_t));
        }
        uint16_t blank = make_cell(' ', fg_idx, bg_idx);
        for (int x = 0; x < VGA_COLS; x++) shadow[reg_bottom * VGA_COLS + x] = blank;
        int cell_h = 16 * (int)fb_scale;
        int row_pixels = VGA_COLS * 8 * (int)fb_scale;
        int bytes = fb_bpp / 8;
        int top_py = fb_y0 + reg_top * cell_h;
        int total_rows = rows * cell_h;
        uint8_t *dst = fb_base + (uint64_t)top_py * fb_pitch * bytes + fb_x0 * bytes;
        uint8_t *src = dst + (uint64_t)cell_h * fb_pitch * bytes;
        size_t line_bytes = (size_t)row_pixels * bytes;
        for (int y = 0; y < total_rows; y++) {
            memmove(dst, src, line_bytes);
            dst += (size_t)fb_pitch * bytes;
            src += (size_t)fb_pitch * bytes;
        }
        uint32_t bg = fb_ansi_color(bg_idx);
        if (bg == 0) {
            for (int y = 0; y < cell_h; y++) {
                memset(dst, 0, line_bytes);
                dst += (size_t)fb_pitch * bytes;
            }
        } else {
            fb_fill_rect(fb_x0, fb_y0 + reg_bottom * cell_h, row_pixels, cell_h, bg);
        }
        fb_cursor_idx = -1;
        return;
    }
    for (int y = reg_top; y < reg_bottom; y++) {
        for (int x = reg_left; x <= reg_right; x++) {
            shadow[y * VGA_COLS + x] = shadow[(y + 1) * VGA_COLS + x];
            sync_cell(y * VGA_COLS + x);
        }
    }
    clear_region_row(reg_bottom);
}

void term_copy_row(int dst, int src, int n) {
    if (dst < 0 || dst >= VGA_ROWS || src < 0 || src >= VGA_ROWS) return;
    for (int x = 0; x < n && x < VGA_COLS; x++) {
        shadow[dst * VGA_COLS + x] = shadow[src * VGA_COLS + x];
        sync_cell(dst * VGA_COLS + x);
    }
}

static void term_view_exit(void);
static void term_view_render(void);

int term_view_active(void) {
    return view_mode;
}

void term_scroll_view(int delta) {
    int new_offset = view_offset + delta;
    if (new_offset < 0) new_offset = 0;
    if (new_offset > sb_count) new_offset = sb_count;
    if (new_offset == view_offset) return;
    view_offset = new_offset;
    if (view_offset == 0) term_view_exit();
    else term_view_render();
}

static void term_view_exit(void) {
    if (!view_mode) { view_offset = 0; return; }
    memcpy(shadow, saved_shadow, sizeof(shadow));
    cur_x = saved_cur_x; cur_y = saved_cur_y;
    reg_top = saved_reg_top; reg_bottom = saved_reg_bottom;
    reg_left = saved_reg_left; reg_right = saved_reg_right;
    cursor_visible = saved_cursor_visible;
    view_mode = 0;
    view_offset = 0;
    sync_all();
    cursor_update();
}

static void term_view_render(void) {
    if (view_offset <= 0) { term_view_exit(); return; }
    if (view_offset > sb_count) view_offset = sb_count;
    if (!view_mode) {
        memcpy(saved_shadow, shadow, sizeof(shadow));
        saved_cur_x = cur_x; saved_cur_y = cur_y;
        saved_reg_top = reg_top; saved_reg_bottom = reg_bottom;
        saved_reg_left = reg_left; saved_reg_right = reg_right;
        saved_cursor_visible = cursor_visible;
        view_mode = 1;
    }
    int start = sb_count - view_offset;
    for (int r = 0; r < VGA_ROWS; r++) {
        int idx = start + r;
        for (int c = 0; c < VGA_COLS; c++) {
            uint16_t cell;
            if (idx < sb_count) cell = sb_lines[idx][c];
            else cell = saved_shadow[(idx - sb_count) * VGA_COLS + c];
            shadow[r * VGA_COLS + c] = cell;
        }
    }
    cursor_visible = 0;
    sync_all();
    cursor_update();
}

void term_scroll_up(void) {
    scroll_up_region();
    cursor_update();
}

static int serial_ok = 1;

static void serial_init(void) {
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);

    serial_ok = (inb(0x3F8 + 5) != 0xFF);
}

static void serial_putc(char c) {
    if (!serial_ok) return;
    if (!(inb(0x3F8 + 5) & 0x20)) return;
    outb(0x3F8, (uint8_t)c);
}

void term_init(void) {
    serial_init();
    fb_init();
    cur_x = cur_y = 0;
    reg_top = 0;
    reg_bottom = VGA_ROWS - 1;
    reg_left = 0;
    reg_right = VGA_COLS - 1;
    fg_idx = def_fg = 7; bg_idx = def_bg = 0;
    cursor_visible = 1;
    esc_state = 0; csi_len = 0;
    for (int i = 0; i < VGA_ROWS * VGA_COLS; i++) shadow[i] = make_cell(' ', fg_idx, bg_idx);
    sync_all();
    cursor_update();
}

void term_set_attr(uint8_t fg, uint8_t bg) {
    fg_idx = fg & 15;
    bg_idx = bg & 15;
}

void term_reset_attr(void) {
    fg_idx = def_fg;
    bg_idx = def_bg;
}

uint8_t term_make_attr(uint8_t fg, uint8_t bg) {
    return (uint8_t)((fg & 15) | ((bg & 15) << 4));
}

void term_set_palette(const uint8_t pal[16], uint8_t fg, uint8_t bg) {
    for (int i = 0; i < 16; i++) palette[i] = pal[i] & 15;
    def_fg = fg & 15;
    def_bg = bg & 15;
    fg_idx = def_fg;
    bg_idx = def_bg;
    fb_recompute_colors();
    sync_all();
    cursor_update();
}

void term_clear(void) {
    if (view_offset != 0) term_view_exit();
    fg_idx = def_fg; bg_idx = def_bg;
    for (int i = 0; i < VGA_ROWS * VGA_COLS; i++) shadow[i] = make_cell(' ', fg_idx, bg_idx);
    sync_all();
    cur_x = cur_y = 0;
    reg_top = 0;
    reg_bottom = VGA_ROWS - 1;
    reg_left = 0;
    reg_right = VGA_COLS - 1;
    esc_state = 0;
    cursor_update();
}

void term_set_region_ex(int top, int bottom, int left, int right) {
    if (top < 0) top = 0;
    if (bottom >= VGA_ROWS) bottom = VGA_ROWS - 1;
    if (top > bottom) { top = 0; bottom = VGA_ROWS - 1; }
    if (left < 0) left = 0;
    if (right >= VGA_COLS) right = VGA_COLS - 1;
    if (left > right) { left = 0; right = VGA_COLS - 1; }
    reg_top = top;
    reg_bottom = bottom;
    reg_left = left;
    reg_right = right;
    cur_x = left;
    cur_y = top;
    cursor_update();
}

void term_set_region(int top, int bottom) {
    term_set_region_ex(top, bottom, 0, VGA_COLS - 1);
}

void term_get_region(int *top, int *bottom, int *left, int *right) {
    if (top) *top = reg_top;
    if (bottom) *bottom = reg_bottom;
    if (left) *left = reg_left;
    if (right) *right = reg_right;
}

void term_get_cursor(int *row, int *col) {
    if (row) *row = cur_y;
    if (col) *col = cur_x;
}

void term_reset_region(void) {
    reg_top = 0;
    reg_bottom = VGA_ROWS - 1;
    reg_left = 0;
    reg_right = VGA_COLS - 1;
}

void term_set_cursor(int row, int col) {
    if (row < 0) row = 0;
    if (row >= VGA_ROWS) row = VGA_ROWS - 1;
    if (col < 0) col = 0;
    if (col >= VGA_COLS) col = VGA_COLS - 1;
    cur_y = row; cur_x = col;
    cursor_update();
}

int term_rows(void) { return VGA_ROWS; }
int term_cols(void) { return VGA_COLS; }
int term_fb_active(void) { return fb_active; }
void term_display_info(char *out, size_t n) {
    if (!out || !n) return;
    if (fb_active)
        snprintf(out, n, "UEFI GOP framebuffer %ux%u %u-bpp (80x25 console, scale %ux)",
                 (unsigned)fb_w, (unsigned)fb_h, (unsigned)fb_bpp, (unsigned)fb_scale);
    else
        snprintf(out, n, "VGA text 80x25");
}

void term_show_cursor(int show) {
    cursor_visible = show ? 1 : 0;
    if (fb_active) { cursor_update(); return; }
    if (show) cursor_update();
    else {
        outb(0x3D4, 0x0F);
        outb(0x3D5, 0x0F);
        outb(0x3D4, 0x0E);
        outb(0x3D5, 0x00);
    }
}

void term_put_at(int row, int col, uint8_t attr, const char *s) {
    if (view_offset != 0) term_view_exit();
    if (row < 0 || row >= VGA_ROWS) return;
    int fg = attr & 15, bg = (attr >> 4) & 15;
    while (*s && col < VGA_COLS) {
        if (col >= 0) {
            int idx = row * VGA_COLS + col;
            shadow[idx] = make_cell(*s, fg, bg);
            sync_cell(idx);
        }
        s++; col++;
    }
}

static void newline(void) {
    if (cur_y >= reg_bottom) {
        cur_y = reg_bottom;
        scroll_up_region();
    } else if (cur_y < VGA_ROWS - 1) {
        cur_y++;
    }
}

static void put_char_raw(char c) {
    if (cur_x < reg_left) cur_x = reg_left;
    if (c == '\n') {
        cur_x = reg_left;
        newline();
    } else if (c == '\r') {
        cur_x = reg_left;
    } else if (c == '\b') {
        if (cur_x > reg_left) cur_x--;
    } else if (c == '\t') {
        int next = reg_left + (((cur_x - reg_left) + 8) & ~7);
        while (cur_x < next && cur_x < reg_right) {
            int idx = cur_y * VGA_COLS + cur_x;
            shadow[idx] = make_cell(' ', fg_idx, bg_idx);
            sync_cell(idx);
            cur_x++;
        }
    } else if ((uint8_t)c >= 32) {
        if (cur_x > reg_right) {
            cur_x = reg_left;
            newline();
        }
        int idx = cur_y * VGA_COLS + cur_x;
        shadow[idx] = make_cell(c, fg_idx, bg_idx);
        sync_cell(idx);
        cur_x++;
    }
}

static int csi_get(int idx) {
    int cur = 0, n = 0, have = 0;
    for (int i = 0; i <= csi_len; i++) {
        char c = (i < csi_len) ? csi_buf[i] : ';';
        if (is_digit((uint8_t)c)) { n = n * 10 + (c - '0'); have = 1; }
        else if (c == ';') {
            if (cur == idx) return have ? n : 0;
            cur++; n = 0; have = 0;
        }
    }
    return 0;
}

static void sgr(int p) {
    if (p == 0) { fg_idx = def_fg; bg_idx = def_bg; }
    else if (p == 1) { if (fg_idx < 8) fg_idx += 8; }
    else if (p == 2) { fg_idx &= 7; }
    else if (p == 22) { fg_idx &= 7; }
    else if (p >= 30 && p <= 37) fg_idx = p - 30;
    else if (p == 39) fg_idx = def_fg;
    else if (p >= 40 && p <= 47) bg_idx = p - 40;
    else if (p == 49) bg_idx = def_bg;
    else if (p >= 90 && p <= 97) fg_idx = p - 90 + 8;
    else if (p >= 100 && p <= 107) bg_idx = p - 100 + 8;
}

static void handle_csi(char final) {
    csi_buf[csi_len] = 0;
    int p1 = csi_len ? csi_get(0) : 0;
    int p2 = csi_len ? csi_get(1) : 0;
    if (csi_buf[0] == '?' || csi_buf[0] == '>') return;

    switch (final) {
    case 'm': {
        if (csi_len == 0) { sgr(0); break; }
        int val = 0, have = 0;
        for (int i = 0; i <= csi_len; i++) {
            char c = (i < csi_len) ? csi_buf[i] : ';';
            if (is_digit((uint8_t)c)) { val = val * 10 + (c - '0'); have = 1; }
            else if (c == ';') {
                sgr(have ? val : 0);
                val = 0; have = 0;
            }
        }
        break;
    }
    case 'H': case 'f': {
        int r = p1 ? p1 : 1, c = p2 ? p2 : 1;
        cur_y = r - 1; cur_x = c - 1;
        if (cur_y < 0) cur_y = 0;
        if (cur_y >= VGA_ROWS) cur_y = VGA_ROWS - 1;
        if (cur_x < 0) cur_x = 0;
        if (cur_x >= VGA_COLS) cur_x = VGA_COLS - 1;
        break;
    }
    case 'A': cur_y -= p1 ? p1 : 1; if (cur_y < 0) cur_y = 0; break;
    case 'B': cur_y += p1 ? p1 : 1; if (cur_y >= VGA_ROWS) cur_y = VGA_ROWS - 1; break;
    case 'C': cur_x += p1 ? p1 : 1; if (cur_x >= VGA_COLS) cur_x = VGA_COLS - 1; break;
    case 'D': cur_x -= p1 ? p1 : 1; if (cur_x < 0) cur_x = 0; break;
    case 'G': cur_x = (p1 ? p1 : 1) - 1; break;
    case 'd': cur_y = (p1 ? p1 : 1) - 1; break;
    case 'J': {
        int mode = p1;
        if (mode == 2 || mode == 3) {
            for (int i = 0; i < VGA_ROWS * VGA_COLS; i++) shadow[i] = make_cell(' ', fg_idx, bg_idx);
            sync_all();
        } else if (mode == 0) {
            for (int x = cur_x; x < VGA_COLS; x++) {
                int idx = cur_y * VGA_COLS + x;
                shadow[idx] = make_cell(' ', fg_idx, bg_idx);
                sync_cell(idx);
            }
            for (int y = cur_y + 1; y < VGA_ROWS; y++) clear_row(y, fg_idx, bg_idx);
        }
        break;
    }
    case 'K': {
        int mode = p1;
        int from = mode == 0 ? cur_x : 0;
        int to = mode == 1 ? cur_x : VGA_COLS - 1;
        if (mode == 2) { from = 0; to = VGA_COLS - 1; }
        for (int x = from; x <= to; x++) {
            int idx = cur_y * VGA_COLS + x;
            shadow[idx] = make_cell(' ', fg_idx, bg_idx);
            sync_cell(idx);
        }
        break;
    }
    case 's': saved_x = cur_x; saved_y = cur_y; break;
    case 'u': cur_x = saved_x; cur_y = saved_y; break;
    case 'r': {
        int top = p1 ? p1 : 1, bot = p2 ? p2 : VGA_ROWS;
        if (top < 1) top = 1;
        if (bot > VGA_ROWS) bot = VGA_ROWS;
        if (top >= bot) { top = 1; bot = VGA_ROWS; }
        reg_top = top - 1; reg_bottom = bot - 1;
        cur_x = 0; cur_y = reg_top;
        break;
    }
    default:
        break;
    }
}

void term_putc(char c) {
    if (view_offset != 0) term_view_exit();
    serial_putc(c);
    if (esc_state == 0) {
        if ((uint8_t)c == 27) { esc_state = 1; return; }
        put_char_raw(c);
    } else if (esc_state == 1) {
        if (c == '[') { esc_state = 2; csi_len = 0; csi_buf[0] = 0; return; }
        if (c == ']') { esc_state = 3; return; }
        if (c == '(' || c == ')' || c == '#') { esc_state = 4; return; }
        esc_state = 0;
    } else if (esc_state == 2) {
        if (c >= 0x40 && c <= 0x7E) {
            handle_csi(c);
            esc_state = 0;
        } else if (csi_len < (int)sizeof(csi_buf) - 1) {
            csi_buf[csi_len++] = c;
        }
    } else if (esc_state == 3) {
        if (c == 7 || c == 27) esc_state = 0;
    } else if (esc_state == 4) {
        esc_state = 0;
    }
    cursor_update();
}

void term_write(const char *s) {
    while (*s) term_putc(*s++);
    cursor_update();
}

void term_printf(const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    term_write(buf);
}
