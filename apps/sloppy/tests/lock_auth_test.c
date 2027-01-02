/* Host unit test for GabagoolOS screen-lock crypto, validation, serialization,
 * rate limiting, and power-state unlock interception.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../sloppy_lock_auth.h"
#include "../sloppy_power_state.h"

static void to_hex(const uint8_t *in, size_t n, char *out)
{
    static const char hx[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = hx[in[i] >> 4];
        out[i * 2 + 1] = hx[in[i] & 0x0Fu];
    }
    out[n * 2] = '\0';
}

static void test_sha256_nist(void)
{
    uint8_t d[32];
    char hex[65];

    sl_lk_sha256((const uint8_t *)"", 0, d);
    to_hex(d, 32, hex);
    assert(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);

    sl_lk_sha256((const uint8_t *)"abc", 3, d);
    to_hex(d, 32, hex);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    sl_lk_sha256((const uint8_t *)m, strlen(m), d);
    to_hex(d, 32, hex);
    assert(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0);
    printf("  [OK] SHA-256 NIST vectors\n");
}

static void test_kdf_and_ct_eq(void)
{
    uint8_t salt[16] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };
    uint8_t h1[32], h2[32], h3[32];
    const uint8_t sec[4] = { 1, 2, 3, 4 };
    sl_lk_kdf(SL_LOCK_PIN, salt, sec, 4, 16, h1);
    sl_lk_kdf(SL_LOCK_PIN, salt, sec, 4, 16, h2);
    sl_lk_kdf(SL_LOCK_PATTERN, salt, sec, 4, 16, h3);
    assert(sl_lk_ct_eq(h1, h2));
    assert(!sl_lk_ct_eq(h1, h3)); /* domain separation by kind */
    h2[31] ^= 1u;
    assert(!sl_lk_ct_eq(h1, h2));
    printf("  [OK] KDF domain separation & constant-time compare\n");
}

static void test_pin_and_pattern_validation(void)
{
    assert(!sl_lk_pin_valid((const uint8_t *)"123", 3));
    assert(sl_lk_pin_valid((const uint8_t *)"0000", 4));
    assert(sl_lk_pin_valid((const uint8_t *)"12345678", 8));
    assert(!sl_lk_pin_valid((const uint8_t *)"123456789", 9));
    assert(!sl_lk_pin_valid((const uint8_t *)"12a4", 4));

    /* All 8 straight-line midpoint pairs, both directions */
    const int pairs[8][3] = {
        {0, 2, 1}, {3, 5, 4}, {6, 8, 7},
        {0, 6, 3}, {1, 7, 4}, {2, 8, 5},
        {0, 8, 4}, {2, 6, 4},
    };
    for (int i = 0; i < 8; i++) {
        assert(sl_lk_pattern_mid(pairs[i][0], pairs[i][1]) == pairs[i][2]);
        assert(sl_lk_pattern_mid(pairs[i][1], pairs[i][0]) == pairs[i][2]);
        uint8_t seq[9], len = 0;
        assert(sl_lk_pattern_add(seq, &len, pairs[i][0]));
        assert(sl_lk_pattern_add(seq, &len, pairs[i][1]));
        assert(len == 3 && seq[0] == pairs[i][0] && seq[1] == pairs[i][2] && seq[2] == pairs[i][1]);
    }

    /* Knight moves have no midpoint */
    assert(sl_lk_pattern_mid(0, 5) == -1);
    assert(sl_lk_pattern_mid(0, 7) == -1);
    assert(sl_lk_pattern_mid(1, 8) == -1);

    /* Already-visited midpoint is not re-inserted */
    uint8_t seq[9], len = 0;
    assert(sl_lk_pattern_add(seq, &len, 1));
    assert(sl_lk_pattern_add(seq, &len, 0));
    assert(sl_lk_pattern_add(seq, &len, 2));
    assert(len == 3 && seq[0] == 1 && seq[1] == 0 && seq[2] == 2);
    assert(!sl_lk_pattern_add(seq, &len, 2)); /* duplicate rejected */
    assert(sl_lk_pattern_add(seq, &len, 5));
    assert(len == 4 && sl_lk_pattern_valid(seq, len));

    /* Raw unbridged jump 0->2 without prior 1 is invalid */
    const uint8_t bad_jump[4] = { 0, 2, 5, 8 };
    assert(!sl_lk_pattern_valid(bad_jump, 4));
    const uint8_t dup[4] = { 0, 1, 2, 1 };
    assert(!sl_lk_pattern_valid(dup, 4));
    const uint8_t too_short[3] = { 0, 1, 2 };
    assert(!sl_lk_pattern_valid(too_short, 3));
    const uint8_t ok_jump[4] = { 1, 0, 2, 5 };
    assert(sl_lk_pattern_valid(ok_jump, 4));
    printf("  [OK] PIN & Pattern validation + midpoint bridging\n");
}

static void test_pack_unpack_and_rate_limit(void)
{
    uint8_t salt[16] = { 0xA5,0x5A,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E };
    struct sl_lock_store st, rt;
    uint8_t blob[SL_LOCK_FILE_SIZE];
    bool persist = false;

    assert(sl_lk_set_secret(&st, SL_LOCK_PIN, (const uint8_t *)"258046", 6, salt, 1, 2));
    assert(sl_lk_delay_ms(0) == 0u && sl_lk_delay_ms(1) == 60000u && sl_lk_delay_ms(2) == 300000u);

    /* Pack & unpack integrity */
    sl_lk_pack(&st, 1000, blob);
    assert(memcmp(blob, "GLK1", 4) == 0);
    assert(sl_lk_unpack(&rt, blob, sizeof blob, 2000));
    assert(rt.kind == SL_LOCK_PIN && rt.secret_len == 6 && rt.delay_idx == 2);

    /* Bit flip rejected */
    blob[41] ^= 0x01u;
    assert(!sl_lk_unpack(&rt, blob, sizeof blob, 2000));
    blob[41] ^= 0x01u;
    assert(!sl_lk_unpack(&rt, blob, sizeof blob - 1, 2000));

    /* Escalating cooldown: 5->30s, 8->60s, 10->300s */
    uint32_t t = 10000;
    for (int i = 1; i <= 4; i++) {
        assert(sl_lk_verify(&rt, (const uint8_t *)"000000", 6, t, &persist) == SL_LK_RES_WRONG);
        assert(persist && rt.fails == (uint32_t)i);
        assert(sl_lk_cooldown_left_s(&rt, t) == 0u);
    }
    assert(sl_lk_verify(&rt, (const uint8_t *)"000000", 6, t, &persist) == SL_LK_RES_WRONG);
    assert(rt.fails == 5u && sl_lk_cooldown_left_s(&rt, t) == 30u);
    /* During cooldown even correct PIN is rejected as LOCKED */
    assert(sl_lk_verify(&rt, (const uint8_t *)"258046", 6, t + 10000, &persist) == SL_LK_RES_LOCKED);

    /* Persist cooldown across simulated reboot */
    sl_lk_pack(&rt, t + 10000, blob);
    struct sl_lock_store rebooted;
    assert(sl_lk_unpack(&rebooted, blob, sizeof blob, 500));
    assert(sl_lk_cooldown_left_s(&rebooted, 500) == 20u);
    assert(sl_lk_verify(&rebooted, (const uint8_t *)"258046", 6, 500 + 19000, &persist) == SL_LK_RES_LOCKED);

    /* After 20s expires, 6th..8th wrong escalate to 60s */
    uint32_t t2 = 500 + 21000;
    assert(sl_lk_cooldown_left_s(&rebooted, t2) == 0u);
    assert(sl_lk_verify(&rebooted, (const uint8_t *)"111111", 6, t2, &persist) == SL_LK_RES_WRONG); /* 6 -> 30s */
    t2 += 31000;
    assert(sl_lk_verify(&rebooted, (const uint8_t *)"111111", 6, t2, &persist) == SL_LK_RES_WRONG); /* 7 -> 30s */
    t2 += 31000;
    assert(sl_lk_verify(&rebooted, (const uint8_t *)"111111", 6, t2, &persist) == SL_LK_RES_WRONG); /* 8 -> 60s */
    assert(rebooted.fails == 8u && sl_lk_cooldown_left_s(&rebooted, t2) == 60u);
    t2 += 61000;
    assert(sl_lk_verify(&rebooted, (const uint8_t *)"111111", 6, t2, &persist) == SL_LK_RES_WRONG); /* 9 -> 60s */
    t2 += 61000;
    assert(sl_lk_verify(&rebooted, (const uint8_t *)"111111", 6, t2, &persist) == SL_LK_RES_WRONG); /* 10 -> 300s */
    assert(rebooted.fails == 10u && sl_lk_cooldown_left_s(&rebooted, t2) == 300u);

    /* After 300s expires, correct PIN succeeds and resets fails */
    t2 += 301000;
    assert(sl_lk_verify(&rebooted, (const uint8_t *)"258046", 6, t2, &persist) == SL_LK_RES_OK);
    assert(persist && rebooted.fails == 0u && rebooted.cooldown_rem_s == 0u && !rebooted.cooldown_active);

    /* Pattern end-to-end */
    const uint8_t pat[5] = { 0, 1, 2, 4, 6 };
    assert(sl_lk_set_secret(&st, SL_LOCK_PATTERN, pat, 5, salt, 0, 1));
    sl_lk_pack(&st, 0, blob);
    assert(sl_lk_unpack(&rt, blob, sizeof blob, 0));
    assert(rt.kind == SL_LOCK_PATTERN && rt.show_pattern == 0 && rt.delay_idx == 1);
    assert(sl_lk_verify(&rt, pat, 5, 100, &persist) == SL_LK_RES_OK);
    assert(!persist);
    printf("  [OK] GLK1 pack/unpack, tamper check, cooldown escalation & reboot persistence\n");
}

static void test_power_state_auth_hook(void)
{
    struct sl_power_state s;
    sl_power_state_init(&s, 1000);
    s.auth_required = true;
    sl_power_state_set(&s, SL_POWER_LOCKED, 1000);

    /* Upward swipe when auth_required sets unlock_requested without unlocking */
    assert(sl_power_state_touch(&s, true, 240, 600, 1100));
    assert(sl_power_state_touch(&s, false, 240, 300, 1250));
    assert(s.unlock_requested);
    assert(s.mode == SL_POWER_LOCKED);

    /* sl_power_state_set clears unlock_requested */
    sl_power_state_set(&s, SL_POWER_ACTIVE, 1300);
    assert(!s.unlock_requested && s.mode == SL_POWER_ACTIVE);

    /* Without auth_required, swipe unlocks directly */
    s.auth_required = false;
    sl_power_state_set(&s, SL_POWER_LOCKED, 2000);
    assert(sl_power_state_touch(&s, true, 240, 600, 2100));
    assert(sl_power_state_touch(&s, false, 240, 300, 2250));
    assert(!s.unlock_requested && s.mode == SL_POWER_ACTIVE);
    printf("  [OK] Power state auth_required / unlock_requested hook\n");
}

int main(void)
{
    printf("Running screen-lock auth unit tests...\n");
    test_sha256_nist();
    test_kdf_and_ct_eq();
    test_pin_and_pattern_validation();
    test_pack_unpack_and_rate_limit();
    test_power_state_auth_hook();
    printf("ALL lock_auth UNIT TESTS PASSED!\n");
    return 0;
}
