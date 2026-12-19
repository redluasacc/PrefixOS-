#include "kernel.h"
#include "io.h"
#include "rtl8139.h"

#define RTL_VENDOR 0x10EC
#define RTL_DEVICE 0x8139

#define REG_MAC0    0x00
#define REG_TSD0    0x10
#define REG_TSAD0   0x20
#define REG_RBSTART 0x30
#define REG_CMD     0x37
#define REG_CAPR    0x38
#define REG_CBR     0x3A
#define REG_IMR     0x3C
#define REG_ISR     0x3E
#define REG_TCR     0x40
#define REG_RCR     0x44

#define RX_RING_SIZE 8192
#define RX_BUF_ALLOC (RX_RING_SIZE + 16 + 1600)

static int io_base;
static int present;
static uint8_t mac[6];
static uint32_t tx_cur;
static uint32_t rx_off;
static uint32_t tx_pkts, rx_pkts, tx_bytes, rx_bytes;

static uint8_t rx_buffer[RX_BUF_ALLOC] __attribute__((aligned(4096)));
static uint8_t tx_buffers[4][2048] __attribute__((aligned(16)));

static uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off) {
    uint32_t addr = 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                    ((uint32_t)func << 8) | (off & 0xFC);
    outl(0xCF8, addr);
    return inl(0xCFC);
}

static void pci_write32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t off, uint32_t val) {
    uint32_t addr = 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
                    ((uint32_t)func << 8) | (off & 0xFC);
    outl(0xCF8, addr);
    outl(0xCFC, val);
}

int rtl_init(void) {
    present = 0;
    io_base = 0;
    uint8_t b = 0, d = 0, f = 0;
    int found = 0;
    for (int bus = 0; bus < 4 && !found; bus++) {
        for (int dev = 0; dev < 32 && !found; dev++) {
            for (int fn = 0; fn < 8 && !found; fn++) {
                uint32_t id = pci_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x00);
                if ((id & 0xFFFF) == 0xFFFF) { if (fn == 0) break; continue; }
                if ((id & 0xFFFF) == RTL_VENDOR && ((id >> 16) & 0xFFFF) == RTL_DEVICE) {
                    b = (uint8_t)bus; d = (uint8_t)dev; f = (uint8_t)fn; found = 1;
                }
            }
        }
    }
    if (!found) return -1;

    uint32_t bar0 = pci_read32(b, d, f, 0x10);
    if (!(bar0 & 1)) return -1;
    io_base = (int)(bar0 & ~3u);
    if (io_base == 0) return -1;

    uint32_t cmd = pci_read32(b, d, f, 0x04);
    pci_write32(b, d, f, 0x04, cmd | 0x05);

    for (int i = 0; i < 6; i++) mac[i] = inb((uint16_t)(io_base + REG_MAC0 + i));

    outb((uint16_t)(io_base + REG_CMD), 0x10);
    for (int i = 0; i < 100000; i++) {
        if (!(inb((uint16_t)(io_base + REG_CMD)) & 0x10)) break;
    }
    for (int i = 0; i < 4; i++) outl((uint16_t)(io_base + REG_TSD0 + i * 4), 0);

    memset(rx_buffer, 0, sizeof(rx_buffer));
    outl((uint16_t)(io_base + REG_RBSTART), (uint32_t)(uintptr_t)rx_buffer);
    outw((uint16_t)(io_base + REG_IMR), 0);
    outw((uint16_t)(io_base + REG_ISR), 0xFFFF);
    outl((uint16_t)(io_base + REG_RCR), 0x0000008F);
    outl((uint16_t)(io_base + REG_TCR), 0x03000000);
    outb((uint16_t)(io_base + REG_CMD), 0x0C);

    tx_cur = 0;
    rx_off = 0;
    tx_pkts = rx_pkts = tx_bytes = rx_bytes = 0;
    present = 1;
    (void)inb((uint16_t)(io_base + REG_CMD));
    return 0;
}

int rtl_present(void) { return present; }
const uint8_t *rtl_mac(void) { return mac; }

int rtl_send(const void *data, int len) {
    if (!present || len <= 0 || len > 1792) return -1;
    uint32_t i = tx_cur;
    uint32_t status = 0;

    int send_len = len < 60 ? 60 : len;
    memset(tx_buffers[i], 0, (size_t)send_len);
    memcpy(tx_buffers[i], data, (size_t)len);
    outl((uint16_t)(io_base + REG_TSAD0 + i * 4), (uint32_t)(uintptr_t)tx_buffers[i]);
    outl((uint16_t)(io_base + REG_TSD0 + i * 4), (uint32_t)send_len);
    for (int t = 0; t < 500000; t++) {
        status = inl((uint16_t)(io_base + REG_TSD0 + i * 4));
        if (status & 0x2000) break;
    }
    if (!(status & 0x2000)) return -1;
    tx_cur = (tx_cur + 1) & 3;
    tx_pkts++;
    tx_bytes += (uint32_t)send_len;
    return (status & 0x8000) ? 0 : -1;
}

static uint8_t rx_byte(uint32_t off) {
    return rx_buffer[off % RX_RING_SIZE];
}

int rtl_recv(void *buf, int maxlen) {
    if (!present) return -1;
    uint16_t status = (uint16_t)(rx_byte(rx_off) | (rx_byte(rx_off + 1) << 8));
    uint16_t len = (uint16_t)(rx_byte(rx_off + 2) | (rx_byte(rx_off + 3) << 8));
    if (!(status & 0x0001) || len < 18 || len > 1800) return -1;

    int pkt_len = len - 4;
    if (pkt_len > maxlen) pkt_len = maxlen;
    for (int i = 0; i < pkt_len; i++) ((uint8_t *)buf)[i] = rx_byte(rx_off + 4 + (uint32_t)i);


    for (uint32_t i = 0; i < 4; i++) rx_buffer[(rx_off + i) % RX_RING_SIZE] = 0;
    uint32_t adv = ((uint32_t)len + 4 + 3) & ~3u;
    rx_off = (rx_off + adv) % RX_RING_SIZE;
    outw((uint16_t)(io_base + REG_CAPR), (uint16_t)(rx_off - 16));
    rx_pkts++;
    rx_bytes += (uint32_t)pkt_len;
    return pkt_len;
}

void rtl_stats(uint32_t *tx_pkts_out, uint32_t *rx_pkts_out, uint32_t *tx_bytes_out, uint32_t *rx_bytes_out) {
    if (tx_pkts_out) *tx_pkts_out = tx_pkts;
    if (rx_pkts_out) *rx_pkts_out = rx_pkts;
    if (tx_bytes_out) *tx_bytes_out = tx_bytes;
    if (rx_bytes_out) *rx_bytes_out = rx_bytes;
}
