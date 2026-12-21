/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_CFG_H
#define J250F_WCNSS_CFG_H

#include <stddef.h>
#include <stdint.h>

struct wcnss_cfg {
    const uint8_t *controls;
    const uint8_t *integers;
    const uint8_t *strings;
    uint32_t control_count;
    uint32_t integer_count;
    uint32_t string_bytes;
};

int wcnss_cfg_open(struct wcnss_cfg *cfg, const uint8_t *file, size_t length);
int wcnss_cfg_integer(const struct wcnss_cfg *cfg, uint32_t id, uint32_t *value);
int wcnss_cfg_string(const struct wcnss_cfg *cfg, uint32_t id,
                     uint8_t *out, size_t capacity, size_t *written);

#endif
