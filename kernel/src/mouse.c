#include "kernel.h"
#include "io.h"

#define MOUSE_DATA 0x60
#define MOUSE_STAT 0x64
#define MOUSE_CMD  0x64

static volatile int mouse_ready;
static volatile int8_t mx, my;
static volatile uint8_t mbuttons;
static volatile int packet_phase;
static volatile uint8_t packet[4];
static volatile int mouse_has_wheel;
static volatile int mouse_wheel_acc;

static int mouse_wait_input(void) {
    for (int i = 0; i < 100000; i++) {
        if (!(inb(MOUSE_STAT) & 0x02)) return 1;
    }
    return 0;
}

static int mouse_wait_output(void) {
    for (int i = 0; i < 100000; i++) {
        if (inb(MOUSE_STAT) & 0x01) return 1;
    }
    return 0;
}

static void mouse_write(uint8_t v) {
    if (!mouse_wait_input()) return;
    outb(MOUSE_CMD, 0xD4);
    if (!mouse_wait_input()) return;
    outb(MOUSE_DATA, v);
    if (mouse_wait_output()) (void)inb(MOUSE_DATA);
}

void mouse_init(void) {
    mouse_ready = 0;
    packet_phase = 0;
    mbuttons = 0;
    mx = my = 0;


    if (!mouse_wait_input()) return;
    outb(MOUSE_CMD, 0xA8);


    if (!mouse_wait_input()) return;
    outb(MOUSE_CMD, 0x20);
    if (!mouse_wait_output()) return;
    uint8_t cfg = inb(MOUSE_DATA);
    cfg |= 0x03;
    cfg &= (uint8_t)~(0x10 | 0x20);
    if (!mouse_wait_input()) return;
    outb(MOUSE_CMD, 0x60);
    if (!mouse_wait_input()) return;
    outb(MOUSE_DATA, cfg);


    if (mouse_wait_input()) {
        outb(MOUSE_CMD, 0xD4);
        if (mouse_wait_input()) {
            outb(MOUSE_DATA, 0xFF);
            if (mouse_wait_output()) (void)inb(MOUSE_DATA);
            if (mouse_wait_output()) (void)inb(MOUSE_DATA);
        }
    }


    mouse_write(0xF3); mouse_write(200);
    mouse_write(0xF3); mouse_write(100);
    mouse_write(0xF3); mouse_write(80);
    if (mouse_wait_input()) {
        outb(MOUSE_CMD, 0xD4);
        if (mouse_wait_input()) {
            outb(MOUSE_DATA, 0xF2);
            uint8_t b0 = 0, b1 = 0, b2 = 0, b3 = 0;
            if (mouse_wait_output()) b0 = inb(MOUSE_DATA);
            if (mouse_wait_output()) b1 = inb(MOUSE_DATA);
            if (mouse_wait_output()) b2 = inb(MOUSE_DATA);
            if (mouse_wait_output()) b3 = inb(MOUSE_DATA);
            if ((b0 != 0xFA && (b0 == 3 || b0 == 4)) ||
                (b1 != 0xFA && (b1 == 3 || b1 == 4)) ||
                (b2 != 0xFA && (b2 == 3 || b2 == 4)) ||
                (b3 != 0xFA && (b3 == 3 || b3 == 4)))
                mouse_has_wheel = 1;
        }
    }


    mouse_write(0xF4);

    for (int i = 0; i < 1000; i++) {
        if (!(inb(MOUSE_STAT) & 0x01)) break;
        (void)inb(MOUSE_DATA);
    }
    mouse_ready = 1;
}

void mouse_irq(void) {
    if (!mouse_ready) return;
    uint8_t status = inb(MOUSE_STAT);
    if (!(status & 0x01)) return;
    if (!(status & 0x20)) return;
    uint8_t b = inb(MOUSE_DATA);
    packet[packet_phase++] = b;
    int need = mouse_has_wheel ? 4 : 3;
    if (packet_phase >= need) {
        packet_phase = 0;

        if (packet[0] & 0x08) {
            mbuttons = packet[0] & 0x07;
            mx = (int8_t)packet[1];
            my = (int8_t)packet[2];
            if (mouse_has_wheel) mouse_wheel_acc += (int8_t)packet[3];
        }
    }
}

int mouse_get(int *x, int *y, uint8_t *buttons) {
    if (x) *x = mx;
    if (y) *y = my;
    if (buttons) *buttons = mbuttons;
    return mouse_ready;
}

int mouse_wheel_delta(void) {
    int d = mouse_wheel_acc;
    mouse_wheel_acc = 0;
    return d;
}
