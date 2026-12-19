#ifndef PREFIX_RTL8139_H
#define PREFIX_RTL8139_H

#include <stdint.h>

int  rtl_init(void);
int  rtl_present(void);
const uint8_t *rtl_mac(void);
int  rtl_send(const void *data, int len);
int  rtl_recv(void *buf, int maxlen);
void rtl_stats(uint32_t *tx_pkts, uint32_t *rx_pkts, uint32_t *tx_bytes, uint32_t *rx_bytes);

#endif
