/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_cfg.h"

enum {
    FILE_HEADER = 16,
    SECTION_ENTRY = 12,
    STA_SECTION = 4,
    STA_HEADER = 20,
    CFG_VALID = 0x10000,
    CFG_INTEGER = 0x80000,
    CFG_INDEX_MASK = 0xfff
};

static uint32_t read32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

int wcnss_cfg_open(struct wcnss_cfg *cfg, const uint8_t *file, size_t length)
{
    if (!cfg || !file || length < FILE_HEADER || read32(file + 8) != length)
        return -1;
    uint32_t count = read32(file + 12);
    if (count > (length - FILE_HEADER) / SECTION_ENTRY)
        return -1;
    size_t table_end = FILE_HEADER + count * SECTION_ENTRY;
    for (uint32_t index = 0; index < count; ++index) {
        const uint8_t *entry = file + FILE_HEADER + index * SECTION_ENTRY;
        if (read32(entry) != STA_SECTION)
            continue;
        uint32_t offset = read32(entry + 4);
        uint32_t size = read32(entry + 8);
        if (offset < table_end || offset > length ||
            size < STA_HEADER || size > length - offset)
            return -1;
        const uint8_t *section = file + offset;
        if (read32(section) != 0xbeefbeef || read32(section + 4) != 0xbeefbeef)
            return -1;
        uint32_t controls = read32(section + 8);
        uint32_t integers = read32(section + 12);
        uint32_t strings = read32(section + 16);
        if (!controls || controls > CFG_INDEX_MASK + 1 ||
            integers > CFG_INDEX_MASK + 1 ||
            strings > size ||
            STA_HEADER + 4 * controls + 12 * integers != size - strings)
            return -1;
        cfg->controls = section + STA_HEADER;
        cfg->integers = cfg->controls + 4 * controls;
        cfg->strings = cfg->integers + 12 * integers;
        cfg->control_count = controls;
        cfg->integer_count = integers;
        cfg->string_bytes = strings;
        return 0;
    }
    return -1;
}

int wcnss_cfg_integer(const struct wcnss_cfg *cfg, uint32_t id, uint32_t *value)
{
    if (!cfg || !value || id >= cfg->control_count)
        return -1;
    uint32_t flags = read32(cfg->controls + 4 * id);
    uint32_t index = flags & CFG_INDEX_MASK;
    if ((flags & (CFG_VALID | CFG_INTEGER)) != (CFG_VALID | CFG_INTEGER) ||
        index >= cfg->integer_count)
        return -1;
    *value = read32(cfg->integers + 4 * index);
    return 0;
}

int wcnss_cfg_string(const struct wcnss_cfg *cfg, uint32_t id,
                     uint8_t *out, size_t capacity, size_t *written)
{
    if (!cfg || !out || !written || id >= cfg->control_count)
        return -1;
    *written = 0;
    if ((read32(cfg->controls + 4 * id) & (CFG_VALID | CFG_INTEGER)) != CFG_VALID)
        return -1;
    const uint8_t *record = cfg->strings;
    uint32_t remaining = cfg->string_bytes;
    while (remaining >= 4) {
        uint32_t header = read32(record);
        uint32_t bytes = header & 255;
        uint32_t padded = (bytes + 3) & ~3u;
        if (padded > remaining - 4)
            return -1;
        record += 4;
        if (header >> 16 == id) {
            if (bytes > capacity)
                return -1;
            for (uint32_t index = 0; index < bytes; ++index)
                out[index] = record[index ^ 3u];
            *written = bytes;
            return 0;
        }
        record += padded;
        remaining -= 4 + padded;
    }
    return -1;
}
