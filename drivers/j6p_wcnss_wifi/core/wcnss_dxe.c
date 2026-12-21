/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_dxe.h"

enum {
    DXE_VALID = 1u,
    DXE_TYPE_MASK = 6u,
    DXE_HOST_TO_BMU = 4u,
    DXE_BMU_TO_HOST = 6u,
    DXE_SOURCE_QUEUE = 1u << 5,
    DXE_DESTINATION_QUEUE = 1u << 6,
    DXE_LONG_DESCRIPTOR = 1u << 28,
    DXE_PRONTO_TX_QUEUE = 6u,
    DXE_MAX_TRANSFER = 0x3fffu,
    DXE_RX_BD_SIZE = 76
};

_Static_assert(sizeof(struct wcnss_dxe_descriptor) == 32, "DXE stride");
_Static_assert(offsetof(struct wcnss_dxe_descriptor, next) == 16, "DXE next offset");

int wcnss_dxe_init_ring(struct wcnss_dxe_descriptor *ring, size_t count,
                        uint64_t dma_address)
{
    const unsigned stride = sizeof(*ring);
    if (!ring || count < 2 || !dma_address || dma_address > UINT32_MAX ||
        (dma_address & 3u) || count > (UINT32_MAX + UINT64_C(1) - dma_address) / stride)
        return -1;
    uint32_t base = (uint32_t)dma_address;
    for (size_t index = 0; index < count; ++index) {
        ring[index].control = 0;
        ring[index].transfer_size = 0;
        ring[index].source = 0;
        ring[index].destination = 0;
        ring[index].next = index + 1 == count ? base : base + (uint32_t)(index + 1) * stride;
        for (unsigned word = 0; word < 3; ++word)
            ring[index].reserved[word] = 0;
    }
    return 0;
}

int wcnss_dxe_prepare_tx(struct wcnss_dxe_descriptor *descriptor,
                         uint64_t buffer_dma, uint32_t bytes, uint32_t control)
{
    if (!descriptor || !descriptor->next || (descriptor->control & DXE_VALID) ||
        !buffer_dma || buffer_dma > UINT32_MAX ||
        !bytes || bytes > DXE_MAX_TRANSFER || bytes - 1 > UINT32_MAX - buffer_dma ||
        (control & (DXE_VALID | DXE_LONG_DESCRIPTOR | DXE_TYPE_MASK)) != DXE_HOST_TO_BMU ||
        !(control & DXE_DESTINATION_QUEUE))
        return -1;
    descriptor->source = (uint32_t)buffer_dma;
    descriptor->destination = DXE_PRONTO_TX_QUEUE;
    descriptor->transfer_size = bytes;
    descriptor->control = control;
    return 0;
}

int wcnss_dxe_prepare_rx(struct wcnss_dxe_descriptor *descriptor,
                         uint64_t buffer_dma, uint32_t capacity,
                         unsigned channel, uint32_t control)
{
    unsigned queue;
    switch (channel) {
    case 1: queue = 11; break;
    case 3: queue = 4; break;
    default: return -1;
    }
    if (!descriptor || !descriptor->next || (descriptor->control & DXE_VALID) ||
        !buffer_dma || buffer_dma > UINT32_MAX ||
        !capacity || capacity > DXE_MAX_TRANSFER ||
        capacity - 1 > UINT32_MAX - buffer_dma ||
        (control & (DXE_VALID | DXE_LONG_DESCRIPTOR | DXE_TYPE_MASK)) != DXE_BMU_TO_HOST ||
        !(control & DXE_SOURCE_QUEUE) || (control & DXE_DESTINATION_QUEUE))
        return -1;
    descriptor->source = queue;
    descriptor->destination = (uint32_t)buffer_dma;
    descriptor->transfer_size = capacity;
    descriptor->control = control;
    return 0;
}

static uint32_t read_be32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | bytes[3];
}

int wcnss_dxe_rx_mpdu(const uint8_t *buffer, size_t bytes,
                      struct wcnss_dxe_mpdu *mpdu)
{
    if (!mpdu || !buffer || bytes < DXE_RX_BD_SIZE)
        return -1;
    uint32_t offsets = read_be32(buffer + 12);
    uint32_t length_flags = read_be32(buffer + 16);
    size_t length = length_flags >> 16;
    size_t header_size = offsets >> 24;
    size_t header = (offsets >> 16) & 255;
    size_t payload = (offsets >> 7) & 511;
    if ((length_flags & 1u) || header < DXE_RX_BD_SIZE ||
        header_size < 10 || header_size > length ||
        header > bytes || header_size > bytes - header ||
        payload < header + header_size || payload > bytes ||
        length - header_size > bytes - payload)
        return -1;
    mpdu->header = buffer + header;
    mpdu->payload = buffer + payload;
    mpdu->header_size = header_size;
    mpdu->payload_size = length - header_size;
    return 0;
}
