/* SPDX-License-Identifier: GPL-3.0-only */
/* Independently implemented wire-format helpers for J250F Pronto v3.
 * Reference: Samsung kernel drivers/net/wireless/wcnss/wcnss_wlan.c.
 * No Linux kernel code, MMIO, SMD transport, DMA, or OS ABI dependencies.
 */
#include "wcnss_ctrl.h"

static void put16(uint8_t *p, uint16_t n)
{
    p[0] = (uint8_t)n;
    p[1] = (uint8_t)(n >> 8);
}
static void put32(uint8_t *p, uint32_t n)
{
    put16(p, (uint16_t)n);
    put16(p + 2, (uint16_t)(n >> 16));
}
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
size_t wcnss_ctrl_query(uint32_t type, uint8_t *out, size_t capacity)
{
    if (!out || capacity < WCNSS_CTRL_HEADER_SIZE ||
        (type != WCNSS_CTRL_VERSION_REQ && type != WCNSS_CTRL_BUILD_REQ))
        return 0;
    put32(out, type);
    put32(out + 4, WCNSS_CTRL_HEADER_SIZE);
    return WCNSS_CTRL_HEADER_SIZE;
}
uint32_t wcnss_ctrl_nv_count(size_t stock_nv_size)
{
    size_t bytes, count;
    if (stock_nv_size <= 4u) return 0;
    bytes = stock_nv_size - 4u;
    count = bytes / WCNSS_CTRL_NV_FRAGMENT_SIZE +
            (bytes % WCNSS_CTRL_NV_FRAGMENT_SIZE != 0u);
    /* The reference firmware host uses a 16-bit fragment count. */
    if (count > UINT16_MAX) return 0;
    return (uint32_t)count;
}
int wcnss_ctrl_nv_packet(const uint8_t *stock_nv, size_t stock_nv_size,
                         uint32_t index, int can_receive_calibration,
                         uint8_t *out, size_t capacity, size_t *written)
{
    uint32_t count;
    size_t start, bytes, payload, i;
    uint16_t flags = 0;
    if (!written) return WCNSS_CTRL_INVALID;
    *written = 0;
    count = wcnss_ctrl_nv_count(stock_nv_size);
    if (!stock_nv || !out || !count || index >= count)
        return WCNSS_CTRL_INVALID;
    start = 4u + (size_t)index * WCNSS_CTRL_NV_FRAGMENT_SIZE;
    bytes = stock_nv_size - start;
    payload = bytes > WCNSS_CTRL_NV_FRAGMENT_SIZE ? WCNSS_CTRL_NV_FRAGMENT_SIZE : bytes;
    if (capacity < WCNSS_CTRL_NV_HEADER_SIZE + payload)
        return WCNSS_CTRL_NO_SPACE;
    if (index == count - 1u) {
        flags = 1u;
        if (can_receive_calibration) flags |= 0x8000u;
    }
    put32(out, WCNSS_CTRL_NV_REQ);
    put32(out + 4, (uint32_t)(WCNSS_CTRL_NV_HEADER_SIZE + payload));
    put16(out + 8, (uint16_t)index);
    put16(out + 10, flags);
    put32(out + 12, (uint32_t)payload);
    for (i = 0; i < payload; ++i)
        out[WCNSS_CTRL_NV_HEADER_SIZE + i] = stock_nv[start + i];
    *written = WCNSS_CTRL_NV_HEADER_SIZE + payload;
    return WCNSS_CTRL_OK;
}
int wcnss_ctrl_parse(const uint8_t *packet, size_t length,
                     struct wcnss_ctrl_response *response)
{
    uint32_t type;
    size_t payload;
    if (!response) return WCNSS_CTRL_INVALID;
    response->type = 0;
    response->payload = 0;
    response->payload_size = 0;
    if (!packet || length < WCNSS_CTRL_HEADER_SIZE || length > WCNSS_CTRL_MAX_PACKET ||
        get32(packet + 4) != length) return WCNSS_CTRL_INVALID;
    type = get32(packet);
    payload = length - WCNSS_CTRL_HEADER_SIZE;
    switch (type) {
    case WCNSS_CTRL_VERSION_RSP:
        if (payload != 4u) return WCNSS_CTRL_INVALID;
        break;
    case WCNSS_CTRL_BUILD_RSP:
        if (payload > WCNSS_CTRL_BUILD_MAX) return WCNSS_CTRL_INVALID;
        break;
    case WCNSS_CTRL_NV_RSP:
    case WCNSS_CTRL_CAL_RSP:
        if (payload != 1u) return WCNSS_CTRL_INVALID;
        break;
    case WCNSS_CTRL_CBC_IND:
        if (payload != 0u) return WCNSS_CTRL_INVALID;
        break;
    default:
        return WCNSS_CTRL_UNSUPPORTED;
    }
    response->type = type;
    response->payload = packet + WCNSS_CTRL_HEADER_SIZE;
    response->payload_size = payload;
    return WCNSS_CTRL_OK;
}
