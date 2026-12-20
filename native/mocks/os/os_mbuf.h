#ifndef BRUCEMOD_OS_MBUF_H
#define BRUCEMOD_OS_MBUF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct os_mbuf {
    uint8_t *om_data;
    uint16_t om_len;
    uint16_t om_cap;
};

struct os_mbuf *os_msys_get_pkthdr(uint16_t dsize, uint16_t user_hdr_len);
int os_mbuf_append(struct os_mbuf *om, const void *data, uint16_t len);
int os_mbuf_free_chain(struct os_mbuf *om);

#ifdef __cplusplus
}
#endif

#endif
