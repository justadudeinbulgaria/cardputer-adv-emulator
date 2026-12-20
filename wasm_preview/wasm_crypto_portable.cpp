/**
 * Self-contained portable C++17 implementation of mbedTLS primitives used by BruceMod
 * (AES-128/192/256 ECB/CBC, SHA-256/224, SHA-1, MD5, RFC 2104 HMAC, DRBG & ECDSA stub)
 * so `brucemod.wasm` compiles to WebAssembly with zero host OpenSSL dependency.
 */

#include "mbedtls/aes.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

/* ---------------- Portable FIPS-197 AES-128/192/256 ---------------- */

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

inline uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ (((x >> 7) & 1) * 0x1b)); }
inline uint8_t gmul(uint8_t x, uint8_t y) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) {
        if (y & 1) r ^= x;
        x = xtime(x);
        y >>= 1;
    }
    return r;
}

int aes_expand_key(const uint8_t *key, unsigned int keybits, uint8_t round_key[240]) {
    int nk = (int)(keybits / 32);
    int nr = nk + 6;
    int nb_words = 4 * (nr + 1);
    memcpy(round_key, key, (size_t)nk * 4);
    uint8_t tempa[4];
    for (int i = nk; i < nb_words; ++i) {
        int k = (i - 1) * 4;
        memcpy(tempa, &round_key[k], 4);
        if (i % nk == 0) {
            uint8_t u = tempa[0];
            tempa[0] = kSbox[tempa[1]] ^ kRcon[i / nk];
            tempa[1] = kSbox[tempa[2]];
            tempa[2] = kSbox[tempa[3]];
            tempa[3] = kSbox[u];
        } else if (nk > 6 && (i % nk == 4)) {
            for (int j = 0; j < 4; ++j) tempa[j] = kSbox[tempa[j]];
        }
        int j = i * 4, p = (i - nk) * 4;
        for (int b = 0; b < 4; ++b) round_key[j + b] = round_key[p + b] ^ tempa[b];
    }
    return nr;
}

void add_round_key(int round, uint8_t st[4][4], const uint8_t *rk) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            st[i][j] ^= rk[round * 16 + i * 4 + j];
}

void aes_encrypt_block(const uint8_t in[16], uint8_t out[16], const uint8_t *rk, int nr) {
    uint8_t s[4][4];
    memcpy(s, in, 16);
    add_round_key(0, s, rk);
    for (int r = 1; ; ++r) {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) s[j][i] = kSbox[s[j][i]];
        uint8_t t = s[0][1]; s[0][1] = s[1][1]; s[1][1] = s[2][1]; s[2][1] = s[3][1]; s[3][1] = t;
        t = s[0][2]; s[0][2] = s[2][2]; s[2][2] = t; t = s[1][2]; s[1][2] = s[3][2]; s[3][2] = t;
        t = s[0][3]; s[0][3] = s[3][3]; s[3][3] = s[2][3]; s[2][3] = s[1][3]; s[1][3] = t;
        if (r == nr) break;
        for (int i = 0; i < 4; ++i) {
            uint8_t a0 = s[i][0], tm = s[i][0] ^ s[i][1] ^ s[i][2] ^ s[i][3];
            s[i][0] ^= xtime(s[i][0] ^ s[i][1]) ^ tm;
            s[i][1] ^= xtime(s[i][1] ^ s[i][2]) ^ tm;
            s[i][2] ^= xtime(s[i][2] ^ s[i][3]) ^ tm;
            s[i][3] ^= xtime(s[i][3] ^ a0) ^ tm;
        }
        add_round_key(r, s, rk);
    }
    add_round_key(nr, s, rk);
    memcpy(out, s, 16);
}

void aes_decrypt_block(const uint8_t in[16], uint8_t out[16], const uint8_t *rk, int nr) {
    uint8_t s[4][4];
    memcpy(s, in, 16);
    add_round_key(nr, s, rk);
    for (int r = nr - 1; ; --r) {
        uint8_t t = s[3][1]; s[3][1] = s[2][1]; s[2][1] = s[1][1]; s[1][1] = s[0][1]; s[0][1] = t;
        t = s[0][2]; s[0][2] = s[2][2]; s[2][2] = t; t = s[1][2]; s[1][2] = s[3][2]; s[3][2] = t;
        t = s[0][3]; s[0][3] = s[1][3]; s[1][3] = s[2][3]; s[2][3] = s[3][3]; s[3][3] = t;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) s[j][i] = kRsbox[s[j][i]];
        add_round_key(r, s, rk);
        if (r == 0) break;
        for (int i = 0; i < 4; ++i) {
            uint8_t a = s[i][0], b = s[i][1], c = s[i][2], d = s[i][3];
            s[i][0] = gmul(a,0x0e)^gmul(b,0x0b)^gmul(c,0x0d)^gmul(d,0x09);
            s[i][1] = gmul(a,0x09)^gmul(b,0x0e)^gmul(c,0x0b)^gmul(d,0x0d);
            s[i][2] = gmul(a,0x0d)^gmul(b,0x09)^gmul(c,0x0e)^gmul(d,0x0b);
            s[i][3] = gmul(a,0x0b)^gmul(b,0x0d)^gmul(c,0x09)^gmul(d,0x0e);
        }
    }
    memcpy(out, s, 16);
}

/* ---------------- Portable SHA-256 / SHA-224 ---------------- */

struct Sha256State {
    uint32_t state[8];
    uint64_t bitcount;
    uint8_t buffer[64];
    size_t buflen;
    bool is224;
};

inline uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }
inline uint32_t rotl32(uint32_t x, uint32_t n) { return (x << n) | (x >> (32 - n)); }

static const uint32_t kSha256K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

void sha256_transform(uint32_t st[8], const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[i*4] << 24) | ((uint32_t)block[i*4+1] << 16) |
               ((uint32_t)block[i*4+2] << 8) | (uint32_t)block[i*4+3];
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr32(w[i-15], 7) ^ rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2], 17) ^ rotr32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=st[0],b=st[1],c=st[2],d=st[3],e=st[4],f=st[5],g=st[6],h=st[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = rotr32(e,6) ^ rotr32(e,11) ^ rotr32(e,25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + kSha256K[i] + w[i];
        uint32_t S0 = rotr32(a,2) ^ rotr32(a,13) ^ rotr32(a,22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h=g; g=f; f=e; e=d+temp1; d=c; c=b; b=a; a=temp1+temp2;
    }
    st[0]+=a; st[1]+=b; st[2]+=c; st[3]+=d; st[4]+=e; st[5]+=f; st[6]+=g; st[7]+=h;
}

void sha256_init_state(Sha256State *s, bool is224) {
    s->bitcount = 0;
    s->buflen = 0;
    s->is224 = is224;
    if (is224) {
        uint32_t iv[8] = {0xc1059ed8,0x367cd507,0x3070dd17,0xf70e5939,0xffc00b31,0x68581511,0x64f98fa7,0xbefa4fa4};
        memcpy(s->state, iv, sizeof(iv));
    } else {
        uint32_t iv[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
        memcpy(s->state, iv, sizeof(iv));
    }
}

void sha256_feed(Sha256State *s, const uint8_t *in, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        s->buffer[s->buflen++] = in[i];
        if (s->buflen == 64) {
            sha256_transform(s->state, s->buffer);
            s->bitcount += 512;
            s->buflen = 0;
        }
    }
}

void sha256_done(Sha256State *s, uint8_t out[32]) {
    uint64_t total_bits = s->bitcount + s->buflen * 8;
    s->buffer[s->buflen++] = 0x80;
    if (s->buflen > 56) {
        while (s->buflen < 64) s->buffer[s->buflen++] = 0;
        sha256_transform(s->state, s->buffer);
        s->buflen = 0;
    }
    while (s->buflen < 56) s->buffer[s->buflen++] = 0;
    for (int i = 7; i >= 0; --i) s->buffer[s->buflen++] = (uint8_t)((total_bits >> (i * 8)) & 0xff);
    sha256_transform(s->state, s->buffer);
    int words = s->is224 ? 7 : 8;
    for (int i = 0; i < words; ++i) {
        out[i*4+0] = (uint8_t)(s->state[i] >> 24);
        out[i*4+1] = (uint8_t)(s->state[i] >> 16);
        out[i*4+2] = (uint8_t)(s->state[i] >> 8);
        out[i*4+3] = (uint8_t)(s->state[i]);
    }
}

/* ---------------- Portable SHA-1 (used by TOTP & WPA PBKDF2) ---------------- */

void sha1_oneshot(const uint8_t *msg, size_t len, uint8_t out[20]) {
    uint32_t h0=0x67452301, h1=0xEFCDAB89, h2=0x98BADCFE, h3=0x10325476, h4=0xC3D2E1F0;
    uint64_t bitlen = (uint64_t)len * 8;
    std::vector<uint8_t> padded(msg, msg + len);
    padded.push_back(0x80);
    while ((padded.size() % 64) != 56) padded.push_back(0);
    for (int i = 7; i >= 0; --i) padded.push_back((uint8_t)((bitlen >> (i * 8)) & 0xff));

    for (size_t off = 0; off < padded.size(); off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = ((uint32_t)padded[off+i*4]<<24)|((uint32_t)padded[off+i*4+1]<<16)|
                   ((uint32_t)padded[off+i*4+2]<<8)|(uint32_t)padded[off+i*4+3];
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl32(w[i-3]^w[i-8]^w[i-14]^w[i-16], 1);
        uint32_t a=h0,b=h1,c=h2,d=h3,e=h4;
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t tmp = rotl32(a, 5) + f + e + k + w[i];
            e=d; d=c; c=rotl32(b, 30); b=a; a=tmp;
        }
        h0+=a; h1+=b; h2+=c; h3+=d; h4+=e;
    }
    uint32_t hs[5] = {h0,h1,h2,h3,h4};
    for (int i = 0; i < 5; ++i) {
        out[i*4+0]=(uint8_t)(hs[i]>>24); out[i*4+1]=(uint8_t)(hs[i]>>16);
        out[i*4+2]=(uint8_t)(hs[i]>>8);  out[i*4+3]=(uint8_t)hs[i];
    }
}

/* ---------------- Portable MD5 ---------------- */

void md5_oneshot(const uint8_t *msg, size_t len, uint8_t out[16]) {
    static const uint32_t s[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22, 5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23, 6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
    };
    static const uint32_t K[64] = {
        0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
        0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
        0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
        0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
        0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
        0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
        0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
        0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391
    };
    uint32_t a0=0x67452301, b0=0xefcdab89, c0=0x98badcfe, d0=0x10325476;
    uint64_t bitlen = (uint64_t)len * 8;
    std::vector<uint8_t> padded(msg, msg + len);
    padded.push_back(0x80);
    while ((padded.size() % 64) != 56) padded.push_back(0);
    for (int i = 0; i < 8; ++i) padded.push_back((uint8_t)((bitlen >> (i * 8)) & 0xff));

    for (size_t off = 0; off < padded.size(); off += 64) {
        uint32_t M[16];
        for (int i = 0; i < 16; ++i) {
            M[i] = (uint32_t)padded[off+i*4] | ((uint32_t)padded[off+i*4+1]<<8) |
                   ((uint32_t)padded[off+i*4+2]<<16) | ((uint32_t)padded[off+i*4+3]<<24);
        }
        uint32_t A=a0, B=b0, C=c0, D=d0;
        for (int i = 0; i < 64; ++i) {
            uint32_t F, g;
            if (i < 16) { F = (B & C) | ((~B) & D); g = i; }
            else if (i < 32) { F = (D & B) | ((~D) & C); g = (5*i + 1) % 16; }
            else if (i < 48) { F = B ^ C ^ D; g = (3*i + 5) % 16; }
            else { F = C ^ (B | (~D)); g = (7*i) % 16; }
            F = F + A + K[i] + M[g];
            A = D; D = C; C = B; B = B + rotl32(F, s[i]);
        }
        a0+=A; b0+=B; c0+=C; d0+=D;
    }
    uint32_t hs[4] = {a0,b0,c0,d0};
    for (int i = 0; i < 4; ++i) {
        out[i*4+0]=(uint8_t)hs[i]; out[i*4+1]=(uint8_t)(hs[i]>>8);
        out[i*4+2]=(uint8_t)(hs[i]>>16); out[i*4+3]=(uint8_t)(hs[i]>>24);
    }
}

size_t hash_for_type(mbedtls_md_type_t t, const uint8_t *in, size_t len, uint8_t out[32]) {
    if (t == MBEDTLS_MD_MD5) {
        md5_oneshot(in, len, out);
        return 16;
    }
    if (t == MBEDTLS_MD_SHA1) {
        sha1_oneshot(in, len, out);
        return 20;
    }
    Sha256State st;
    sha256_init_state(&st, t == MBEDTLS_MD_SHA224);
    sha256_feed(&st, in, len);
    sha256_done(&st, out);
    return t == MBEDTLS_MD_SHA224 ? 28 : 32;
}

void hmac_compute(
    mbedtls_md_type_t t,
    const uint8_t *key,
    size_t keylen,
    const uint8_t *msg,
    size_t msglen,
    uint8_t *out
) {
    uint8_t kblock[64];
    memset(kblock, 0, sizeof(kblock));
    if (keylen > 64) {
        uint8_t kh[32];
        size_t hlen = hash_for_type(t, key, keylen, kh);
        memcpy(kblock, kh, hlen);
    } else if (key && keylen > 0) {
        memcpy(kblock, key, keylen);
    }
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) {
        ipad[i] = kblock[i] ^ 0x36;
        opad[i] = kblock[i] ^ 0x5c;
    }
    std::vector<uint8_t> inner(ipad, ipad + 64);
    if (msg && msglen > 0) inner.insert(inner.end(), msg, msg + msglen);
    uint8_t ih[32];
    size_t hlen = hash_for_type(t, inner.data(), inner.size(), ih);

    std::vector<uint8_t> outer(opad, opad + 64);
    outer.insert(outer.end(), ih, ih + hlen);
    uint8_t oh[32];
    hash_for_type(t, outer.data(), outer.size(), oh);
    memcpy(out, oh, hlen);
}

void fill_random(uint8_t *out, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        out[i] = (uint8_t)(rand() & 0xff);
    }
}

} // namespace

extern "C" {

void mbedtls_aes_init(mbedtls_aes_context *ctx) { if (ctx) memset(ctx, 0, sizeof(*ctx)); }
void mbedtls_aes_free(mbedtls_aes_context *ctx) { if (ctx) memset(ctx, 0, sizeof(*ctx)); }

int mbedtls_aes_setkey_enc(mbedtls_aes_context *ctx, const unsigned char *key, unsigned int keybits) {
    if (!ctx || !key || (keybits != 128 && keybits != 192 && keybits != 256)) return -1;
    memcpy(ctx->key, key, keybits / 8);
    ctx->keybits = keybits;
    return 0;
}

int mbedtls_aes_setkey_dec(mbedtls_aes_context *ctx, const unsigned char *key, unsigned int keybits) {
    return mbedtls_aes_setkey_enc(ctx, key, keybits);
}

int mbedtls_aes_crypt_ecb(mbedtls_aes_context *ctx, int mode, const unsigned char input[16], unsigned char output[16]) {
    if (!ctx || !input || !output) return -1;
    uint8_t rk[240];
    int nr = aes_expand_key(ctx->key, ctx->keybits, rk);
    if (mode == MBEDTLS_AES_ENCRYPT) aes_encrypt_block(input, output, rk, nr);
    else aes_decrypt_block(input, output, rk, nr);
    return 0;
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
    uint8_t rk[240];
    int nr = aes_expand_key(ctx->key, ctx->keybits, rk);
    uint8_t cur_iv[16];
    memcpy(cur_iv, iv, 16);
    for (size_t off = 0; off < length; off += 16) {
        if (mode == MBEDTLS_AES_ENCRYPT) {
            uint8_t blk[16];
            for (int i = 0; i < 16; ++i) blk[i] = input[off + i] ^ cur_iv[i];
            aes_encrypt_block(blk, output + off, rk, nr);
            memcpy(cur_iv, output + off, 16);
        } else {
            uint8_t next_iv[16], dec[16];
            memcpy(next_iv, input + off, 16);
            aes_decrypt_block(input + off, dec, rk, nr);
            for (int i = 0; i < 16; ++i) output[off + i] = dec[i] ^ cur_iv[i];
            memcpy(cur_iv, next_iv, 16);
        }
    }
    memcpy(iv, cur_iv, 16);
    return 0;
}

void mbedtls_sha256_init(mbedtls_sha256_context *ctx) { if (ctx) ctx->evp = new Sha256State(); }
void mbedtls_sha256_free(mbedtls_sha256_context *ctx) {
    if (ctx && ctx->evp) { delete static_cast<Sha256State *>(ctx->evp); ctx->evp = nullptr; }
}
int mbedtls_sha256_starts(mbedtls_sha256_context *ctx, int is224) {
    if (!ctx) return -1;
    if (!ctx->evp) ctx->evp = new Sha256State();
    sha256_init_state(static_cast<Sha256State *>(ctx->evp), is224 != 0);
    return 0;
}
int mbedtls_sha256_starts_ret(mbedtls_sha256_context *ctx, int is224) { return mbedtls_sha256_starts(ctx, is224); }
int mbedtls_sha256_update(mbedtls_sha256_context *ctx, const unsigned char *input, size_t ilen) {
    if (!ctx || !ctx->evp) return -1;
    if (input && ilen > 0) sha256_feed(static_cast<Sha256State *>(ctx->evp), input, ilen);
    return 0;
}
int mbedtls_sha256_update_ret(mbedtls_sha256_context *ctx, const unsigned char *input, size_t ilen) {
    return mbedtls_sha256_update(ctx, input, ilen);
}
int mbedtls_sha256_finish(mbedtls_sha256_context *ctx, unsigned char output[32]) {
    if (!ctx || !ctx->evp || !output) return -1;
    sha256_done(static_cast<Sha256State *>(ctx->evp), output);
    return 0;
}
int mbedtls_sha256_finish_ret(mbedtls_sha256_context *ctx, unsigned char output[32]) {
    return mbedtls_sha256_finish(ctx, output);
}
int mbedtls_sha256(const unsigned char *input, size_t ilen, unsigned char output[32], int is224) {
    Sha256State st;
    sha256_init_state(&st, is224 != 0);
    if (input && ilen > 0) sha256_feed(&st, input, ilen);
    sha256_done(&st, output);
    return 0;
}
int mbedtls_sha256_ret(const unsigned char *input, size_t ilen, unsigned char output[32], int is224) {
    return mbedtls_sha256(input, ilen, output, is224);
}

static const mbedtls_md_info_t kMdSha1{MBEDTLS_MD_SHA1};
static const mbedtls_md_info_t kMdSha256{MBEDTLS_MD_SHA256};
static const mbedtls_md_info_t kMdMd5{MBEDTLS_MD_MD5};

const mbedtls_md_info_t *mbedtls_md_info_from_type(mbedtls_md_type_t md_type) {
    if (md_type == MBEDTLS_MD_SHA1) return &kMdSha1;
    if (md_type == MBEDTLS_MD_MD5) return &kMdMd5;
    return &kMdSha256;
}

struct HmacAccum {
    std::vector<uint8_t> key;
    std::vector<uint8_t> buf;
};

void mbedtls_md_init(mbedtls_md_context_t *ctx) { if (ctx) { ctx->type = MBEDTLS_MD_SHA256; ctx->hmac_ctx = nullptr; } }
void mbedtls_md_free(mbedtls_md_context_t *ctx) {
    if (ctx && ctx->hmac_ctx) { delete static_cast<HmacAccum *>(ctx->hmac_ctx); ctx->hmac_ctx = nullptr; }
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
    hmac_compute(ctx->type, h->key.data(), h->key.size(), h->buf.data(), h->buf.size(), output);
    return 0;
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
    hmac_compute(md_info->type, key, keylen, input, ilen, output);
    return 0;
}

void mbedtls_entropy_init(mbedtls_entropy_context *ctx) { if (ctx) ctx->dummy = 0; }
void mbedtls_entropy_free(mbedtls_entropy_context *ctx) { (void)ctx; }
int mbedtls_entropy_func(void *, unsigned char *output, size_t len) { fill_random(output, len); return 0; }

void mbedtls_ctr_drbg_init(mbedtls_ctr_drbg_context *ctx) { if (ctx) ctx->dummy = 0; }
void mbedtls_ctr_drbg_free(mbedtls_ctr_drbg_context *ctx) { (void)ctx; }
int mbedtls_ctr_drbg_seed(
    mbedtls_ctr_drbg_context *, int (*)(void *, unsigned char *, size_t), void *, const unsigned char *, size_t
) { return 0; }
int mbedtls_ctr_drbg_random(void *, unsigned char *output, size_t output_len) { fill_random(output, output_len); return 0; }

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
int mbedtls_ecp_group_load(mbedtls_ecp_group *grp, int id) { if (!grp) return -1; grp->id = id; return 0; }
int mbedtls_ecp_point_write_binary(
    const mbedtls_ecp_group *, const mbedtls_ecp_point *P, int, size_t *olen, unsigned char *buf, size_t buflen
) {
    if (!P || !olen || !buf || buflen < P->len) return -1;
    memcpy(buf, P->uncompressed, P->len);
    *olen = P->len;
    return 0;
}
void mbedtls_ecdsa_init(mbedtls_ecdsa_context *ctx) { if (ctx) memset(ctx, 0, sizeof(*ctx)); }
void mbedtls_ecdsa_free(mbedtls_ecdsa_context *ctx) { if (ctx) memset(ctx, 0, sizeof(*ctx)); }
int mbedtls_ecdsa_genkey(mbedtls_ecdsa_context *ctx, int, int (*)(void *, unsigned char *, size_t), void *) {
    if (!ctx) return -1;
    fill_random(ctx->d.bytes, 32);
    ctx->Q.uncompressed[0] = 0x04;
    fill_random(ctx->Q.uncompressed + 1, 64);
    ctx->Q.len = 65;
    return 0;
}
int mbedtls_ecdsa_write_signature(
    mbedtls_ecdsa_context *, mbedtls_md_type_t, const unsigned char *hash, size_t hlen,
    unsigned char *sig, size_t sig_size, size_t *slen, int (*)(void *, unsigned char *, size_t), void *
) {
    if (!hash || !sig || !slen || sig_size < 70) return -1;
    sig[0] = 0x30; sig[1] = 68; sig[2] = 0x02; sig[3] = 32;
    memset(sig + 4, 0x42, 32);
    memcpy(sig + 4, hash, std::min<size_t>(32, hlen));
    sig[36] = 0x02; sig[37] = 32;
    memset(sig + 38, 0x24, 32);
    *slen = 70;
    return 0;
}

} // extern "C"
