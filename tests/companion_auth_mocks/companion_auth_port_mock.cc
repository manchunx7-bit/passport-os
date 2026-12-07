// Host implementation of companion_auth_port.h: portable SHA-256/HMAC and
// X25519 (TweetNaCl-style field arithmetic), deterministic random and an
// in-memory store with fault injection.
#include "companion_auth_port_mock.h"

#include <cstring>
#include <vector>

namespace {

uint64_t s_rng = 0x9E3779B97F4A7C15ULL;
std::vector<uint8_t> s_store;
bool s_has_store = false;
bool s_fail_save = false;

// ---- SHA-256 ----
struct Sha256 {
    uint32_t h[8];
    uint8_t buf[64];
    size_t buf_len;
    uint64_t total;
};

constexpr uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void sha_block(Sha256 &c, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (uint32_t(p[4 * i]) << 24) | (uint32_t(p[4 * i + 1]) << 16) |
               (uint32_t(p[4 * i + 2]) << 8) | uint32_t(p[4 * i + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c.h[0], b = c.h[1], cc = c.h[2], d = c.h[3];
    uint32_t e = c.h[4], f = c.h[5], g = c.h[6], h = c.h[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const uint32_t ch = (e & f) ^ (~e & g);
        const uint32_t t1 = h + s1 + ch + kK[i] + w[i];
        const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        const uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c.h[0] += a; c.h[1] += b; c.h[2] += cc; c.h[3] += d;
    c.h[4] += e; c.h[5] += f; c.h[6] += g; c.h[7] += h;
}

void sha_init(Sha256 &c) {
    static const uint32_t kInit[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::memcpy(c.h, kInit, sizeof(kInit));
    c.buf_len = 0;
    c.total = 0;
}

void sha_update(Sha256 &c, const uint8_t *p, size_t n) {
    c.total += n;
    while (n) {
        const size_t take = std::min(n, sizeof(c.buf) - c.buf_len);
        std::memcpy(c.buf + c.buf_len, p, take);
        c.buf_len += take;
        p += take;
        n -= take;
        if (c.buf_len == 64) {
            sha_block(c, c.buf);
            c.buf_len = 0;
        }
    }
}

void sha_final(Sha256 &c, uint8_t out[32]) {
    const uint64_t bits = c.total * 8;
    const uint8_t pad = 0x80;
    sha_update(c, &pad, 1);
    const uint8_t zero = 0;
    while (c.buf_len != 56) sha_update(c, &zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> (56 - 8 * i));
    sha_update(c, len, 8);
    for (int i = 0; i < 8; ++i) {
        out[4 * i] = uint8_t(c.h[i] >> 24);
        out[4 * i + 1] = uint8_t(c.h[i] >> 16);
        out[4 * i + 2] = uint8_t(c.h[i] >> 8);
        out[4 * i + 3] = uint8_t(c.h[i]);
    }
}

// ---- X25519 ----
typedef int64_t gf[16];
const gf k121665 = {0xDB41, 1};

void car(int64_t *o) {
    for (int i = 0; i < 16; ++i) {
        o[i] += (int64_t(1) << 16);
        const int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * 65536;
    }
}

void sel(int64_t *p, int64_t *q, int b) {
    const int64_t c = ~(int64_t(b) - 1);
    for (int i = 0; i < 16; ++i) {
        const int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void pack(uint8_t *o, const int64_t *n) {
    gf m, t;
    for (int i = 0; i < 16; ++i) t[i] = n[i];
    car(t); car(t); car(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int b = int((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) {
        o[2 * i] = uint8_t(t[i] & 0xff);
        o[2 * i + 1] = uint8_t(t[i] >> 8);
    }
}

void unpack(int64_t *o, const uint8_t *n) {
    for (int i = 0; i < 16; ++i) o[i] = n[2 * i] + (int64_t(n[2 * i + 1]) << 8);
    o[15] &= 0x7fff;
}

void fadd(int64_t *o, const int64_t *a, const int64_t *b) { for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i]; }
void fsub(int64_t *o, const int64_t *a, const int64_t *b) { for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i]; }

void fmul(int64_t *o, const int64_t *a, const int64_t *b) {
    int64_t t[31] = {};
    for (int i = 0; i < 16; ++i)
        for (int j = 0; j < 16; ++j) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i) o[i] = t[i];
    car(o);
    car(o);
}

void finv(int64_t *o, const int64_t *in) {
    gf c;
    for (int i = 0; i < 16; ++i) c[i] = in[i];
    for (int a = 253; a >= 0; --a) {
        fmul(c, c, c);
        if (a != 2 && a != 4) fmul(c, c, in);
    }
    for (int i = 0; i < 16; ++i) o[i] = c[i];
}

void scalarmult(uint8_t *q, const uint8_t *n, const uint8_t *p) {
    uint8_t z[32];
    int64_t x[80];
    gf a, b, c, d, e, f;
    for (int i = 0; i < 31; ++i) z[i] = n[i];
    z[31] = uint8_t((n[31] & 127) | 64);
    z[0] &= 248;
    unpack(x, p);
    for (int i = 0; i < 16; ++i) {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        const int r = (z[i >> 3] >> (i & 7)) & 1;
        sel(a, b, r);
        sel(c, d, r);
        fadd(e, a, c);
        fsub(a, a, c);
        fadd(c, b, d);
        fsub(b, b, d);
        fmul(d, e, e);
        fmul(f, a, a);
        fmul(a, c, a);
        fmul(c, b, e);
        fadd(e, a, c);
        fsub(a, a, c);
        fmul(b, a, a);
        fsub(c, d, f);
        fmul(a, c, k121665);
        fadd(a, a, d);
        fmul(c, c, a);
        fmul(a, d, f);
        fmul(d, b, x);
        fmul(b, e, e);
        sel(a, b, r);
        sel(c, d, r);
    }
    for (int i = 0; i < 16; ++i) {
        x[i + 16] = a[i];
        x[i + 32] = c[i];
    }
    finv(x + 32, x + 32);
    fmul(x + 16, x + 16, x + 32);
    pack(q, x + 16);
}

}  // namespace

void mock_auth_seed(uint64_t seed) { s_rng = seed ? seed : 1; }
void mock_auth_fail_save(bool fail) { s_fail_save = fail; }
void mock_auth_wipe_store() { s_store.clear(); s_has_store = false; }
bool mock_auth_has_store() { return s_has_store; }

void mock_sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
    Sha256 c;
    sha_init(c);
    sha_update(c, data, len);
    sha_final(c, out);
}

bool cauth_random(uint8_t *out, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        s_rng ^= s_rng << 13;
        s_rng ^= s_rng >> 7;
        s_rng ^= s_rng << 17;
        out[i] = uint8_t(s_rng >> 24);
    }
    return true;
}

bool cauth_hmac_sha256(const uint8_t *key, size_t key_len,
                       const CauthPart *parts, size_t n_parts, uint8_t out[32]) {
    uint8_t k[64] = {};
    if (key_len > 64) mock_sha256(key, key_len, k);
    else std::memcpy(k, key, key_len);
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) {
        ipad[i] = uint8_t(k[i] ^ 0x36);
        opad[i] = uint8_t(k[i] ^ 0x5c);
    }
    Sha256 c;
    sha_init(c);
    sha_update(c, ipad, 64);
    for (size_t i = 0; i < n_parts; ++i) {
        sha_update(c, static_cast<const uint8_t *>(parts[i].data), parts[i].len);
    }
    uint8_t inner[32];
    sha_final(c, inner);
    sha_init(c);
    sha_update(c, opad, 64);
    sha_update(c, inner, 32);
    sha_final(c, out);
    return true;
}

bool cauth_x25519(const uint8_t scalar[32], const uint8_t point[32], uint8_t out[32]) {
    scalarmult(out, scalar, point);
    return true;
}

bool cauth_store_load(void *blob, size_t len) {
    if (!s_has_store || s_store.size() != len) return false;
    std::memcpy(blob, s_store.data(), len);
    return true;
}

bool cauth_store_save(const void *blob, size_t len) {
    if (s_fail_save) return false;
    const uint8_t *p = static_cast<const uint8_t *>(blob);
    s_store.assign(p, p + len);
    s_has_store = true;
    return true;
}

bool cauth_store_erase(void) {
    mock_auth_wipe_store();
    return true;
}
