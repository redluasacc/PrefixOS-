#include "kernel.h"
#include "rtl8139.h"



static uint32_t my_ip, netmask = 0xFFFFFF00u, gateway, dns_ip;
static int nic_ok;
static uint16_t ip_ident;
static uint32_t rnd_state = 0x13579BDFu;
static uint8_t my_mac[6];

static inline uint16_t htons(uint16_t v) { return (uint16_t)((v << 8) | (v >> 8)); }
static inline uint16_t ntohs(uint16_t v) { return htons(v); }
static inline uint32_t htonl(uint32_t v) {
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
           ((v & 0x00FF0000u) >> 8) | ((v & 0xFF000000u) >> 24);
}
static inline uint32_t ntohl(uint32_t v) { return htonl(v); }

static uint32_t rnd(void) {
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state;
}




#define INBOX_SIZE 32
#define FRAME_MAX  1600
static uint8_t inbox_data[INBOX_SIZE][FRAME_MAX];
static int inbox_len[INBOX_SIZE];
static int inbox_head, inbox_tail, inbox_count;

static void inbox_flush(void) { inbox_head = inbox_tail = inbox_count = 0; }

static void inbox_push(const uint8_t *pkt, int len) {
    if (len <= 0 || len > FRAME_MAX) return;
    if (inbox_count >= INBOX_SIZE) return;
    memcpy(inbox_data[inbox_head], pkt, (size_t)len);
    inbox_len[inbox_head] = len;
    inbox_head = (inbox_head + 1) % INBOX_SIZE;
    inbox_count++;
}

static int inbox_pop(uint8_t *out, int *len) {
    if (inbox_count == 0) return 0;
    int n = inbox_len[inbox_tail];
    memcpy(out, inbox_data[inbox_tail], (size_t)n);
    *len = n;
    inbox_tail = (inbox_tail + 1) % INBOX_SIZE;
    inbox_count--;
    return 1;
}




static uint16_t csum_be(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0;
    while (len > 1) {
        sum += ((uint32_t)p[0] << 8) | p[1];
        p += 2; len -= 2;
    }
    if (len) sum += (uint32_t)p[0] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}




#define ETH_TYPE_ARP  0x0806
#define ETH_TYPE_IPV4 0x0800
#define IP_PROTO_ICMP 1
#define IP_PROTO_TCP  6
#define IP_PROTO_UDP  17

typedef struct __attribute__((packed)) {
    uint8_t dst[6], src[6];
    uint16_t type;
} eth_hdr_t;

typedef struct __attribute__((packed)) {
    uint16_t htype, ptype;
    uint8_t hlen, plen;
    uint16_t op;
    uint8_t sha[6];
    uint32_t spa;
    uint8_t tha[6];
    uint32_t tpa;
} arp_hdr_t;

typedef struct __attribute__((packed)) {
    uint8_t ver_ihl, tos;
    uint16_t total_len, id, flags_frag;
    uint8_t ttl, proto;
    uint16_t checksum;
    uint32_t saddr, daddr;
} ip_hdr_t;

typedef struct __attribute__((packed)) {
    uint16_t sport, dport, len, checksum;
} udp_hdr_t;

typedef struct __attribute__((packed)) {
    uint16_t sport, dport;
    uint32_t seq, ack;
    uint8_t off_flags, flags;
    uint16_t window, checksum, urgent;
} tcp_hdr_t;

typedef struct __attribute__((packed)) {
    uint8_t type, code;
    uint16_t checksum, id, seq;
} icmp_hdr_t;

typedef struct {
    uint32_t ip;
    uint8_t mac[6];
    int valid;
} arp_entry_t;

static arp_entry_t arp_table[16];
static uint8_t tx_frame[FRAME_MAX];

static void mac_copy(uint8_t *dst, const uint8_t *src) { memcpy(dst, src, 6); }

static int eth_send(const uint8_t dst[6], uint16_t type, const void *payload, int len) {
    if (!nic_ok || len < 0 || len + 14 > FRAME_MAX) return -1;
    eth_hdr_t *e = (eth_hdr_t *)tx_frame;
    mac_copy(e->dst, dst);
    mac_copy(e->src, my_mac);
    e->type = htons(type);
    memcpy(tx_frame + 14, payload, (size_t)len);
    return rtl_send(tx_frame, len + 14);
}

static void arp_update(uint32_t ip, const uint8_t mac[6]) {
    if (ip == 0) return;
    int slot = -1;
    for (int i = 0; i < 16; i++) {
        if (arp_table[i].valid && arp_table[i].ip == ip) { slot = i; break; }
        if (slot < 0 && !arp_table[i].valid) slot = i;
    }
    if (slot < 0) slot = (int)(rnd() % 16);
    arp_table[slot].valid = 1;
    arp_table[slot].ip = ip;
    mac_copy(arp_table[slot].mac, mac);
}

static int arp_lookup(uint32_t ip, uint8_t mac[6]) {
    for (int i = 0; i < 16; i++) {
        if (arp_table[i].valid && arp_table[i].ip == ip) {
            mac_copy(mac, arp_table[i].mac);
            return 0;
        }
    }
    return -1;
}

static void arp_send(uint16_t op, const uint8_t dst_mac[6], uint32_t target_ip) {
    uint8_t pkt[sizeof(arp_hdr_t)];
    arp_hdr_t *a = (arp_hdr_t *)pkt;
    a->htype = htons(1);
    a->ptype = htons(0x0800);
    a->hlen = 6;
    a->plen = 4;
    a->op = htons(op);
    mac_copy(a->sha, my_mac);
    a->spa = htonl(my_ip);
    if (op == 1) memset(a->tha, 0, 6);
    else mac_copy(a->tha, dst_mac);
    a->tpa = htonl(target_ip);
    eth_send(dst_mac, ETH_TYPE_ARP, pkt, sizeof(pkt));
}

static void handle_arp(const uint8_t *pkt, int len) {
    if (len < (int)sizeof(arp_hdr_t)) return;
    const arp_hdr_t *a = (const arp_hdr_t *)pkt;
    if (ntohs(a->htype) != 1 || ntohs(a->ptype) != 0x0800 || a->hlen != 6 || a->plen != 4) return;
    uint32_t spa = ntohl(a->spa), tpa = ntohl(a->tpa);
    uint16_t op = ntohs(a->op);
    arp_update(spa, a->sha);
    if (op == 1 && my_ip && tpa == my_ip) {
        arp_send(2, a->sha, spa);
    }
}

static int arp_resolve(uint32_t ip, uint8_t mac[6]);




int parse_ipv4(const char *s, uint32_t *out) {
    if (!s) return -1;
    uint32_t parts[4];
    int n = 0;
    const char *p = s;
    while (n < 4) {
        if (!is_digit((uint8_t)*p)) return -1;
        uint32_t v = 0;
        int digits = 0;
        while (is_digit((uint8_t)*p)) {
            v = v * 10 + (uint32_t)(*p - '0');
            p++; digits++;
            if (v > 255 || digits > 3) return -1;
        }
        parts[n++] = v;
        if (n < 4) {
            if (*p != '.') return -1;
            p++;
        }
    }
    if (*p != 0) return -1;
    *out = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
    return 0;
}

void format_ipv4(uint32_t ip, char *out) {
    snprintf(out, 16, "%u.%u.%u.%u", (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

static const char *ip_str(uint32_t ip) {
    static char buf1[20], buf2[20];
    static int flip;
    char *b = flip ? buf2 : buf1;
    flip ^= 1;
    format_ipv4(ip, b);
    return b;
}

static int ip_send(uint32_t dst_ip, uint8_t proto, const void *payload, int len) {
    if (!nic_ok || len < 0 || len + 20 + 14 > FRAME_MAX) return -1;
    uint8_t dst_mac[6];
    if (dst_ip == 0xFFFFFFFFu) {
        memset(dst_mac, 0xFF, 6);
    } else {
        uint32_t hop = dst_ip;
        if (my_ip && ((dst_ip & netmask) != (my_ip & netmask))) hop = gateway;
        if (hop == 0) return -1;
        if (arp_resolve(hop, dst_mac) != 0) return -1;
    }
    static uint8_t pkt[FRAME_MAX];
    ip_hdr_t *ip = (ip_hdr_t *)pkt;
    ip->ver_ihl = 0x45;
    ip->tos = 0;
    ip->total_len = htons((uint16_t)(20 + len));
    ip->id = htons(++ip_ident);
    ip->flags_frag = htons(0x4000);
    ip->ttl = 64;
    ip->proto = proto;
    ip->checksum = 0;
    ip->saddr = htonl(my_ip);
    ip->daddr = htonl(dst_ip);
    ip->checksum = htons(csum_be(ip, 20));
    memcpy(pkt + 20, payload, (size_t)len);
    return eth_send(dst_mac, ETH_TYPE_IPV4, pkt, 20 + len);
}

static int arp_resolve(uint32_t ip, uint8_t mac[6]) {
    if (arp_lookup(ip, mac) == 0) return 0;
    static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    uint64_t deadline = timer_ticks() + TIMER_HZ;
    uint64_t next_req = timer_ticks();
    while (timer_ticks() < deadline) {
        if (timer_ticks() >= next_req) {
            arp_send(1, bcast, ip);
            next_req = timer_ticks() + TIMER_HZ / 2;
        }
        net_poll();
        if (arp_lookup(ip, mac) == 0) return 0;
    }
    return -1;
}

static void icmp_echo_reply(const ip_hdr_t *req_ip, const uint8_t *icmp, int icmp_len) {
    if (icmp_len < 8 || icmp_len > 1480) return;
    uint8_t reply[1480];
    memcpy(reply, icmp, (size_t)icmp_len);
    icmp_hdr_t *h = (icmp_hdr_t *)reply;
    h->type = 0;
    h->code = 0;
    h->checksum = 0;
    h->checksum = htons(csum_be(reply, (size_t)icmp_len));
    ip_send(ntohl(req_ip->saddr), IP_PROTO_ICMP, reply, icmp_len);
}

void net_poll(void) {
    if (!nic_ok) return;
    static uint8_t frame[FRAME_MAX];
    for (int budget = 0; budget < 32; budget++) {
        int n = rtl_recv(frame, FRAME_MAX);
        if (n < 14) break;
        eth_hdr_t *e = (eth_hdr_t *)frame;
        uint16_t type = ntohs(e->type);
        const uint8_t *payload = frame + 14;
        int plen = n - 14;
        if (type == ETH_TYPE_ARP) {
            handle_arp(payload, plen);
        } else if (type == ETH_TYPE_IPV4) {
            if (plen < 20) continue;
            const ip_hdr_t *ip = (const ip_hdr_t *)payload;
            int ihl = (ip->ver_ihl & 0x0F) * 4;
            if ((ip->ver_ihl >> 4) != 4 || ihl < 20 || plen < ihl) continue;
            int total = ntohs(ip->total_len);
            if (total < ihl || total > plen) continue;
            uint32_t src = ntohl(ip->saddr), dst = ntohl(ip->daddr);
            if (my_ip) {
                if (dst != my_ip && dst != 0xFFFFFFFFu) continue;
            } else {

                if (ip->proto != IP_PROTO_UDP || total < ihl + 8) continue;
                const udp_hdr_t *u = (const udp_hdr_t *)(payload + ihl);
                if (ntohs(u->dport) != 68) continue;
            }
            if (ip->proto == IP_PROTO_ICMP && my_ip && dst == my_ip && total >= ihl + 8) {
                const uint8_t *ic = payload + ihl;
                if (ic[0] == 8 && ic[1] == 0) {
                    icmp_echo_reply(ip, ic, total - ihl);
                    continue;
                }
            }
            if (dst == my_ip || dst == 0xFFFFFFFFu || !my_ip) inbox_push(payload, total);
        }
    }
}




static int udp_send(uint16_t sport, uint16_t dport, uint32_t dst_ip, const void *data, int len) {
    if (len < 0 || len + 8 + 20 > FRAME_MAX) return -1;
    static uint8_t pkt[FRAME_MAX];
    udp_hdr_t *u = (udp_hdr_t *)pkt;
    u->sport = htons(sport);
    u->dport = htons(dport);
    u->len = htons((uint16_t)(8 + len));
    u->checksum = 0;
    memcpy(pkt + 8, data, (size_t)len);
    return ip_send(dst_ip, IP_PROTO_UDP, pkt, 8 + len);
}

int net_dhcp(void) {
    if (!nic_ok) return -1;
    uint8_t msg[600];
    uint32_t xid = rnd();
    uint32_t offered_ip = 0, server_id = 0, mask = 0xFFFFFF00u, gw = 0, dns = 0;
    int got_offer = 0;

    for (int attempt = 0; attempt < 3 && !got_offer; attempt++) {
        memset(msg, 0, sizeof(msg));
        msg[0] = 1; msg[1] = 1; msg[2] = 6; msg[3] = 0;
        uint32_t nx = htonl(xid);
        memcpy(msg + 4, &nx, 4);
        msg[10] = 0x80; msg[11] = 0x00;
        memcpy(msg + 28, my_mac, 6);
        msg[236] = 99; msg[237] = 130; msg[238] = 83; msg[239] = 99;
        int o = 240;
        msg[o++] = 53; msg[o++] = 1; msg[o++] = 1;
        msg[o++] = 55; msg[o++] = 4; msg[o++] = 1; msg[o++] = 3; msg[o++] = 6; msg[o++] = 51;
        msg[o++] = 12; msg[o++] = 8; memcpy(msg + o, "prefixos", 8); o += 8;
        msg[o++] = 255;
        klog("LOG", "dhcp: sending DISCOVER (attempt %d/3)", attempt + 1);
        udp_send(68, 67, 0xFFFFFFFFu, msg, o);

        uint64_t deadline = timer_ticks() + TIMER_HZ * 3 / 2;
        while (timer_ticks() < deadline && !got_offer) {
            net_poll();
            static uint8_t pkt[FRAME_MAX];
            int plen;
            while (inbox_pop(pkt, &plen)) {
                ip_hdr_t *ip = (ip_hdr_t *)pkt;
                int ihl = (ip->ver_ihl & 15) * 4;
                if (ip->proto != IP_PROTO_UDP || plen < ihl + 8 + 240) continue;
                udp_hdr_t *u = (udp_hdr_t *)(pkt + ihl);
                if (ntohs(u->dport) != 68) continue;
                uint8_t *b = pkt + ihl + 8;
                int blen = plen - ihl - 8;
                uint32_t rxid;
                memcpy(&rxid, b + 4, 4);
                if (b[0] != 2 || ntohl(rxid) != xid) continue;
                if (memcmp(b + 28, my_mac, 6) != 0) continue;
                if (b[236] != 99 || b[237] != 130 || b[238] != 83 || b[239] != 99) continue;
                uint32_t yi;
                memcpy(&yi, b + 16, 4);
                offered_ip = ntohl(yi);
                int p = 240, mtype = 0;
                mask = 0xFFFFFF00u; gw = 0; dns = 0; server_id = 0;
                while (p < blen) {
                    uint8_t opt = b[p++];
                    if (opt == 0) continue;
                    if (opt == 255) break;
                    if (p >= blen) break;
                    uint8_t l = b[p++];
                    if (p + l > blen) break;
                    if (opt == 53 && l >= 1) mtype = b[p];
                    else if (opt == 1 && l == 4) { uint32_t v; memcpy(&v, b + p, 4); mask = ntohl(v); }
                    else if (opt == 3 && l >= 4) { uint32_t v; memcpy(&v, b + p, 4); gw = ntohl(v); }
                    else if (opt == 6 && l >= 4) { uint32_t v; memcpy(&v, b + p, 4); dns = ntohl(v); }
                    else if (opt == 54 && l == 4) { uint32_t v; memcpy(&v, b + p, 4); server_id = ntohl(v); }
                    p += l;
                }
                if (mtype == 2 && offered_ip) got_offer = 1;
            }
        }
    }
    if (!got_offer) {
        klog("WARN", "dhcp: no OFFER received after 3 attempts");
        return -1;
    }
    if (!server_id) server_id = gateway ? gateway : 0;
    if (!server_id) { server_id = (offered_ip & mask) | 1; }
    char offer_s[20], srv_s[20];
    format_ipv4(offered_ip, offer_s);
    format_ipv4(server_id, srv_s);
    klog("LOG", "dhcp: OFFER %s from server %s", offer_s, srv_s);

    int got_ack = 0;
    for (int attempt = 0; attempt < 3 && !got_ack; attempt++) {
        memset(msg, 0, sizeof(msg));
        msg[0] = 1; msg[1] = 1; msg[2] = 6; msg[3] = 0;
        uint32_t nx = htonl(xid);
        memcpy(msg + 4, &nx, 4);
        msg[10] = 0x80; msg[11] = 0x00;
        memcpy(msg + 28, my_mac, 6);
        msg[236] = 99; msg[237] = 130; msg[238] = 83; msg[239] = 99;
        int o = 240;
        msg[o++] = 53; msg[o++] = 1; msg[o++] = 3;
        msg[o++] = 50; msg[o++] = 4;
        uint32_t nip = htonl(offered_ip); memcpy(msg + o, &nip, 4); o += 4;
        msg[o++] = 54; msg[o++] = 4;
        uint32_t nsid = htonl(server_id); memcpy(msg + o, &nsid, 4); o += 4;
        msg[o++] = 55; msg[o++] = 3; msg[o++] = 1; msg[o++] = 3; msg[o++] = 6;
        msg[o++] = 255;
        klog("LOG", "dhcp: sending REQUEST for %s (attempt %d/3)", ip_str(offered_ip), attempt + 1);
        udp_send(68, 67, 0xFFFFFFFFu, msg, o);

        uint64_t deadline = timer_ticks() + TIMER_HZ * 3 / 2;
        while (timer_ticks() < deadline && !got_ack) {
            net_poll();
            static uint8_t pkt[FRAME_MAX];
            int plen;
            while (inbox_pop(pkt, &plen)) {
                ip_hdr_t *ip = (ip_hdr_t *)pkt;
                int ihl = (ip->ver_ihl & 15) * 4;
                if (ip->proto != IP_PROTO_UDP || plen < ihl + 8 + 240) continue;
                udp_hdr_t *u = (udp_hdr_t *)(pkt + ihl);
                if (ntohs(u->dport) != 68) continue;
                uint8_t *b = pkt + ihl + 8;
                int blen = plen - ihl - 8;
                uint32_t rxid; memcpy(&rxid, b + 4, 4);
                if (b[0] != 2 || ntohl(rxid) != xid) continue;
                if (memcmp(b + 28, my_mac, 6) != 0) continue;
                if (b[236] != 99 || b[237] != 130 || b[238] != 83 || b[239] != 99) continue;
                int p = 240, mtype = 0;
                uint32_t ack_mask = mask, ack_gw = gw, ack_dns = dns;
                while (p < blen) {
                    uint8_t opt = b[p++];
                    if (opt == 0) continue;
                    if (255 == opt) break;
                    if (p >= blen) break;
                    uint8_t l = b[p++];
                    if (p + l > blen) break;
                    if (opt == 53 && l >= 1) mtype = b[p];
                    else if (opt == 1 && l == 4) { uint32_t v; memcpy(&v, b + p, 4); ack_mask = ntohl(v); }
                    else if (opt == 3 && l >= 4) { uint32_t v; memcpy(&v, b + p, 4); ack_gw = ntohl(v); }
                    else if (opt == 6 && l >= 4) { uint32_t v; memcpy(&v, b + p, 4); ack_dns = ntohl(v); }
                    p += l;
                }
                if (mtype == 5) {
                    my_ip = offered_ip;
                    netmask = ack_mask;
                    gateway = ack_gw;
                    dns_ip = ack_dns ? ack_dns : ack_gw;
                    got_ack = 1;
                }
            }
        }
    }
    if (!got_ack) {
        klog("WARN", "dhcp: no ACK received after 3 attempts");
        return -1;
    }
    char lease_s[20], gw_s[20], dns_s[20];
    format_ipv4(my_ip, lease_s);
    format_ipv4(gateway, gw_s);
    format_ipv4(dns_ip, dns_s);
    klog("OK", "dhcp: lease %s gw %s dns %s", lease_s, gw_s, dns_s);
    inbox_flush();
    return 0;
}

static int dns_skip_name(const uint8_t *buf, int len, int pos) {
    int guard = 0;
    while (pos < len && guard++ < 128) {
        uint8_t c = buf[pos];
        if (c == 0) return pos + 1;
        if ((c & 0xC0) == 0xC0) return pos + 2;
        pos += 1 + c;
    }
    return -1;
}

int net_dns_lookup(const char *name, uint32_t *ip_out) {
    if (!nic_ok || !my_ip || !dns_ip) return -1;
    if (!name || !*name) return -1;
    size_t nlen = strlen(name);
    if (nlen > 200) return -1;
    uint16_t txid = (uint16_t)(rnd() & 0xFFFF);
    static uint8_t q[512];
    memset(q, 0, sizeof(q));
    q[0] = (uint8_t)(txid >> 8); q[1] = (uint8_t)txid;
    q[2] = 0x01; q[3] = 0x00;
    q[4] = 0; q[5] = 1;
    int pos = 12;
    const char *p = name;
    while (*p) {
        const char *dot = strchr(p, '.');
        int l = dot ? (int)(dot - p) : (int)strlen(p);
        if (l <= 0 || l > 63 || pos + 1 + l + 5 >= (int)sizeof(q)) return -1;
        q[pos++] = (uint8_t)l;
        memcpy(q + pos, p, (size_t)l);
        pos += l;
        if (!dot) break;
        p = dot + 1;
    }
    q[pos++] = 0;
    q[pos++] = 0; q[pos++] = 1;
    q[pos++] = 0; q[pos++] = 1;
    uint16_t sport = (uint16_t)(53000 + (rnd() % 10000));

    for (int attempt = 0; attempt < 3; attempt++) {
        udp_send(sport, 53, dns_ip, q, pos);
        uint64_t deadline = timer_ticks() + TIMER_HZ * 2;
        while (timer_ticks() < deadline) {
            net_poll();
            static uint8_t pkt[FRAME_MAX];
            int plen;
            while (inbox_pop(pkt, &plen)) {
                ip_hdr_t *ip = (ip_hdr_t *)pkt;
                int ihl = (ip->ver_ihl & 15) * 4;
                if (ip->proto != IP_PROTO_UDP || plen < ihl + 8 + 12) continue;
                if (ntohl(ip->saddr) != dns_ip) continue;
                udp_hdr_t *u = (udp_hdr_t *)(pkt + ihl);
                if (ntohs(u->sport) != 53 || ntohs(u->dport) != sport) continue;
                uint8_t *d = pkt + ihl + 8;
                int dlen = plen - ihl - 8;
                if (dlen < 12) continue;
                if ((uint16_t)((d[0] << 8) | d[1]) != txid) continue;
                if (!(d[2] & 0x80)) continue;
                int rcode = d[3] & 0x0F;
                if (rcode != 0) return -1;
                int qd = (d[4] << 8) | d[5];
                int an = (d[6] << 8) | d[7];
                int p2 = 12;
                for (int i = 0; i < qd; i++) {
                    p2 = dns_skip_name(d, dlen, p2);
                    if (p2 < 0 || p2 + 4 > dlen) break;
                    p2 += 4;
                }
                for (int i = 0; i < an && p2 >= 0; i++) {
                    p2 = dns_skip_name(d, dlen, p2);
                    if (p2 < 0 || p2 + 10 > dlen) break;
                    int type = (d[p2] << 8) | d[p2 + 1];
                    int cls = (d[p2 + 2] << 8) | d[p2 + 3];
                    int rdlen = (d[p2 + 8] << 8) | d[p2 + 9];
                    p2 += 10;
                    if (p2 + rdlen > dlen) break;
                    if (type == 1 && cls == 1 && rdlen == 4) {
                        *ip_out = ((uint32_t)d[p2] << 24) | ((uint32_t)d[p2 + 1] << 16) |
                                  ((uint32_t)d[p2 + 2] << 8) | d[p2 + 3];
                        return 0;
                    }
                    p2 += rdlen;
                }
                return -1;
            }
        }
    }
    return -1;
}

int net_resolve(const char *host, uint32_t *ip_out) {
    if (parse_ipv4(host, ip_out) == 0) return 0;
    return net_dns_lookup(host, ip_out);
}

int net_ping(const char *host, int count, void (*line)(const char *)) {
    if (!nic_ok || !my_ip) {
        if (line) line("ping: network is not configured (run 'dhcp' or 'ip set')");
        return -1;
    }
    uint32_t dst;
    if (net_resolve(host, &dst) != 0) {
        if (line) { char b[160]; snprintf(b, sizeof(b), "ping: cannot resolve %s", host); line(b); }
        return -1;
    }
    if (count < 1) count = 1;
    if (count > 20) count = 20;
    uint16_t id = (uint16_t)(0x5000 + (rnd() & 0x0FFF));
    int received = 0;
    uint64_t rtt_sum = 0;
    if (line) { char b[160]; snprintf(b, sizeof(b), "PING %s (%s): 32 data bytes", host, ip_str(dst)); line(b); }

    for (int seq = 1; seq <= count; seq++) {
        uint8_t msg[40];
        icmp_hdr_t *h = (icmp_hdr_t *)msg;
        h->type = 8; h->code = 0; h->checksum = 0;
        h->id = htons(id); h->seq = htons((uint16_t)seq);
        for (int i = 0; i < 32; i++) msg[8 + i] = (uint8_t)(i + seq);
        h->checksum = htons(csum_be(msg, sizeof(msg)));
        uint64_t sent_at = timer_ticks();
        ip_send(dst, IP_PROTO_ICMP, msg, sizeof(msg));
        uint64_t deadline = sent_at + TIMER_HZ * 2;
        int got = 0;
        int ttl = 0;
        while (timer_ticks() < deadline && !got) {
            net_poll();
            static uint8_t pkt[FRAME_MAX];
            int plen;
            while (inbox_pop(pkt, &plen)) {
                ip_hdr_t *ip = (ip_hdr_t *)pkt;
                int ihl = (ip->ver_ihl & 15) * 4;
                if (ip->proto != IP_PROTO_ICMP || ntohl(ip->saddr) != dst) continue;
                if (plen < ihl + 8) continue;
                icmp_hdr_t *r = (icmp_hdr_t *)(pkt + ihl);
                if (r->type == 0 && ntohs(r->id) == id && ntohs(r->seq) == (uint16_t)seq) {
                    got = 1; ttl = ip->ttl;
                    break;
                }
            }
        }
        if (got) {
            uint64_t rtt_ms = (timer_ticks() - sent_at) * (1000 / TIMER_HZ);
            received++; rtt_sum += rtt_ms;
            if (line) {
                char b[180];
                snprintf(b, sizeof(b), "40 bytes from %s: icmp_seq=%d ttl=%d time=%u ms",
                         ip_str(dst), seq, ttl, (unsigned)rtt_ms);
                line(b);
            }
        } else if (line) {
            char b[180];
            snprintf(b, sizeof(b), "Request timeout for icmp_seq %d", seq);
            line(b);
        }
    }
    if (line) {
        char b[180];
        snprintf(b, sizeof(b), "--- %s ping statistics --- %d transmitted, %d received, %u%% packet loss",
                 host, count, received, (unsigned)((count - received) * 100 / count));
        line(b);
        if (received) snprintf(b, sizeof(b), "avg rtt %u ms", (unsigned)(rtt_sum / (uint64_t)received)), line(b);
    }
    return received;
}




enum { TCP_CLOSED = 0, TCP_SYN_SENT, TCP_ESTABLISHED, TCP_CLOSE_WAIT };
static int tcp_state = TCP_CLOSED;
static uint32_t tcp_remote_ip;
static uint16_t tcp_remote_port, tcp_local_port;
static uint32_t tcp_snd_nxt, tcp_rcv_nxt;
static uint16_t tcp_boot_port;

static int tcp_send_segment(uint8_t flags, uint32_t seq, uint32_t ack, const void *data, int len, int with_mss) {
    if (len < 0 || len > 1460) return -1;
    static uint8_t seg[20 + 4 + 1460];
    static uint8_t cbuf[12 + 20 + 4 + 1460];
    tcp_hdr_t *t = (tcp_hdr_t *)seg;
    int hlen = with_mss ? 24 : 20;
    t->sport = htons(tcp_local_port);
    t->dport = htons(tcp_remote_port);
    t->seq = htonl(seq);
    t->ack = htonl(ack);
    t->off_flags = (uint8_t)((hlen / 4) << 4);
    t->flags = flags;
    t->window = htons(8192);
    t->checksum = 0;
    t->urgent = 0;
    if (with_mss) {
        seg[20] = 2; seg[21] = 4; seg[22] = 0x05; seg[23] = 0xB4;
    }
    if (len) memcpy(seg + hlen, data, (size_t)len);
    int tlen = hlen + len;

    uint32_t sip = htonl(my_ip), dip = htonl(tcp_remote_ip);
    memcpy(cbuf, &sip, 4);
    memcpy(cbuf + 4, &dip, 4);
    cbuf[8] = 0; cbuf[9] = IP_PROTO_TCP;
    cbuf[10] = (uint8_t)(tlen >> 8); cbuf[11] = (uint8_t)tlen;
    memcpy(cbuf + 12, seg, (size_t)tlen);
    t->checksum = htons(csum_be(cbuf, (size_t)(12 + tlen)));
    return ip_send(tcp_remote_ip, IP_PROTO_TCP, seg, tlen);
}

int net_tcp_connect(uint32_t ip, uint16_t port, int timeout_ms) {
    if (!nic_ok || !my_ip) return -1;
    if (tcp_boot_port == 0) tcp_boot_port = (uint16_t)(40000 + (rnd() % 10000));
    tcp_local_port = ++tcp_boot_port;
    if (tcp_local_port < 30000) tcp_local_port = 40000;
    tcp_remote_ip = ip;
    tcp_remote_port = port;
    uint32_t iss = rnd();
    tcp_snd_nxt = iss;
    tcp_rcv_nxt = 0;
    tcp_state = TCP_SYN_SENT;
    inbox_flush();

    uint64_t start = timer_ticks();
    uint64_t deadline = start + (uint64_t)timeout_ms * TIMER_HZ / 1000 + 1;
    uint64_t next_tx = start;
    while (timer_ticks() < deadline) {
        if (timer_ticks() >= next_tx) {
            tcp_send_segment(0x02, iss, 0, NULL, 0, 1);
            next_tx = timer_ticks() + TIMER_HZ;
        }
        net_poll();
        static uint8_t pkt[FRAME_MAX];
        int plen;
        while (inbox_pop(pkt, &plen)) {
            ip_hdr_t *ip4 = (ip_hdr_t *)pkt;
            int ihl = (ip4->ver_ihl & 15) * 4;
            if (ip4->proto != IP_PROTO_TCP || ntohl(ip4->saddr) != tcp_remote_ip) continue;
            if (plen < ihl + 20) continue;
            tcp_hdr_t *t = (tcp_hdr_t *)(pkt + ihl);
            if (ntohs(t->dport) != tcp_local_port || ntohs(t->sport) != tcp_remote_port) continue;
            uint32_t seq = ntohl(t->seq), ack = ntohl(t->ack);
            if (t->flags & 0x04) { tcp_state = TCP_CLOSED; return -1; }
            if ((t->flags & 0x12) == 0x12 && ack == iss + 1) {
                tcp_snd_nxt = iss + 1;
                tcp_rcv_nxt = seq + 1;
                tcp_state = TCP_ESTABLISHED;
                tcp_send_segment(0x10, tcp_snd_nxt, tcp_rcv_nxt, NULL, 0, 0);
                return 0;
            }
        }
    }
    tcp_state = TCP_CLOSED;
    return -1;
}

int net_tcp_send(const void *data, int len) {
    if (tcp_state != TCP_ESTABLISHED) return -1;
    const uint8_t *p = (const uint8_t *)data;
    int sent = 0;
    while (sent < len) {
        int chunk = len - sent;
        if (chunk > 1460) chunk = 1460;
        if (tcp_send_segment(0x18, tcp_snd_nxt, tcp_rcv_nxt, p + sent, chunk, 0) != 0) return -1;
        tcp_snd_nxt += (uint32_t)chunk;
        sent += chunk;
    }
    return sent;
}

int net_tcp_recv(void *buf, int max, int timeout_ms) {
    if (tcp_state != TCP_ESTABLISHED && tcp_state != TCP_CLOSE_WAIT) return max == 0 ? 0 : -1;
    if (max <= 0) return 0;
    uint64_t deadline = timer_ticks() + (uint64_t)timeout_ms * TIMER_HZ / 1000 + 1;
    static uint8_t pkt[FRAME_MAX];
    for (;;) {
        net_poll();
        int plen;
        while (inbox_pop(pkt, &plen)) {
            ip_hdr_t *ip4 = (ip_hdr_t *)pkt;
            int ihl = (ip4->ver_ihl & 15) * 4;
            if (ip4->proto != IP_PROTO_TCP || ntohl(ip4->saddr) != tcp_remote_ip) continue;
            if (plen < ihl + 20) continue;
            tcp_hdr_t *t = (tcp_hdr_t *)(pkt + ihl);
            if (ntohs(t->dport) != tcp_local_port || ntohs(t->sport) != tcp_remote_port) continue;
            if (t->flags & 0x04) { tcp_state = TCP_CLOSED; return -1; }
            int thl = (t->off_flags >> 4) * 4;
            if (thl < 20 || plen < ihl + thl) continue;
            uint32_t seq = ntohl(t->seq);
            uint8_t *data = pkt + ihl + thl;
            int dlen = plen - ihl - thl;
            int has_fin = (t->flags & 0x01) != 0;

            if (t->flags & 0x02) {
                tcp_rcv_nxt = seq + 1;
                tcp_send_segment(0x10, tcp_snd_nxt, tcp_rcv_nxt, NULL, 0, 0);
                continue;
            }
            if (seq == tcp_rcv_nxt) {
                int n = 0;
                if (dlen > 0) {
                    n = dlen < max ? dlen : max;
                    memcpy(buf, data, (size_t)n);
                    tcp_rcv_nxt += (uint32_t)n;
                }
                if (has_fin && n == dlen) {
                    tcp_rcv_nxt++;
                    tcp_state = TCP_CLOSE_WAIT;
                }
                tcp_send_segment(0x10, tcp_snd_nxt, tcp_rcv_nxt, NULL, 0, 0);
                if (n > 0) return n;
                if (has_fin) return 0;
                continue;
            }
            if (seq < tcp_rcv_nxt) {
                tcp_send_segment(0x10, tcp_snd_nxt, tcp_rcv_nxt, NULL, 0, 0);
                continue;
            }

            tcp_send_segment(0x10, tcp_snd_nxt, tcp_rcv_nxt, NULL, 0, 0);
        }
        if (timer_ticks() >= deadline) return 0;
    }
}

void net_tcp_close(void) {
    if (tcp_state == TCP_ESTABLISHED || tcp_state == TCP_CLOSE_WAIT) {
        tcp_send_segment(0x11, tcp_snd_nxt, tcp_rcv_nxt, NULL, 0, 0);
        tcp_snd_nxt++;
    }
    tcp_state = TCP_CLOSED;
}




#define HTTP_MAX_BODY 65536

static int parse_http_url(const char *url, char *host, size_t hostsz, uint16_t *port,
                          char *path, size_t pathsz) {
    if (strncmp(url, "http://", 7) != 0) return -1;
    const char *p = url + 7;
    const char *slash = strchr(p, '/');
    const char *hend = slash ? slash : p + strlen(p);
    const char *colon = NULL;
    for (const char *q = p; q < hend; q++) if (*q == ':') colon = q;
    size_t hlen = (size_t)((colon ? colon : hend) - p);
    if (hlen == 0 || hlen >= hostsz) return -1;
    memcpy(host, p, hlen); host[hlen] = 0;
    *port = 80;
    if (colon) {
        int pn = atoi(colon + 1);
        if (pn <= 0 || pn > 65535) return -1;
        *port = (uint16_t)pn;
    }
    if (slash) {
        if (strlen(slash) >= pathsz) return -1;
        strcpy(path, slash);
    } else {
        strcpy(path, "/");
    }
    return 0;
}

static int http_get_once(const char *url, char **body_out, int *len_out, int max_redirects) {
    char host[128], path[384];
    uint16_t port;
    if (parse_http_url(url, host, sizeof(host), &port, path, sizeof(path)) != 0) return -2;
    if (!nic_ok || !my_ip) return -1;
    uint32_t ip;
    if (net_resolve(host, &ip) != 0) return -5;
    if (net_tcp_connect(ip, port, 5000) != 0) return -1;

    char req[768];
    int rlen;
    if (port == 80)
        rlen = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: PrefixOS/1.0\r\nAccept: */*\r\nConnection: close\r\n\r\n", path, host);
    else
        rlen = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s:%u\r\nUser-Agent: PrefixOS/1.0\r\nAccept: */*\r\nConnection: close\r\n\r\n", path, host, port);
    if (rlen <= 0 || rlen >= (int)sizeof(req)) { net_tcp_close(); return -2; }
    if (net_tcp_send(req, rlen) != rlen) { net_tcp_close(); return -1; }

    uint8_t *buf = (uint8_t *)kmalloc(HTTP_MAX_BODY + 1);
    if (!buf) { net_tcp_close(); return -1; }
    int total = 0;
    while (total < HTTP_MAX_BODY) {
        int n = net_tcp_recv(buf + total, HTTP_MAX_BODY - total, 4000);
        if (n < 0) break;
        if (n == 0) break;
        total += n;
    }
    net_tcp_close();
    buf[total] = 0;
    if (total == 0) return -3;

    int hdr_end = -1;
    for (int i = 0; i + 3 < total; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') { hdr_end = i; break; }
    }
    if (hdr_end < 0) return -3;
    int status = 0;
    if (strncmp((char *)buf, "HTTP/", 5) == 0) {
        const char *sp = strchr((char *)buf, ' ');
        if (sp) status = atoi(sp + 1);
    }
    int body_off = hdr_end + 4;
    int body_len = total - body_off;

    if ((status == 301 || status == 302 || status == 303 || status == 307 || status == 308) && max_redirects > 0) {
        char loc[384];
        loc[0] = 0;
        int p = 0;
        while (p < hdr_end) {
            int e = p;
            while (e < hdr_end && buf[e] != '\n') e++;
            int line_end = e;
            if (line_end > p && buf[line_end - 1] == '\r') line_end--;
            if (line_end - p > 9 && strncasecmp((char *)buf + p, "Location:", 9) == 0) {
                int q = p + 9;
                while (q < line_end && (buf[q] == ' ' || buf[q] == '\t')) q++;
                int n = line_end - q;
                if (n > 0 && n < (int)sizeof(loc)) { memcpy(loc, buf + q, (size_t)n); loc[n] = 0; }
                break;
            }
            p = e + 1;
        }
        if (loc[0]) {
            char next[768];
            if (strncmp(loc, "http://", 7) == 0) {
                strncpy(next, loc, sizeof(next) - 1); next[sizeof(next) - 1] = 0;
            } else if (loc[0] == '/') {
                if (port == 80) snprintf(next, sizeof(next), "http://%s%s", host, loc);
                else snprintf(next, sizeof(next), "http://%s:%u%s", host, port, loc);
            } else {
                return status;
            }
            return http_get_once(next, body_out, len_out, max_redirects - 1);
        }
    }

    if (body_off > 0 && body_len > 0) memmove(buf, buf + body_off, (size_t)body_len);
    buf[body_len] = 0;
    *body_out = (char *)buf;
    *len_out = body_len;
    return 0;
}

int net_http_get(const char *url, char **body_out, int *len_out, int max_redirects) {
    if (body_out) *body_out = NULL;
    if (len_out) *len_out = 0;
    return http_get_once(url, body_out, len_out, max_redirects);
}




void net_init(void) {
    my_ip = 0; netmask = 0xFFFFFF00u; gateway = 0; dns_ip = 0;
    ip_ident = (uint16_t)(rnd() & 0xFFFF);
    inbox_flush();
    memset(arp_table, 0, sizeof(arp_table));
    klog("LOG", "net: probing RTL8139 on PCI");
    nic_ok = (rtl_init() == 0);
    if (!nic_ok) {
        klog("WARN", "net: RTL8139 not found; networking disabled");
        return;
    }
    const uint8_t *m = rtl_mac();
    memcpy(my_mac, m, 6);
    klog("LOG", "net: RTL8139 ready, MAC %02x:%02x:%02x:%02x:%02x:%02x",
         m[0], m[1], m[2], m[3], m[4], m[5]);
    tcp_state = TCP_CLOSED;
    tcp_boot_port = 0;

    net_dhcp();
}

int net_present(void) { return nic_ok; }
int net_has_ip(void) { return my_ip != 0; }
const char *net_ip_str(void) { return ip_str(my_ip); }

int net_set_ip(const char *ip, int prefix) {
    uint32_t v;
    if (parse_ipv4(ip, &v) != 0) return -1;
    if (prefix < 0 || prefix > 32) return -1;
    my_ip = v;
    netmask = prefix == 0 ? 0 : (0xFFFFFFFFu << (32 - prefix));
    gateway = (v & netmask) | 1u;
    if (prefix >= 31) gateway = 0;
    dns_ip = gateway;
    return 0;
}

void net_config(uint32_t *ip, uint32_t *mask, uint32_t *gw, uint32_t *dns) {
    if (ip) *ip = my_ip;
    if (mask) *mask = netmask;
    if (gw) *gw = gateway;
    if (dns) *dns = dns_ip;
}

void net_stat_line(void (*out)(const char *)) {
    char b[200];
    uint32_t tp, rp, tb, rb;
    rtl_stats(&tp, &rp, &tb, &rb);
    if (!nic_ok) { out("eth0: no network card (RTL8139 not found)"); return; }
    static const char *st[] = { "CLOSED", "SYN_SENT", "ESTABLISHED", "CLOSE_WAIT" };
    snprintf(b, sizeof(b), "eth0  %s  MAC %02x:%02x:%02x:%02x:%02x:%02x  mask %s  gw %s  dns %s",
             net_ip_str(), my_mac[0], my_mac[1], my_mac[2], my_mac[3], my_mac[4], my_mac[5],
             ip_str(netmask), ip_str(gateway), ip_str(dns_ip));
    out(b);
    snprintf(b, sizeof(b), "      TX %u packets / %u bytes   RX %u packets / %u bytes   tcp:%s",
             tp, tb, rp, rb, st[tcp_state]);
    out(b);
}

void net_arp_table(void (*out)(const char *)) {
    char b[120];
    int any = 0;
    for (int i = 0; i < 16; i++) {
        if (!arp_table[i].valid) continue;
        any = 1;
        snprintf(b, sizeof(b), "%-15s  %02x:%02x:%02x:%02x:%02x:%02x", ip_str(arp_table[i].ip),
                 arp_table[i].mac[0], arp_table[i].mac[1], arp_table[i].mac[2],
                 arp_table[i].mac[3], arp_table[i].mac[4], arp_table[i].mac[5]);
        out(b);
    }
    if (!any) out("ARP cache is empty");
}
