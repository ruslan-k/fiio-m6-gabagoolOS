/*
 * Universal Bluetooth headphone capabilities serializer & clean-room CRC helpers.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "m6_bt_ctl.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void m6_bt_caps_clear(struct m6_bt_caps *c)
{
    if (!c)
        return;
    memset(c, 0, sizeof *c);
    c->anc_cur = -1;
    c->eq_cur = -1;
    c->sleep_vol = -1;
    snprintf(c->upload_state, sizeof c->upload_state, "idle");
}

void m6_bt_caps_set_switch(struct m6_bt_caps *c, const char *id, const char *label, bool val)
{
    if (!c || !id || !id[0])
        return;
    for (int i = 0; i < c->switch_count; i++) {
        if (strcmp(c->switches[i].id, id) == 0) {
            if (label && label[0])
                snprintf(c->switches[i].label, sizeof c->switches[i].label, "%s", label);
            c->switches[i].val = val;
            return;
        }
    }
    if (c->switch_count >= M6_BT_MAX_SWITCHES)
        return;
    struct m6_bt_switch_cap *sw = &c->switches[c->switch_count++];
    snprintf(sw->id, sizeof sw->id, "%s", id);
    snprintf(sw->label, sizeof sw->label, "%s", (label && label[0]) ? label : id);
    sw->val = val;
}

void m6_bt_caps_add_action(struct m6_bt_caps *c, const char *id, const char *label)
{
    if (!c || !id || !id[0])
        return;
    for (int i = 0; i < c->action_count; i++) {
        if (strcmp(c->actions[i].id, id) == 0) {
            if (label && label[0])
                snprintf(c->actions[i].label, sizeof c->actions[i].label, "%s", label);
            return;
        }
    }
    if (c->action_count >= M6_BT_MAX_ACTIONS)
        return;
    struct m6_bt_action_cap *act = &c->actions[c->action_count++];
    snprintf(act->id, sizeof act->id, "%s", id);
    snprintf(act->label, sizeof act->label, "%s", (label && label[0]) ? label : id);
}

static void write_sanitized(FILE *f, const char *key, const char *val)
{
    fprintf(f, "%s=", key);
    if (val) {
        for (const unsigned char *p = (const unsigned char *)val; *p; p++) {
            if (*p >= 0x20u && *p != '\n' && *p != '\r')
                fputc((int)*p, f);
        }
    }
    fputc('\n', f);
}

int m6_bt_caps_write_file(const struct m6_bt_caps *c, const char *path)
{
    if (!path || !path[0])
        return -1;
    if (!c || !c->valid) {
        unlink(path);
        return 0;
    }
    char tmp[180];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0)
        return -1;
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        unlink(tmp);
        return -1;
    }

    write_sanitized(f, "driver", c->driver_id);
    write_sanitized(f, "brand", c->brand);
    write_sanitized(f, "model", c->model);
    write_sanitized(f, "fw", c->fw);
    if (c->anc_modes[0]) {
        write_sanitized(f, "anc_modes", c->anc_modes);
        fprintf(f, "anc_cur=%d\n", c->anc_cur);
    }
    if (c->anc_level_max > c->anc_level_min) {
        write_sanitized(f, "anc_level_label",
                        c->anc_level_label[0] ? c->anc_level_label : "Level");
        fprintf(f, "anc_level=%d\nanc_level_min=%d\nanc_level_max=%d\n",
                c->anc_level, c->anc_level_min, c->anc_level_max);
    }
    if (c->eq_presets[0]) {
        write_sanitized(f, "eq_presets", c->eq_presets);
        fprintf(f, "eq_cur=%d\n", c->eq_cur);
    }
    for (int i = 0; i < c->switch_count; i++) {
        fprintf(f, "sw=%s|%s|%d\n",
                c->switches[i].id, c->switches[i].label, c->switches[i].val ? 1 : 0);
    }
    for (int i = 0; i < c->action_count; i++) {
        fprintf(f, "act=%s|%s\n", c->actions[i].id, c->actions[i].label);
    }
    if (c->sleep_supported) {
        fprintf(f, "sleep=1\n");
        fprintf(f, "sleep_is_a30=%d\n", c->sleep_is_a30 ? 1 : 0);
        fprintf(f, "sleep_mode=%u\n", (unsigned)c->sleep_mode);
        fprintf(f, "sleep_default=%u\n", (unsigned)c->sleep_default);
        fprintf(f, "sleep_vol=%d\n", c->sleep_vol);
        fprintf(f, "sleep_playing=%d\n", c->sleep_playing ? 1 : 0);
        fprintf(f, "sleep_slot=%u\n", (unsigned)c->sleep_slot);
        fprintf(f, "sleep_slot_count=%u\n", (unsigned)c->sleep_slot_count);
        if (c->sleep_slots[0])
            write_sanitized(f, "sleep_slots", c->sleep_slots);
        fprintf(f, "sleep_timer_on=%d\n", c->sleep_timer_on ? 1 : 0);
        fprintf(f, "sleep_timer_min=%u\n", (unsigned)c->sleep_timer_min);
        fprintf(f, "sleep_timer_max=%u\n", (unsigned)c->sleep_timer_max);
        fprintf(f, "sleep_timer_left_s=%u\n", (unsigned)c->sleep_timer_left_s);
        fprintf(f, "sleep_auto_switch=%d\n", c->sleep_auto_switch ? 1 : 0);
        fprintf(f, "sleep_post_action=%u\n", (unsigned)c->sleep_post_action);
        if (c->alarm_max > 0) {
            fprintf(f, "alarm_max=%u\n", (unsigned)c->alarm_max);
            fprintf(f, "alarm_has_vol=%d\n", c->alarm_has_vol ? 1 : 0);
            fprintf(f, "alarm_has_snooze=%d\n", c->alarm_has_snooze ? 1 : 0);
            write_sanitized(f, "alarm_tunes", c->alarm_tunes);
            for (int i = 0; i < M6_BT_MAX_ALARMS && i < (int)c->alarm_max; i++) {
                if (!c->alarms[i].present)
                    continue;
                fprintf(f, "alarm=%u|%d|%u|%u|%u|%u|%u\n",
                        (unsigned)c->alarms[i].id,
                        c->alarms[i].enabled ? 1 : 0,
                        (unsigned)c->alarms[i].minutes,
                        (unsigned)c->alarms[i].days_mask,
                        (unsigned)c->alarms[i].tune,
                        (unsigned)c->alarms[i].volume,
                        (unsigned)c->alarms[i].snooze_min);
            }
        }
        if (c->upload_supported) {
            fprintf(f, "upload_supported=1\n");
            write_sanitized(f, "upload_state",
                            c->upload_state[0] ? c->upload_state : "idle");
            fprintf(f, "upload_pct=%d\n", c->upload_pct);
            if (c->upload_err[0])
                write_sanitized(f, "upload_err", c->upload_err);
        }
    }

    fflush(f);
    fclose(f);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

uint16_t m6_bt_crc16_xmodem(const uint8_t *data, size_t len)
{
    uint16_t crc = 0x0000u;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000u)
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            else
                crc = (uint16_t)(crc << 1);
        }
    }
    return crc;
}

uint16_t m6_bt_crc16_modbus(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 1u)
                crc = (uint16_t)((crc >> 1) ^ 0xA001u);
            else
                crc >>= 1;
        }
    }
    return crc;
}

uint32_t m6_bt_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    uint32_t c = crc ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (c & 1u)
                c = (c >> 1) ^ 0xEDB88320u;
            else
                c >>= 1;
        }
    }
    return c ^ 0xFFFFFFFFu;
}

uint32_t m6_bt_crc32_ieee(const uint8_t *data, size_t len)
{
    return m6_bt_crc32_update(0u, data, len);
}
