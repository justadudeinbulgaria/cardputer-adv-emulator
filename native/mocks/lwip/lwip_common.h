#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
typedef int8_t err_t;
#define ERR_OK 0
struct eth_addr { uint8_t addr[6]; };
struct eth_hdr { struct eth_addr dest; struct eth_addr src; uint16_t type; };
typedef struct { uint32_t addr; } ip4_addr_t;
typedef struct { union { ip4_addr_t ip4; } u_addr; uint8_t type; uint32_t addr; } ip_addr_t;
struct pbuf { struct pbuf *next; void *payload; uint16_t tot_len; uint16_t len; uint8_t type_internal; uint8_t flags; uint8_t ref; uint8_t if_idx; };
typedef enum { PBUF_TRANSPORT = 0, PBUF_IP, PBUF_LINK, PBUF_RAW_TX, PBUF_RAW } pbuf_layer;
typedef enum { PBUF_RAM = 0, PBUF_ROM, PBUF_REF, PBUF_POOL } pbuf_type;
static inline struct pbuf *pbuf_alloc(pbuf_layer l, uint16_t length, pbuf_type t) {
    (void)l;(void)t;
    struct pbuf *p = (struct pbuf *)calloc(1, sizeof(struct pbuf) + length);
    if (p) { p->payload = (uint8_t *)(p + 1); p->tot_len = length; p->len = length; p->ref = 1; }
    return p;
}
static inline uint8_t pbuf_free(struct pbuf *p) { if (p) free(p); return 1; }
struct netif;
typedef err_t (*netif_linkoutput_fn)(struct netif *netif, struct pbuf *p);
struct netif {
    struct netif *next = nullptr;
    ip_addr_t ip_addr{};
    ip_addr_t netmask{};
    ip_addr_t gw{};
    netif_linkoutput_fn linkoutput = nullptr;
    uint8_t hwaddr[6]{};
    uint8_t hwaddr_len = 6;
    char name[2]{'e','n'};
    uint8_t num = 0;
    uint8_t flags = 0;
};
static inline netif *netif_list = nullptr;
static inline netif *netif_default = nullptr;
static inline void dns_setserver(uint8_t idx, const ip_addr_t *dns) { (void)idx;(void)dns; }
static inline const ip_addr_t *dns_getserver(uint8_t idx) { (void)idx; static ip_addr_t z{}; return &z; }
static inline ssize_t etharp_find_addr(struct netif *n, const ip4_addr_t *ipaddr, struct eth_addr **eth_ret, const ip4_addr_t **ip_ret) {
    (void)n;(void)ipaddr;(void)eth_ret;(void)ip_ret; return -1;
}
static inline err_t etharp_request(struct netif *n, const ip4_addr_t *ipaddr) { (void)n;(void)ipaddr; return ERR_OK; }
static inline int etharp_get_entry(size_t i, ip4_addr_t **ipaddr, struct netif **n, struct eth_addr **eth_ret) {
    (void)i;(void)ipaddr;(void)n;(void)eth_ret; return 0;
}
struct ip_hdr {
    uint8_t _v_hl; uint8_t _tos; uint16_t _len; uint16_t _id; uint16_t _offset; uint8_t _ttl; uint8_t _proto; uint16_t _chksum;
    ip4_addr_t src; ip4_addr_t dest;
};
struct udp_hdr { uint16_t src; uint16_t dest; uint16_t len; uint16_t chksum; };
struct dhcp_msg {
    uint8_t op; uint8_t htype; uint8_t hlen; uint8_t hops;
    uint32_t xid; uint16_t secs; uint16_t flags;
    ip4_addr_t ciaddr; ip4_addr_t yiaddr; ip4_addr_t siaddr; ip4_addr_t giaddr;
    uint8_t chaddr[16]; uint8_t sname[64]; uint8_t file[128];
    uint32_t cookie; uint8_t options[68];
};
