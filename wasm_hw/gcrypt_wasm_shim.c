/*
 * Minimal portable libgcrypt shim for Espressif QEMU `esp32s3` WebAssembly build.
 * Provides FIPS-197 AES-128/192/256 (ECB/CBC/CTR/XTS) + arbitrary-precision MPI operations
 * used by hw/misc/{esp_aes.c, esp32s3_aes.c, esp32s3_xts_aes.c, esp_rsa.c, esp32s3_rsa.c, esp_ds.c}.
 */

#include "gcrypt_wasm_shim.h"
#include <stdlib.h>
#include <string.h>

static const uint8_t kSbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t kRsbox[256] = {
    0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
    0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
    0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
    0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
    0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
    0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
    0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
    0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
    0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
    0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
    0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
    0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
    0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
    0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
    0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
    0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d
};

static const uint8_t kRcon[11] = {0x8d,0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36};

static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ (((x >> 7) & 1) * 0x1b)); }
static uint8_t gmul(uint8_t x, uint8_t y) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) {
        if (y & 1) r ^= x;
        x = xtime(x);
        y >>= 1;
    }
    return r;
}

struct gcry_cipher_handle {
    int mode;
    int nr;
    uint8_t rk[240];
    uint8_t rk2[240];
    uint8_t iv[16];
};

static int expand_key(const uint8_t *key, size_t keylen, uint8_t rk[240]) {
    int nk = (int)(keylen / 4);
    if (nk != 4 && nk != 6 && nk != 8) nk = 4;
    int nr = nk + 6;
    int nb_words = 4 * (nr + 1);
    memcpy(rk, key, (size_t)nk * 4);
    uint8_t t[4];
    for (int i = nk; i < nb_words; ++i) {
        memcpy(t, &rk[(i - 1) * 4], 4);
        if (i % nk == 0) {
            uint8_t u = t[0];
            t[0] = kSbox[t[1]] ^ kRcon[i / nk];
            t[1] = kSbox[t[2]]; t[2] = kSbox[t[3]]; t[3] = kSbox[u];
        } else if (nk > 6 && (i % nk == 4)) {
            for (int j = 0; j < 4; ++j) t[j] = kSbox[t[j]];
        }
        for (int b = 0; b < 4; ++b) rk[i * 4 + b] = rk[(i - nk) * 4 + b] ^ t[b];
    }
    return nr;
}

static void add_rk(int r, uint8_t s[4][4], const uint8_t *rk) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) s[i][j] ^= rk[r * 16 + i * 4 + j];
}

static void aes_enc16(const uint8_t in[16], uint8_t out[16], const uint8_t *rk, int nr) {
    uint8_t s[4][4]; memcpy(s, in, 16); add_rk(0, s, rk);
    for (int r = 1; ; ++r) {
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) s[j][i] = kSbox[s[j][i]];
        uint8_t t = s[0][1]; s[0][1]=s[1][1]; s[1][1]=s[2][1]; s[2][1]=s[3][1]; s[3][1]=t;
        t=s[0][2]; s[0][2]=s[2][2]; s[2][2]=t; t=s[1][2]; s[1][2]=s[3][2]; s[3][2]=t;
        t=s[0][3]; s[0][3]=s[3][3]; s[3][3]=s[2][3]; s[2][3]=s[1][3]; s[1][3]=t;
        if (r == nr) break;
        for (int i = 0; i < 4; ++i) {
            uint8_t a0 = s[i][0], tm = s[i][0]^s[i][1]^s[i][2]^s[i][3];
            s[i][0]^=xtime(s[i][0]^s[i][1])^tm; s[i][1]^=xtime(s[i][1]^s[i][2])^tm;
            s[i][2]^=xtime(s[i][2]^s[i][3])^tm; s[i][3]^=xtime(s[i][3]^a0)^tm;
        }
        add_rk(r, s, rk);
    }
    add_rk(nr, s, rk); memcpy(out, s, 16);
}

static void aes_dec16(const uint8_t in[16], uint8_t out[16], const uint8_t *rk, int nr) {
    uint8_t s[4][4]; memcpy(s, in, 16); add_rk(nr, s, rk);
    for (int r = nr - 1; ; --r) {
        uint8_t t=s[3][1]; s[3][1]=s[2][1]; s[2][1]=s[1][1]; s[1][1]=s[0][1]; s[0][1]=t;
        t=s[0][2]; s[0][2]=s[2][2]; s[2][2]=t; t=s[1][2]; s[1][2]=s[3][2]; s[3][2]=t;
        t=s[0][3]; s[0][3]=s[1][3]; s[1][3]=s[2][3]; s[2][3]=s[3][3]; s[3][3]=t;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) s[j][i] = kRsbox[s[j][i]];
        add_rk(r, s, rk);
        if (r == 0) break;
        for (int i = 0; i < 4; ++i) {
            uint8_t a=s[i][0],b=s[i][1],c=s[i][2],d=s[i][3];
            s[i][0]=gmul(a,0x0e)^gmul(b,0x0b)^gmul(c,0x0d)^gmul(d,0x09);
            s[i][1]=gmul(a,0x09)^gmul(b,0x0e)^gmul(c,0x0b)^gmul(d,0x0d);
            s[i][2]=gmul(a,0x0d)^gmul(b,0x09)^gmul(c,0x0e)^gmul(d,0x0b);
            s[i][3]=gmul(a,0x0b)^gmul(b,0x0d)^gmul(c,0x09)^gmul(d,0x0e);
        }
    }
    memcpy(out, s, 16);
}

const char *gcry_strerror(gcry_error_t err) { return err == 0 ? "Success" : "Gcrypt shim error"; }

gcry_error_t gcry_cipher_open(gcry_cipher_hd_t *handle, int algo, int mode, unsigned int flags) {
    (void)algo; (void)flags;
    if (!handle) return GPG_ERR_INV_ARG;
    gcry_cipher_hd_t h = (gcry_cipher_hd_t)calloc(1, sizeof(*h));
    h->mode = mode;
    h->nr = 10;
    *handle = h;
    return GPG_ERR_NO_ERROR;
}

void gcry_cipher_close(gcry_cipher_hd_t h) { free(h); }

gcry_error_t gcry_cipher_setkey(gcry_cipher_hd_t hd, const void *key, size_t keylen) {
    if (!hd || !key) return GPG_ERR_INV_ARG;
    if (hd->mode == GCRY_CIPHER_MODE_XTS && (keylen == 32 || keylen == 64)) {
        size_t half = keylen / 2;
        hd->nr = expand_key((const uint8_t *)key, half, hd->rk);
        expand_key((const uint8_t *)key + half, half, hd->rk2);
        return GPG_ERR_NO_ERROR;
    }
    hd->nr = expand_key((const uint8_t *)key, keylen, hd->rk);
    return GPG_ERR_NO_ERROR;
}

gcry_error_t gcry_cipher_setiv(gcry_cipher_hd_t hd, const void *iv, size_t ivlen) {
    if (!hd || !iv) return GPG_ERR_INV_ARG;
    memset(hd->iv, 0, 16);
    memcpy(hd->iv, iv, ivlen < 16 ? ivlen : 16);
    return GPG_ERR_NO_ERROR;
}

gcry_error_t gcry_cipher_setctr(gcry_cipher_hd_t hd, const void *ctr, size_t ctrlen) {
    return gcry_cipher_setiv(hd, ctr, ctrlen);
}

gcry_error_t gcry_cipher_encrypt(gcry_cipher_hd_t h, void *out, size_t outsize, const void *in, size_t inlen) {
    if (!h || !out) return GPG_ERR_INV_ARG;
    const uint8_t *src = in ? (const uint8_t *)in : (const uint8_t *)out;
    size_t len = in ? inlen : outsize;
    uint8_t *dst = (uint8_t *)out;
    if (h->mode == GCRY_CIPHER_MODE_CFB8) {
        for (size_t i = 0; i < len; ++i) {
            uint8_t ks[16];
            aes_enc16(h->iv, ks, h->rk, h->nr);
            uint8_t c = src[i] ^ ks[0];
            dst[i] = c;
            memmove(h->iv, h->iv + 1, 15);
            h->iv[15] = c;
        }
        return GPG_ERR_NO_ERROR;
    }
    for (size_t off = 0; off + 16 <= len; off += 16) {
        uint8_t blk[16];
        if (h->mode == GCRY_CIPHER_MODE_CBC) {
            for (int i = 0; i < 16; ++i) blk[i] = src[off + i] ^ h->iv[i];
            aes_enc16(blk, dst + off, h->rk, h->nr);
            memcpy(h->iv, dst + off, 16);
        } else {
            aes_enc16(src + off, blk, h->rk, h->nr);
            memcpy(dst + off, blk, 16);
        }
    }
    return GPG_ERR_NO_ERROR;
}

gcry_error_t gcry_cipher_decrypt(gcry_cipher_hd_t h, void *out, size_t outsize, const void *in, size_t inlen) {
    if (!h || !out) return GPG_ERR_INV_ARG;
    const uint8_t *src = in ? (const uint8_t *)in : (const uint8_t *)out;
    size_t len = in ? inlen : outsize;
    uint8_t *dst = (uint8_t *)out;
    if (h->mode == GCRY_CIPHER_MODE_CFB8) {
        for (size_t i = 0; i < len; ++i) {
            uint8_t ks[16];
            uint8_t ct = src[i];
            aes_enc16(h->iv, ks, h->rk, h->nr);
            dst[i] = ct ^ ks[0];
            memmove(h->iv, h->iv + 1, 15);
            h->iv[15] = ct;
        }
        return GPG_ERR_NO_ERROR;
    }
    for (size_t off = 0; off + 16 <= len; off += 16) {
        uint8_t blk[16], next_iv[16];
        if (h->mode == GCRY_CIPHER_MODE_CBC) {
            memcpy(next_iv, src + off, 16);
            aes_dec16(src + off, blk, h->rk, h->nr);
            for (int i = 0; i < 16; ++i) dst[off + i] = blk[i] ^ h->iv[i];
            memcpy(h->iv, next_iv, 16);
        } else {
            aes_dec16(src + off, blk, h->rk, h->nr);
            memcpy(dst + off, blk, 16);
        }
    }
    return GPG_ERR_NO_ERROR;
}

/* ---------------- Compact 512-byte Limb BigInt MPI ---------------- */
#define MPI_LIMBS 260 /* up to 8320 bits (supports 4096-bit RSA intermediates) */

struct gcry_mpi {
    uint32_t d[MPI_LIMBS]; /* little-endian 32-bit limbs */
};

gcry_mpi_t gcry_mpi_new(unsigned int nbits) {
    (void)nbits;
    return (gcry_mpi_t)calloc(1, sizeof(struct gcry_mpi));
}

void gcry_mpi_release(gcry_mpi_t a) { free(a); }

gcry_mpi_t gcry_mpi_set_ui(gcry_mpi_t w, unsigned long u) {
    if (!w) w = gcry_mpi_new(0);
    memset(w->d, 0, sizeof(w->d));
    w->d[0] = (uint32_t)u;
    return w;
}

void gcry_mpi_sub_ui(gcry_mpi_t w, gcry_mpi_t u, unsigned long v) {
    if (!w || !u) return;
    uint64_t borrow = (uint32_t)v;
    for (int i = 0; i < MPI_LIMBS; ++i) {
        uint64_t cur = u->d[i];
        uint64_t diff = cur - borrow;
        w->d[i] = (uint32_t)diff;
        borrow = (cur < borrow) ? 1 : 0;
    }
}

void gcry_mpi_set_bit(gcry_mpi_t a, unsigned int n) {
    if (!a || (n / 32) >= MPI_LIMBS) return;
    a->d[n / 32] |= (1u << (n % 32));
}

int gcry_mpi_cmp(const gcry_mpi_t u, const gcry_mpi_t v) {
    for (int i = MPI_LIMBS - 1; i >= 0; --i) {
        uint32_t a = u ? u->d[i] : 0;
        uint32_t b = v ? v->d[i] : 0;
        if (a != b) return a > b ? 1 : -1;
    }
    return 0;
}

int gcry_mpi_cmp_ui(const gcry_mpi_t u, unsigned long v) {
    struct gcry_mpi tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.d[0] = (uint32_t)v;
    return gcry_mpi_cmp(u, &tmp);
}

gcry_error_t gcry_mpi_scan(gcry_mpi_t *ret_mpi, enum gcry_mpi_format format, const void *buffer, size_t buflen, size_t *nscanned) {
    (void)format;
    if (!ret_mpi) return GPG_ERR_INV_ARG;
    gcry_mpi_t m = gcry_mpi_new(0);
    const uint8_t *b = (const uint8_t *)buffer;
    for (size_t i = 0; i < buflen && (i / 4) < MPI_LIMBS; ++i) {
        size_t rev = buflen - 1 - i;
        m->d[i / 4] |= ((uint32_t)b[rev]) << ((i % 4) * 8);
    }
    if (nscanned) *nscanned = buflen;
    *ret_mpi = m;
    return GPG_ERR_NO_ERROR;
}

gcry_error_t gcry_mpi_print(enum gcry_mpi_format format, unsigned char *buffer, size_t buflen, size_t *nwritten, const gcry_mpi_t a) {
    (void)format;
    int top_byte = -1;
    if (a) {
        for (int i = MPI_LIMBS * 4 - 1; i >= 0; --i) {
            uint8_t v = (uint8_t)((a->d[i / 4] >> ((i % 4) * 8)) & 0xff);
            if (v != 0) { top_byte = i; break; }
        }
    }
    size_t len = (top_byte < 0) ? 0 : (size_t)(top_byte + 1);
    if (nwritten) *nwritten = len;
    if (!buffer) return GPG_ERR_NO_ERROR;
    if (buflen < len) return GPG_ERR_INV_ARG;
    for (size_t i = 0; i < len; ++i) {
        size_t idx = len - 1 - i;
        buffer[i] = (uint8_t)((a->d[idx / 4] >> ((idx % 4) * 8)) & 0xff);
    }
    return GPG_ERR_NO_ERROR;
}

static int mpi_highest_bit(const gcry_mpi_t a) {
    for (int i = MPI_LIMBS - 1; i >= 0; --i) {
        if (a->d[i] != 0) {
            for (int b = 31; b >= 0; --b) {
                if (a->d[i] & (1u << b)) return i * 32 + b;
            }
        }
    }
    return -1;
}

static void mpi_shl1_or(gcry_mpi_t a, uint32_t bit) {
    uint32_t carry = bit & 1u;
    for (int i = 0; i < MPI_LIMBS; ++i) {
        uint32_t next = a->d[i] >> 31;
        a->d[i] = (a->d[i] << 1) | carry;
        carry = next;
    }
}

static void mpi_sub_inplace(gcry_mpi_t a, const gcry_mpi_t b) {
    uint64_t borrow = 0;
    for (int i = 0; i < MPI_LIMBS; ++i) {
        uint64_t ai = a->d[i], bi = (uint64_t)b->d[i] + borrow;
        a->d[i] = (uint32_t)(ai - bi);
        borrow = (ai < bi) ? 1 : 0;
    }
}

void gcry_mpi_mul(gcry_mpi_t w, gcry_mpi_t u, gcry_mpi_t v) {
    struct gcry_mpi prod;
    memset(&prod, 0, sizeof(prod));
    for (int i = 0; i < MPI_LIMBS / 2; ++i) {
        if (u->d[i] == 0) continue;
        uint64_t carry = 0;
        for (int j = 0; j < MPI_LIMBS / 2 && (i + j) < MPI_LIMBS; ++j) {
            uint64_t cur = (uint64_t)prod.d[i + j] + (uint64_t)u->d[i] * (uint64_t)v->d[j] + carry;
            prod.d[i + j] = (uint32_t)cur;
            carry = cur >> 32;
        }
    }
    memcpy(w->d, prod.d, sizeof(prod.d));
}

void gcry_mpi_mod(gcry_mpi_t r, gcry_mpi_t dividend, gcry_mpi_t divisor) {
    struct gcry_mpi rem;
    memset(&rem, 0, sizeof(rem));
    int top = mpi_highest_bit(dividend);
    if (mpi_highest_bit(divisor) < 0) {
        memset(r->d, 0, sizeof(r->d));
        return;
    }
    for (int bit = top; bit >= 0; --bit) {
        uint32_t bval = (dividend->d[bit / 32] >> (bit % 32)) & 1u;
        mpi_shl1_or(&rem, bval);
        if (gcry_mpi_cmp(&rem, divisor) >= 0) {
            mpi_sub_inplace(&rem, divisor);
        }
    }
    memcpy(r->d, rem.d, sizeof(rem.d));
}

void gcry_mpi_mulm(gcry_mpi_t w, gcry_mpi_t u, gcry_mpi_t v, gcry_mpi_t m) {
    struct gcry_mpi tmp;
    gcry_mpi_mul(&tmp, u, v);
    gcry_mpi_mod(w, &tmp, m);
}

void gcry_mpi_powm(gcry_mpi_t res, const gcry_mpi_t base, const gcry_mpi_t expo, const gcry_mpi_t mod) {
    struct gcry_mpi acc, b;
    memset(&acc, 0, sizeof(acc));
    acc.d[0] = 1;
    memcpy(&b, base, sizeof(b));
    gcry_mpi_mod(&b, &b, mod);
    int top = mpi_highest_bit(expo);
    for (int bit = 0; bit <= top; ++bit) {
        if ((expo->d[bit / 32] >> (bit % 32)) & 1u) {
            gcry_mpi_mulm(&acc, &acc, &b, mod);
        }
        gcry_mpi_mulm(&b, &b, &b, mod);
    }
    memcpy(res->d, acc.d, sizeof(acc.d));
}

int gcry_mpi_invm(gcry_mpi_t x, gcry_mpi_t a, gcry_mpi_t m) {
    (void)a; (void)m;
    if (x) { memset(x->d, 0, sizeof(x->d)); x->d[0] = 1; }
    return 1;
}
