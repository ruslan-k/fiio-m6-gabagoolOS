/* GabagoolOS screen-lock crypto, validation, rate limiting, and serialization.
 * Pure C11 with no Rockbox, LVGL, or OS dependencies.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SLOPPY_LOCK_AUTH_H
#define SLOPPY_LOCK_AUTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum sl_lock_kind {
    SL_LOCK_NONE    = 0,
    SL_LOCK_PIN     = 1,
    SL_LOCK_PATTERN = 2,
};

enum sl_lock_res {
    SL_LK_RES_OK      = 0,
    SL_LK_RES_WRONG   = 1,
    SL_LK_RES_LOCKED  = 2,
    SL_LK_RES_INVALID = 3,
};

#define SL_LOCK_PIN_MIN     4u
#define SL_LOCK_PIN_MAX     8u
#define SL_LOCK_PAT_MIN     4u
#define SL_LOCK_PAT_MAX     9u
#define SL_LOCK_SALT_LEN    16u
#define SL_LOCK_HASH_LEN    32u
#define SL_LOCK_KDF_ROUNDS  8192u
#define SL_LOCK_FILE_SIZE   80u
#define SL_LOCK_MAGIC       "GLK1"
#define SL_LOCK_VERSION     1u

struct sl_lock_store {
    uint8_t  kind;
    uint8_t  secret_len;
    uint8_t  show_pattern;
    uint8_t  delay_idx;
    uint32_t rounds;
    uint32_t fails;
    uint32_t cooldown_rem_s;
    uint32_t cooldown_until_ms; /* runtime only */
    bool     cooldown_active;   /* runtime only */
    uint8_t  salt[SL_LOCK_SALT_LEN];
    uint8_t  hash[SL_LOCK_HASH_LEN];
};

static inline void sl_lk_wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--)
        *v++ = 0;
}

static inline uint32_t sl_lk_rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void sl_lk_wr_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static inline uint32_t sl_lk_rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline void sl_lk_wr_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static inline uint32_t sl_lk_rotr(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static inline void sl_lk_sha256_block(uint32_t st[8], const uint8_t blk[64])
{
    static const uint32_t K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = sl_lk_rd_be32(blk + (size_t)i * 4u);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = sl_lk_rotr(w[i - 15], 7u) ^ sl_lk_rotr(w[i - 15], 18u) ^ (w[i - 15] >> 3u);
        uint32_t s1 = sl_lk_rotr(w[i - 2], 17u) ^ sl_lk_rotr(w[i - 2], 19u) ^ (w[i - 2] >> 10u);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = st[0], b = st[1], c = st[2], d = st[3];
    uint32_t e = st[4], f = st[5], g = st[6], h = st[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = sl_lk_rotr(e, 6u) ^ sl_lk_rotr(e, 11u) ^ sl_lk_rotr(e, 25u);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = sl_lk_rotr(a, 2u) ^ sl_lk_rotr(a, 13u) ^ sl_lk_rotr(a, 22u);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d;
    st[4] += e; st[5] += f; st[6] += g; st[7] += h;
    sl_lk_wipe(w, sizeof w);
}

static inline void sl_lk_sha256(const uint8_t *data, size_t len, uint8_t out[SL_LOCK_HASH_LEN])
{
    uint32_t st[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    uint8_t blk[64];
    size_t off = 0;
    while (off + 64u <= len) {
        sl_lk_sha256_block(st, data + off);
        off += 64u;
    }
    size_t rem = len - off;
    memset(blk, 0, sizeof blk);
    if (rem > 0)
        memcpy(blk, data + off, rem);
    blk[rem] = 0x80u;
    if (rem >= 56u) {
        sl_lk_sha256_block(st, blk);
        memset(blk, 0, sizeof blk);
    }
    uint64_t bits = (uint64_t)len * 8u;
    sl_lk_wr_be32(blk + 56u, (uint32_t)(bits >> 32));
    sl_lk_wr_be32(blk + 60u, (uint32_t)(bits & 0xFFFFFFFFu));
    sl_lk_sha256_block(st, blk);
    for (int i = 0; i < 8; i++)
        sl_lk_wr_be32(out + (size_t)i * 4u, st[i]);
    sl_lk_wipe(blk, sizeof blk);
    sl_lk_wipe(st, sizeof st);
}

static inline bool sl_lk_ct_eq(const uint8_t a[SL_LOCK_HASH_LEN], const uint8_t b[SL_LOCK_HASH_LEN])
{
    uint8_t diff = 0;
    for (size_t i = 0; i < SL_LOCK_HASH_LEN; i++)
        diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

static inline void sl_lk_kdf(uint8_t kind, const uint8_t salt[SL_LOCK_SALT_LEN],
                             const uint8_t *secret, size_t slen,
                             uint32_t rounds, uint8_t out[SL_LOCK_HASH_LEN])
{
    static const uint8_t domain[17] = "GABAGOOL-LOCK-V1";
    uint8_t buf[96];
    size_t capped = slen <= SL_LOCK_PAT_MAX ? slen : SL_LOCK_PAT_MAX;
    memcpy(buf, domain, 16u);
    buf[16] = kind;
    memcpy(buf + 17u, salt, SL_LOCK_SALT_LEN);
    if (capped > 0 && secret)
        memcpy(buf + 33u, secret, capped);
    sl_lk_sha256(buf, 33u + capped, out);

    for (uint32_t r = 0; r < rounds; r++) {
        memcpy(buf, out, SL_LOCK_HASH_LEN);
        memcpy(buf + SL_LOCK_HASH_LEN, salt, SL_LOCK_SALT_LEN);
        if (capped > 0 && secret)
            memcpy(buf + SL_LOCK_HASH_LEN + SL_LOCK_SALT_LEN, secret, capped);
        sl_lk_wr_le32(buf + SL_LOCK_HASH_LEN + SL_LOCK_SALT_LEN + capped, r);
        sl_lk_sha256(buf, SL_LOCK_HASH_LEN + SL_LOCK_SALT_LEN + capped + 4u, out);
    }
    sl_lk_wipe(buf, sizeof buf);
}

static inline bool sl_lk_pin_valid(const uint8_t *digits, size_t len)
{
    if (!digits || len < SL_LOCK_PIN_MIN || len > SL_LOCK_PIN_MAX)
        return false;
    for (size_t i = 0; i < len; i++) {
        if (digits[i] < '0' || digits[i] > '9')
            return false;
    }
    return true;
}

static inline int sl_lk_pattern_mid(int a, int b)
{
    if (a == b || a < 0 || a > 8 || b < 0 || b > 8)
        return -1;
    int ar = a / 3, ac = a % 3;
    int br = b / 3, bc = b % 3;
    if (((ar + br) % 2 == 0) && ((ac + bc) % 2 == 0))
        return (a + b) / 2;
    return -1;
}

static inline bool sl_lk_pattern_has(const uint8_t *seq, size_t len, int node)
{
    for (size_t i = 0; i < len; i++) {
        if ((int)seq[i] == node)
            return true;
    }
    return false;
}

static inline bool sl_lk_pattern_add(uint8_t seq[SL_LOCK_PAT_MAX], uint8_t *len, int node)
{
    if (!seq || !len || node < 0 || node > 8)
        return false;
    if (*len >= SL_LOCK_PAT_MAX || sl_lk_pattern_has(seq, *len, node))
        return false;
    if (*len > 0) {
        int mid = sl_lk_pattern_mid((int)seq[*len - 1u], node);
        if (mid >= 0 && !sl_lk_pattern_has(seq, *len, mid)) {
            if (*len + 1u >= SL_LOCK_PAT_MAX)
                return false;
            seq[(*len)++] = (uint8_t)mid;
        }
    }
    seq[(*len)++] = (uint8_t)node;
    return true;
}

static inline bool sl_lk_pattern_valid(const uint8_t *seq, size_t len)
{
    if (!seq || len < SL_LOCK_PAT_MIN || len > SL_LOCK_PAT_MAX)
        return false;
    for (size_t i = 0; i < len; i++) {
        int cur = (int)seq[i];
        if (cur < 0 || cur > 8)
            return false;
        if (sl_lk_pattern_has(seq, i, cur))
            return false;
        if (i > 0) {
            int mid = sl_lk_pattern_mid((int)seq[i - 1u], cur);
            if (mid >= 0 && !sl_lk_pattern_has(seq, i, mid))
                return false;
        }
    }
    return true;
}

static inline bool sl_lk_secret_valid(uint8_t kind, const uint8_t *secret, size_t slen)
{
    if (kind == SL_LOCK_PIN)
        return sl_lk_pin_valid(secret, slen);
    if (kind == SL_LOCK_PATTERN)
        return sl_lk_pattern_valid(secret, slen);
    return false;
}

static inline uint32_t sl_lk_delay_ms(uint8_t delay_idx)
{
    if (delay_idx == 1u) return 60000u;
    if (delay_idx == 2u) return 300000u;
    return 0u;
}

static inline uint32_t sl_lk_cooldown_for_fails(uint32_t fails)
{
    if (fails >= 10u) return 300u;
    if (fails >= 8u)  return 60u;
    if (fails >= 5u)  return 30u;
    return 0u;
}

static inline uint32_t sl_lk_cooldown_left_s(struct sl_lock_store *st, uint32_t now_ms)
{
    if (!st || !st->cooldown_active)
        return 0u;
    int32_t rem_ms = (int32_t)(st->cooldown_until_ms - now_ms);
    if (rem_ms <= 0) {
        st->cooldown_active = false;
        st->cooldown_rem_s = 0u;
        return 0u;
    }
    uint32_t s = ((uint32_t)rem_ms + 999u) / 1000u;
    st->cooldown_rem_s = s;
    return s;
}

static inline void sl_lk_clear(struct sl_lock_store *st)
{
    if (st)
        sl_lk_wipe(st, sizeof *st);
}

static inline bool sl_lk_set_secret(struct sl_lock_store *st, uint8_t kind,
                                    const uint8_t *secret, size_t slen,
                                    const uint8_t salt[SL_LOCK_SALT_LEN],
                                    uint8_t show_pattern, uint8_t delay_idx)
{
    if (!st || !salt || !sl_lk_secret_valid(kind, secret, slen))
        return false;
    sl_lk_clear(st);
    st->kind = kind;
    st->secret_len = (uint8_t)slen;
    st->show_pattern = show_pattern ? 1u : 0u;
    st->delay_idx = delay_idx <= 2u ? delay_idx : 0u;
    st->rounds = SL_LOCK_KDF_ROUNDS;
    st->fails = 0u;
    st->cooldown_rem_s = 0u;
    st->cooldown_active = false;
    memcpy(st->salt, salt, SL_LOCK_SALT_LEN);
    sl_lk_kdf(kind, st->salt, secret, slen, st->rounds, st->hash);
    return true;
}

static inline enum sl_lock_res sl_lk_verify(struct sl_lock_store *st,
                                            const uint8_t *secret, size_t slen,
                                            uint32_t now_ms, bool *persist_out)
{
    if (persist_out)
        *persist_out = false;
    if (!st || st->kind == SL_LOCK_NONE)
        return SL_LK_RES_INVALID;
    if (sl_lk_cooldown_left_s(st, now_ms) > 0u)
        return SL_LK_RES_LOCKED;
    if (!sl_lk_secret_valid(st->kind, secret, slen))
        return SL_LK_RES_INVALID;

    uint8_t cand[SL_LOCK_HASH_LEN];
    sl_lk_kdf(st->kind, st->salt, secret, slen, st->rounds, cand);
    bool match = (slen == st->secret_len) && sl_lk_ct_eq(cand, st->hash);
    sl_lk_wipe(cand, sizeof cand);

    if (match) {
        bool had_fails = (st->fails > 0u || st->cooldown_rem_s > 0u || st->cooldown_active);
        st->fails = 0u;
        st->cooldown_rem_s = 0u;
        st->cooldown_active = false;
        st->cooldown_until_ms = 0u;
        if (persist_out)
            *persist_out = had_fails;
        return SL_LK_RES_OK;
    }

    if (st->fails < UINT32_MAX)
        st->fails++;
    uint32_t cd = sl_lk_cooldown_for_fails(st->fails);
    if (cd > 0u) {
        st->cooldown_rem_s = cd;
        st->cooldown_until_ms = now_ms + cd * 1000u;
        st->cooldown_active = true;
    }
    if (persist_out)
        *persist_out = true;
    return SL_LK_RES_WRONG;
}

static inline void sl_lk_pack(const struct sl_lock_store *st, uint32_t now_ms,
                              uint8_t out[SL_LOCK_FILE_SIZE])
{
    memset(out, 0, SL_LOCK_FILE_SIZE);
    if (!st)
        return;
    uint32_t rem_s = 0u;
    if (st->cooldown_active) {
        int32_t rem_ms = (int32_t)(st->cooldown_until_ms - now_ms);
        if (rem_ms > 0)
            rem_s = ((uint32_t)rem_ms + 999u) / 1000u;
    } else {
        rem_s = st->cooldown_rem_s;
    }

    memcpy(out, SL_LOCK_MAGIC, 4u);
    out[4] = SL_LOCK_VERSION;
    out[5] = st->kind;
    out[6] = st->secret_len;
    out[7] = (uint8_t)((st->show_pattern ? 1u : 0u) | ((st->delay_idx & 3u) << 1));
    sl_lk_wr_le32(out + 8u, st->rounds);
    sl_lk_wr_le32(out + 12u, st->fails);
    sl_lk_wr_le32(out + 16u, rem_s);
    /* out[20..23] reserved 0 */
    memcpy(out + 24u, st->salt, SL_LOCK_SALT_LEN);
    memcpy(out + 40u, st->hash, SL_LOCK_HASH_LEN);

    uint8_t sum[SL_LOCK_HASH_LEN];
    sl_lk_sha256(out, 72u, sum);
    memcpy(out + 72u, sum, 8u);
    sl_lk_wipe(sum, sizeof sum);
}

static inline bool sl_lk_unpack(struct sl_lock_store *st, const uint8_t *buf,
                                size_t len, uint32_t now_ms)
{
    if (!st || !buf || len != SL_LOCK_FILE_SIZE)
        return false;
    if (memcmp(buf, SL_LOCK_MAGIC, 4u) != 0 || buf[4] != SL_LOCK_VERSION)
        return false;

    uint8_t sum[SL_LOCK_HASH_LEN];
    sl_lk_sha256(buf, 72u, sum);
    uint8_t diff = 0;
    for (size_t i = 0; i < 8u; i++)
        diff |= (uint8_t)(sum[i] ^ buf[72u + i]);
    sl_lk_wipe(sum, sizeof sum);
    if (diff != 0)
        return false;

    uint8_t kind = buf[5];
    uint8_t slen = buf[6];
    uint8_t flags = buf[7];
    uint32_t rounds = sl_lk_rd_le32(buf + 8u);
    uint32_t fails = sl_lk_rd_le32(buf + 12u);
    uint32_t rem_s = sl_lk_rd_le32(buf + 16u);
    uint8_t delay_idx = (uint8_t)((flags >> 1) & 3u);

    if (kind == SL_LOCK_PIN) {
        if (slen < SL_LOCK_PIN_MIN || slen > SL_LOCK_PIN_MAX)
            return false;
    } else if (kind == SL_LOCK_PATTERN) {
        if (slen < SL_LOCK_PAT_MIN || slen > SL_LOCK_PAT_MAX)
            return false;
    } else {
        return false;
    }
    if (rounds < 1u || rounds > 65536u || delay_idx > 2u || rem_s > 3600u)
        return false;

    sl_lk_clear(st);
    st->kind = kind;
    st->secret_len = slen;
    st->show_pattern = (flags & 1u) ? 1u : 0u;
    st->delay_idx = delay_idx;
    st->rounds = rounds;
    st->fails = fails;
    st->cooldown_rem_s = rem_s;
    if (rem_s > 0u) {
        st->cooldown_active = true;
        st->cooldown_until_ms = now_ms + rem_s * 1000u;
    }
    memcpy(st->salt, buf + 24u, SL_LOCK_SALT_LEN);
    memcpy(st->hash, buf + 40u, SL_LOCK_HASH_LEN);
    return true;
}

#endif /* SLOPPY_LOCK_AUTH_H */
