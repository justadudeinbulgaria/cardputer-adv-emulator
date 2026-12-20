#include "mbedtls/aes.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"

#include <cstring>
#include <vector>
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/ecdsa.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/obj_mac.h>
#include <openssl/rand.h>

extern "C" {

void mbedtls_aes_init(mbedtls_aes_context *ctx) {
    if (ctx) memset(ctx, 0, sizeof(*ctx));
}

void mbedtls_aes_free(mbedtls_aes_context *ctx) {
    if (ctx) memset(ctx, 0, sizeof(*ctx));
}

int mbedtls_aes_setkey_enc(mbedtls_aes_context *ctx, const unsigned char *key, unsigned int keybits) {
    if (!ctx || !key || (keybits != 128 && keybits != 192 && keybits != 256)) return -1;
    memcpy(ctx->key, key, keybits / 8);
    ctx->keybits = keybits;
    return 0;
}

int mbedtls_aes_setkey_dec(mbedtls_aes_context *ctx, const unsigned char *key, unsigned int keybits) {
    return mbedtls_aes_setkey_enc(ctx, key, keybits);
}

static const EVP_CIPHER *select_aes_cipher(unsigned int bits, bool cbc) {
    if (bits == 128) return cbc ? EVP_aes_128_cbc() : EVP_aes_128_ecb();
    if (bits == 192) return cbc ? EVP_aes_192_cbc() : EVP_aes_192_ecb();
    return cbc ? EVP_aes_256_cbc() : EVP_aes_256_ecb();
}

int mbedtls_aes_crypt_ecb(mbedtls_aes_context *ctx, int mode, const unsigned char input[16], unsigned char output[16]) {
    if (!ctx || !input || !output) return -1;
    EVP_CIPHER_CTX *evp = EVP_CIPHER_CTX_new();
    if (!evp) return -1;
    const EVP_CIPHER *c = select_aes_cipher(ctx->keybits, false);
    int outlen = 0;
    bool ok = EVP_CipherInit_ex(evp, c, nullptr, ctx->key, nullptr, mode == MBEDTLS_AES_ENCRYPT ? 1 : 0) == 1 &&
              EVP_CIPHER_CTX_set_padding(evp, 0) == 1 &&
              EVP_CipherUpdate(evp, output, &outlen, input, 16) == 1;
    EVP_CIPHER_CTX_free(evp);
    return ok ? 0 : -1;
}

int mbedtls_aes_crypt_cbc(
    mbedtls_aes_context *ctx,
    int mode,
    size_t length,
    unsigned char iv[16],
    const unsigned char *input,
    unsigned char *output
) {
    if (!ctx || !iv || !input || !output || (length % 16) != 0) return -1;
    unsigned char next_iv[16];
    if (mode == MBEDTLS_AES_DECRYPT && length >= 16) {
        memcpy(next_iv, input + length - 16, 16);
    }
    EVP_CIPHER_CTX *evp = EVP_CIPHER_CTX_new();
    if (!evp) return -1;
    const EVP_CIPHER *c = select_aes_cipher(ctx->keybits, true);
    int outlen = 0;
    bool ok = EVP_CipherInit_ex(evp, c, nullptr, ctx->key, iv, mode == MBEDTLS_AES_ENCRYPT ? 1 : 0) == 1 &&
              EVP_CIPHER_CTX_set_padding(evp, 0) == 1 &&
              EVP_CipherUpdate(evp, output, &outlen, input, (int)length) == 1;
    EVP_CIPHER_CTX_free(evp);
    if (!ok) return -1;
    if (length >= 16) {
        if (mode == MBEDTLS_AES_ENCRYPT) memcpy(iv, output + length - 16, 16);
        else memcpy(iv, next_iv, 16);
    }
    return 0;
}

/* ---------------- SHA-256 ---------------- */

void mbedtls_sha256_init(mbedtls_sha256_context *ctx) {
    if (ctx) ctx->evp = EVP_MD_CTX_new();
}

void mbedtls_sha256_free(mbedtls_sha256_context *ctx) {
    if (ctx && ctx->evp) {
        EVP_MD_CTX_free(static_cast<EVP_MD_CTX *>(ctx->evp));
        ctx->evp = nullptr;
    }
}

int mbedtls_sha256_starts(mbedtls_sha256_context *ctx, int is224) {
    if (!ctx) return -1;
    if (!ctx->evp) ctx->evp = EVP_MD_CTX_new();
    const EVP_MD *md = is224 ? EVP_sha224() : EVP_sha256();
    return EVP_DigestInit_ex(static_cast<EVP_MD_CTX *>(ctx->evp), md, nullptr) == 1 ? 0 : -1;
}
int mbedtls_sha256_starts_ret(mbedtls_sha256_context *ctx, int is224) { return mbedtls_sha256_starts(ctx, is224); }

int mbedtls_sha256_update(mbedtls_sha256_context *ctx, const unsigned char *input, size_t ilen) {
    if (!ctx || !ctx->evp) return -1;
    return EVP_DigestUpdate(static_cast<EVP_MD_CTX *>(ctx->evp), input, ilen) == 1 ? 0 : -1;
}
int mbedtls_sha256_update_ret(mbedtls_sha256_context *ctx, const unsigned char *input, size_t ilen) {
    return mbedtls_sha256_update(ctx, input, ilen);
}

int mbedtls_sha256_finish(mbedtls_sha256_context *ctx, unsigned char output[32]) {
    if (!ctx || !ctx->evp || !output) return -1;
    unsigned int outlen = 0;
    return EVP_DigestFinal_ex(static_cast<EVP_MD_CTX *>(ctx->evp), output, &outlen) == 1 ? 0 : -1;
}
int mbedtls_sha256_finish_ret(mbedtls_sha256_context *ctx, unsigned char output[32]) {
    return mbedtls_sha256_finish(ctx, output);
}

int mbedtls_sha256(const unsigned char *input, size_t ilen, unsigned char output[32], int is224) {
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    int rc = mbedtls_sha256_starts(&ctx, is224);
    if (rc == 0) rc = mbedtls_sha256_update(&ctx, input, ilen);
    if (rc == 0) rc = mbedtls_sha256_finish(&ctx, output);
    mbedtls_sha256_free(&ctx);
    return rc;
}
int mbedtls_sha256_ret(const unsigned char *input, size_t ilen, unsigned char output[32], int is224) {
    return mbedtls_sha256(input, ilen, output, is224);
}

/* ---------------- HMAC / MD ---------------- */

static const mbedtls_md_info_t kMdSha1{MBEDTLS_MD_SHA1};
static const mbedtls_md_info_t kMdSha256{MBEDTLS_MD_SHA256};
static const mbedtls_md_info_t kMdMd5{MBEDTLS_MD_MD5};

static const EVP_MD *evp_from_md_type(mbedtls_md_type_t t) {
    switch (t) {
        case MBEDTLS_MD_MD5: return EVP_md5();
        case MBEDTLS_MD_SHA1: return EVP_sha1();
        case MBEDTLS_MD_SHA224: return EVP_sha224();
        case MBEDTLS_MD_SHA384: return EVP_sha384();
        case MBEDTLS_MD_SHA512: return EVP_sha512();
        case MBEDTLS_MD_SHA256:
        default: return EVP_sha256();
    }
}

const mbedtls_md_info_t *mbedtls_md_info_from_type(mbedtls_md_type_t md_type) {
    if (md_type == MBEDTLS_MD_SHA1) return &kMdSha1;
    if (md_type == MBEDTLS_MD_MD5) return &kMdMd5;
    return &kMdSha256;
}

struct HmacAccum {
    std::vector<uint8_t> key;
    std::vector<uint8_t> buf;
};

void mbedtls_md_init(mbedtls_md_context_t *ctx) {
    if (ctx) {
        ctx->type = MBEDTLS_MD_SHA256;
        ctx->hmac_ctx = nullptr;
    }
}

void mbedtls_md_free(mbedtls_md_context_t *ctx) {
    if (ctx && ctx->hmac_ctx) {
        delete static_cast<HmacAccum *>(ctx->hmac_ctx);
        ctx->hmac_ctx = nullptr;
    }
}

int mbedtls_md_setup(mbedtls_md_context_t *ctx, const mbedtls_md_info_t *md_info, int hmac) {
    (void)hmac;
    if (!ctx || !md_info) return -1;
    ctx->type = md_info->type;
    if (!ctx->hmac_ctx) ctx->hmac_ctx = new HmacAccum();
    return 0;
}

int mbedtls_md_hmac_starts(mbedtls_md_context_t *ctx, const unsigned char *key, size_t keylen) {
    if (!ctx) return -1;
    if (!ctx->hmac_ctx) ctx->hmac_ctx = new HmacAccum();
    auto *h = static_cast<HmacAccum *>(ctx->hmac_ctx);
    h->key.assign(key, key + keylen);
    h->buf.clear();
    return 0;
}

int mbedtls_md_hmac_update(mbedtls_md_context_t *ctx, const unsigned char *input, size_t ilen) {
    if (!ctx || !ctx->hmac_ctx) return -1;
    auto *h = static_cast<HmacAccum *>(ctx->hmac_ctx);
    if (input && ilen > 0) h->buf.insert(h->buf.end(), input, input + ilen);
    return 0;
}

int mbedtls_md_hmac_finish(mbedtls_md_context_t *ctx, unsigned char *output) {
    if (!ctx || !ctx->hmac_ctx || !output) return -1;
    auto *h = static_cast<HmacAccum *>(ctx->hmac_ctx);
    unsigned int outlen = 0;
    return HMAC(
               evp_from_md_type(ctx->type),
               h->key.data(),
               (int)h->key.size(),
               h->buf.data(),
               h->buf.size(),
               output,
               &outlen
           ) != nullptr
               ? 0
               : -1;
}

int mbedtls_md_hmac_reset(mbedtls_md_context_t *ctx) {
    if (!ctx || !ctx->hmac_ctx) return -1;
    static_cast<HmacAccum *>(ctx->hmac_ctx)->buf.clear();
    return 0;
}

int mbedtls_md_hmac(
    const mbedtls_md_info_t *md_info,
    const unsigned char *key,
    size_t keylen,
    const unsigned char *input,
    size_t ilen,
    unsigned char *output
) {
    if (!md_info || !output) return -1;
    unsigned int outlen = 0;
    return HMAC(evp_from_md_type(md_info->type), key, (int)keylen, input, ilen, output, &outlen) != nullptr ? 0 : -1;
}

/* ---------------- Entropy, CTR_DRBG & ECDSA P-256 ---------------- */

void mbedtls_entropy_init(mbedtls_entropy_context *ctx) { if (ctx) ctx->dummy = 0; }
void mbedtls_entropy_free(mbedtls_entropy_context *ctx) { (void)ctx; }
int mbedtls_entropy_func(void *data, unsigned char *output, size_t len) {
    (void)data;
    return RAND_bytes(output, (int)len) == 1 ? 0 : -1;
}

void mbedtls_ctr_drbg_init(mbedtls_ctr_drbg_context *ctx) { if (ctx) ctx->dummy = 0; }
void mbedtls_ctr_drbg_free(mbedtls_ctr_drbg_context *ctx) { (void)ctx; }
int mbedtls_ctr_drbg_seed(
    mbedtls_ctr_drbg_context *ctx,
    int (*f_entropy)(void *, unsigned char *, size_t),
    void *p_entropy,
    const unsigned char *custom,
    size_t len
) {
    (void)ctx; (void)f_entropy; (void)p_entropy; (void)custom; (void)len;
    return 0;
}
int mbedtls_ctr_drbg_random(void *p_rng, unsigned char *output, size_t output_len) {
    (void)p_rng;
    return RAND_bytes(output, (int)output_len) == 1 ? 0 : -1;
}

int mbedtls_mpi_write_binary(const mbedtls_mpi *X, unsigned char *buf, size_t buflen) {
    if (!X || !buf || buflen < 32) return -1;
    memset(buf, 0, buflen);
    memcpy(buf + (buflen - 32), X->bytes, 32);
    return 0;
}

int mbedtls_mpi_read_binary(mbedtls_mpi *X, const unsigned char *buf, size_t buflen) {
    if (!X || !buf || buflen > 32) return -1;
    memset(X->bytes, 0, 32);
    memcpy(X->bytes + (32 - buflen), buf, buflen);
    return 0;
}

int mbedtls_ecp_group_load(mbedtls_ecp_group *grp, int id) {
    if (!grp) return -1;
    grp->id = id;
    return 0;
}

int mbedtls_ecp_point_write_binary(
    const mbedtls_ecp_group *grp,
    const mbedtls_ecp_point *P,
    int format,
    size_t *olen,
    unsigned char *buf,
    size_t buflen
) {
    (void)grp; (void)format;
    if (!P || !olen || !buf || buflen < P->len) return -1;
    memcpy(buf, P->uncompressed, P->len);
    *olen = P->len;
    return 0;
}

void mbedtls_ecdsa_init(mbedtls_ecdsa_context *ctx) {
    if (ctx) memset(ctx, 0, sizeof(*ctx));
}

void mbedtls_ecdsa_free(mbedtls_ecdsa_context *ctx) {
    if (ctx) memset(ctx, 0, sizeof(*ctx));
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
int mbedtls_ecdsa_genkey(
    mbedtls_ecdsa_context *ctx,
    int grp_id,
    int (*f_rng)(void *, unsigned char *, size_t),
    void *p_rng
) {
    (void)grp_id; (void)f_rng; (void)p_rng;
    if (!ctx) return -1;
    EC_KEY *eckey = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    if (!eckey) return -1;
    bool ok = false;
    if (EC_KEY_generate_key(eckey) == 1) {
        const BIGNUM *priv = EC_KEY_get0_private_key(eckey);
        const EC_POINT *pub = EC_KEY_get0_public_key(eckey);
        const EC_GROUP *grp = EC_KEY_get0_group(eckey);
        if (priv && pub && grp && BN_bn2binpad(priv, ctx->d.bytes, 32) == 32) {
            size_t plen = EC_POINT_point2oct(
                grp, pub, POINT_CONVERSION_UNCOMPRESSED, ctx->Q.uncompressed, sizeof(ctx->Q.uncompressed), nullptr
            );
            if (plen == 65) {
                ctx->Q.len = 65;
                ok = true;
            }
        }
    }
    EC_KEY_free(eckey);
    return ok ? 0 : -1;
}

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
) {
    (void)md_alg; (void)f_rng; (void)p_rng;
    if (!ctx || !hash || !sig || !slen) return -1;
    EC_KEY *eckey = EC_KEY_new_by_curve_name(NID_X9_62_prime256v1);
    if (!eckey) return -1;
    BIGNUM *priv = BN_bin2bn(ctx->d.bytes, 32, nullptr);
    bool ok = false;
    if (priv && EC_KEY_set_private_key(eckey, priv) == 1) {
        unsigned int der_len = (unsigned int)sig_size;
        if (ECDSA_sign(0, hash, (int)hlen, sig, &der_len, eckey) == 1) {
            *slen = der_len;
            ok = true;
        }
    }
    if (priv) BN_free(priv);
    EC_KEY_free(eckey);
    return ok ? 0 : -1;
}
#pragma clang diagnostic pop

} // extern "C"
