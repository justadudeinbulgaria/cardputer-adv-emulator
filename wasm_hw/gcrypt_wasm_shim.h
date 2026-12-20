#ifndef GCRYPT_WASM_SHIM_H
#define GCRYPT_WASM_SHIM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int gcry_error_t;
typedef unsigned int gpg_error_t;

#define GPG_ERR_NO_ERROR 0u
#define GPG_ERR_INV_ARG  1u

struct gcry_cipher_handle;
typedef struct gcry_cipher_handle *gcry_cipher_hd_t;

struct gcry_mpi;
typedef struct gcry_mpi *gcry_mpi_t;

struct gcry_mpi_point;
typedef struct gcry_mpi_point *gcry_mpi_point_t;

struct gcry_context;
typedef struct gcry_context *gcry_ctx_t;

enum gcry_cipher_algos {
    GCRY_CIPHER_NONE = 0,
    GCRY_CIPHER_AES = 7,
    GCRY_CIPHER_AES128 = 7,
    GCRY_CIPHER_AES192 = 8,
    GCRY_CIPHER_AES256 = 9
};

enum gcry_cipher_modes {
    GCRY_CIPHER_MODE_NONE = 0,
    GCRY_CIPHER_MODE_ECB = 1,
    GCRY_CIPHER_MODE_CFB = 2,
    GCRY_CIPHER_MODE_CBC = 3,
    GCRY_CIPHER_MODE_STREAM = 4,
    GCRY_CIPHER_MODE_OFB = 5,
    GCRY_CIPHER_MODE_CTR = 6,
    GCRY_CIPHER_MODE_AESWRAP = 7,
    GCRY_CIPHER_MODE_CCM = 8,
    GCRY_CIPHER_MODE_GCM = 9,
    GCRY_CIPHER_MODE_CFB8 = 10,
    GCRY_CIPHER_MODE_XTS = 11
};

enum gcry_mpi_format {
    GCRYMPI_FMT_NONE = 0,
    GCRYMPI_FMT_STD = 1,
    GCRYMPI_FMT_PGP = 2,
    GCRYMPI_FMT_SSH = 3,
    GCRYMPI_FMT_HEX = 4,
    GCRYMPI_FMT_USG = 5
};

const char *gcry_strerror(gcry_error_t err);

gcry_error_t gcry_cipher_open(gcry_cipher_hd_t *handle, int algo, int mode, unsigned int flags);
void gcry_cipher_close(gcry_cipher_hd_t h);
gcry_error_t gcry_cipher_setkey(gcry_cipher_hd_t hd, const void *key, size_t keylen);
gcry_error_t gcry_cipher_setiv(gcry_cipher_hd_t hd, const void *iv, size_t ivlen);
gcry_error_t gcry_cipher_setctr(gcry_cipher_hd_t hd, const void *ctr, size_t ctrlen);
gcry_error_t gcry_cipher_encrypt(gcry_cipher_hd_t h, void *out, size_t outsize, const void *in, size_t inlen);
gcry_error_t gcry_cipher_decrypt(gcry_cipher_hd_t h, void *out, size_t outsize, const void *in, size_t inlen);

gcry_mpi_t gcry_mpi_new(unsigned int nbits);
void gcry_mpi_release(gcry_mpi_t a);
gcry_mpi_t gcry_mpi_set_ui(gcry_mpi_t w, unsigned long u);
void gcry_mpi_sub_ui(gcry_mpi_t w, gcry_mpi_t u, unsigned long v);
void gcry_mpi_set_bit(gcry_mpi_t a, unsigned int n);
int gcry_mpi_cmp(const gcry_mpi_t u, const gcry_mpi_t v);
int gcry_mpi_cmp_ui(const gcry_mpi_t u, unsigned long v);
gcry_error_t gcry_mpi_scan(gcry_mpi_t *ret_mpi, enum gcry_mpi_format format, const void *buffer, size_t buflen, size_t *nscanned);
gcry_error_t gcry_mpi_print(enum gcry_mpi_format format, unsigned char *buffer, size_t buflen, size_t *nwritten, const gcry_mpi_t a);
void gcry_mpi_mul(gcry_mpi_t w, gcry_mpi_t u, gcry_mpi_t v);
void gcry_mpi_mod(gcry_mpi_t r, gcry_mpi_t dividend, gcry_mpi_t divisor);
void gcry_mpi_mulm(gcry_mpi_t w, gcry_mpi_t u, gcry_mpi_t v, gcry_mpi_t m);
void gcry_mpi_powm(gcry_mpi_t res, const gcry_mpi_t base, const gcry_mpi_t expo, const gcry_mpi_t mod);
int gcry_mpi_invm(gcry_mpi_t x, gcry_mpi_t a, gcry_mpi_t m);

#ifdef __cplusplus
}
#endif

#endif
