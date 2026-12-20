#ifndef BRUCEMOD_MBEDTLS_EXTRAS_H
#define BRUCEMOD_MBEDTLS_EXTRAS_H

#include "md.h"
#include <stddef.h>
#include <stdint.h>

#ifndef MBEDTLS_PRIVATE
#define MBEDTLS_PRIVATE(member) member
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MBEDTLS_ECP_DP_SECP256R1    1
#define MBEDTLS_ECP_PF_UNCOMPRESSED 0
#define MBEDTLS_ECDSA_MAX_LEN       80

typedef struct {
    uint8_t bytes[32];
} mbedtls_mpi;

typedef struct {
    int id;
} mbedtls_ecp_group;

typedef struct {
    uint8_t uncompressed[65];
    size_t len;
} mbedtls_ecp_point;

typedef struct {
    mbedtls_ecp_group grp;
    mbedtls_mpi d;
    mbedtls_ecp_point Q;
} mbedtls_ecdsa_context;

typedef struct {
    int dummy;
} mbedtls_entropy_context;

typedef struct {
    int dummy;
} mbedtls_ctr_drbg_context;

void mbedtls_entropy_init(mbedtls_entropy_context *ctx);
void mbedtls_entropy_free(mbedtls_entropy_context *ctx);
int mbedtls_entropy_func(void *data, unsigned char *output, size_t len);

void mbedtls_ctr_drbg_init(mbedtls_ctr_drbg_context *ctx);
void mbedtls_ctr_drbg_free(mbedtls_ctr_drbg_context *ctx);
int mbedtls_ctr_drbg_seed(
    mbedtls_ctr_drbg_context *ctx,
    int (*f_entropy)(void *, unsigned char *, size_t),
    void *p_entropy,
    const unsigned char *custom,
    size_t len
);
int mbedtls_ctr_drbg_random(void *p_rng, unsigned char *output, size_t output_len);

int mbedtls_mpi_write_binary(const mbedtls_mpi *X, unsigned char *buf, size_t buflen);
int mbedtls_mpi_read_binary(mbedtls_mpi *X, const unsigned char *buf, size_t buflen);

int mbedtls_ecp_group_load(mbedtls_ecp_group *grp, int id);
int mbedtls_ecp_point_write_binary(
    const mbedtls_ecp_group *grp,
    const mbedtls_ecp_point *P,
    int format,
    size_t *olen,
    unsigned char *buf,
    size_t buflen
);

void mbedtls_ecdsa_init(mbedtls_ecdsa_context *ctx);
void mbedtls_ecdsa_free(mbedtls_ecdsa_context *ctx);
int mbedtls_ecdsa_genkey(
    mbedtls_ecdsa_context *ctx,
    int grp_id,
    int (*f_rng)(void *, unsigned char *, size_t),
    void *p_rng
);
int mbedtls_ecdsa_write_signature(
    mbedtls_ecdsa_context *ctx,
    mbedtls_md_type_t md_alg,
    const unsigned char *hash,
    size_t hlen,
    unsigned char *sig,
    size_t sig_size,
    size_t *slen,
    int (*f_rng)(void *, unsigned char *, size_t),
    void *p_rng
);

#ifdef __cplusplus
}
#endif

#endif
