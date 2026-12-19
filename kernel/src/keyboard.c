#include "kernel.h"
#include "io.h"

#define KBD_DATA 0x60
#define KBD_STAT 0x64
#define QUEUE_SIZE 128

static volatile int queue[QUEUE_SIZE];
static volatile int q_head, q_tail;
static int shift_down, ctrl_down, caps_lock, ext_prefix;

static const char map_normal[128] = {
    [0x01] = 27, [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
    [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9',
    [0x0B] = '0', [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
    [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
    [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
    [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
    [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l', [0x27] = ';',
    [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
    [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
    [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
    [0x37] = '*', [0x39] = ' ', [0x4A] = '-', [0x4E] = '+'
};

static const char map_shift[128] = {
    [0x01] = 27, [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$',
    [0x06] = '%', [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(',
    [0x0B] = ')', [0x0C] = '_', [0x0D] = '+', [0x0E] = '\b', [0x0F] = '\t',
    [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
    [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
    [0x1A] = '{', [0x1B] = '}', [0x1C] = '\n',
    [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
    [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L', [0x27] = ':',
    [0x28] = '"', [0x29] = '~', [0x2B] = '|',
    [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
    [0x31] = 'N', [0x32] = 'M', [0x33] = '<', [0x34] = '>', [0x35] = '?',
    [0x37] = '*', [0x39] = ' ', [0x4A] = '-', [0x4E] = '+'
};

static void queue_push(int key) {
    int next = (q_head + 1) % QUEUE_SIZE;
    if (next == q_tail) return;
    queue[q_head] = key;
    q_head = next;
}

void kbd_init(void) {
    q_head = q_tail = 0;
    shift_down = ctrl_down = caps_lock = ext_prefix = 0;
    while (inb(KBD_STAT) & 1) (void)inb(KBD_DATA);
}

void kbd_irq(void) {
    uint8_t status = inb(KBD_STAT);
    if (!(status & 0x01)) return;
    if (status & 0x20) { (void)inb(KBD_DATA); return; }
    uint8_t sc = inb(KBD_DATA);
    if (sc == 0xE0) { ext_prefix = 1; return; }
    if (ext_prefix) {
        ext_prefix = 0;
        if (sc == 0x9D) { ctrl_down = 0; return; }
        if (sc & 0x80) return;
        switch (sc) {
        case 0x48: queue_push(KEY_UP); break;
        case 0x50: queue_push(KEY_DOWN); break;
        case 0x4B: queue_push(KEY_LEFT); break;
        case 0x4D: queue_push(KEY_RIGHT); break;
        case 0x53: queue_push(KEY_DELETE); break;
        case 0x47: queue_push(KEY_HOME); break;
        case 0x4F: queue_push(KEY_END); break;
        case 0x49: queue_push(KEY_PGUP); break;
        case 0x51: queue_push(KEY_PGDN); break;
        case 0x1D: ctrl_down = 1; break;
        default: break;
        }
        return;
    }

    uint8_t base = sc & 0x7F;
    if (base == 0x2A || base == 0x36) { shift_down = !(sc & 0x80); return; }
    if (base == 0x1D) { ctrl_down = !(sc & 0x80); return; }
    if (base == 0x3A) { if (!(sc & 0x80)) caps_lock = !caps_lock; return; }
    if (sc & 0x80) return;


    if (sc >= 0x3B && sc <= 0x44) { queue_push(KEY_F1 + (sc - 0x3B)); return; }
    if (sc == 0x57) { queue_push(KEY_F11); return; }
    if (sc == 0x58) { queue_push(KEY_F12); return; }

    char c = shift_down ? map_shift[sc] : map_normal[sc];
    if (caps_lock && is_alpha((uint8_t)c) && !ctrl_down) {
        c = shift_down ? (char)to_lower((uint8_t)c) : (char)to_upper((uint8_t)c);
    }
    if (ctrl_down && is_alpha((uint8_t)c)) c = (char)(to_lower((uint8_t)c) - 'a' + 1);
    if (c) queue_push((uint8_t)c);
}

int kbd_tryget(void) {
    uint64_t f = irq_save();
    int key = -1;
    if (q_head != q_tail) {
        key = queue[q_tail];
        q_tail = (q_tail + 1) % QUEUE_SIZE;
    }
    irq_restore(f);
    return key;
}

int kbd_getkey(void) {
    for (;;) {
        int k = kbd_tryget();
        if (k >= 0) return k;
        if (current_task >= 0) tasks[current_task].waiting = 1;
        __asm__ volatile("sti; hlt" ::: "memory");
        if (current_task >= 0) tasks[current_task].waiting = 0;
        sched_yield();
    }
}

void kbd_flush(void) {
    uint64_t f = irq_save();
    q_head = q_tail = 0;
    irq_restore(f);
}
