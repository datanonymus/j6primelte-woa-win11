/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_rx.h"

enum {
    RX_VALID = 1u,
    RX_TRANSFER = 6u,
    RX_END_OF_PACKET = 1u << 3,
    RX_SOURCE_QUEUE = 1u << 5,
    RX_PDU_RELEASE = 1u << 8,
    RX_DESCRIPTOR_INTERRUPT = 1u << 17,
    RX_BD_SWAP = 1u << 20,
    DXE_CHANNEL_STOP = 0x14,
    DXE_CHANNEL_ACTIVE = 1u,
    DXE_CHANNEL_BASE = 0x400,
    DXE_CHANNEL_STRIDE = 0x40,
    DXE_STATUS = 4,
    DXE_SOURCE = 12,
    DXE_DESTINATION = 20,
    DXE_NEXT = 28,
    RX_COMMON_CONTROL = RX_TRANSFER | RX_END_OF_PACKET | RX_SOURCE_QUEUE |
                        RX_PDU_RELEASE | RX_DESCRIPTOR_INTERRUPT | RX_BD_SWAP
};

int wcnss_rx_init(struct wcnss_rx_ring *ring,
                  struct wcnss_dxe_descriptor *descriptors, uint64_t descriptor_dma,
                  uint8_t *buffers, uint64_t buffer_dma, size_t count,
                  size_t stride, unsigned channel,
                  void (*barrier)(void *), void *context)
{
    uint32_t control;
    if (channel == 1)
        control = RX_COMMON_CONTROL | (5u << 13) | (6u << 9);
    else if (channel == 3)
        control = RX_COMMON_CONTROL | (6u << 13) | (8u << 9);
    else
        return -1;
    if (!ring || !descriptors || !buffers || !barrier ||
        stride < 2048 || stride > 0x3fff || (stride & 3u) ||
        !buffer_dma || buffer_dma > UINT32_MAX || (buffer_dma & 3u) ||
        count > (UINT32_MAX + UINT64_C(1) - buffer_dma) / stride ||
        wcnss_dxe_init_ring(descriptors, count, descriptor_dma) != 0)
        return -1;
    for (size_t i = 0; i < count; ++i) {
        if (wcnss_dxe_prepare_rx(&descriptors[i], buffer_dma + i * (uint64_t)stride,
                                 (uint32_t)stride, channel, control) != 0)
            return -1;
    }
    barrier(context);
    for (size_t i = 0; i < count; ++i)
        ((volatile struct wcnss_dxe_descriptor *)descriptors)[i].control = control | RX_VALID;
    barrier(context);
    *ring = (struct wcnss_rx_ring){descriptors,buffers,count,stride,0,control,0};
    return 0;
}

int wcnss_rx_start(const struct wcnss_dxe_io *io, const struct wcnss_rx_ring *ring,
                   unsigned channel, uint32_t descriptor_dma)
{
    unsigned queue, priority, threshold;
    if (channel == 1) {
        queue = 11;
        priority = 5;
        threshold = 6;
    } else if (channel == 3) {
        queue = 4;
        priority = 6;
        threshold = 8;
    } else {
        return -1;
    }
    if (!io || !io->read || !io->write || !io->barrier || !ring ||
        !ring->descriptors || ring->count < 2 || !descriptor_dma ||
        (descriptor_dma & 3u) || ring->held || ring->next ||
        ring->descriptors[0].source != queue ||
        ring->descriptors[ring->count - 1].next != descriptor_dma ||
        !(ring->descriptors[0].control & RX_VALID))
        return -1;
    uint32_t base = DXE_CHANNEL_BASE + channel * DXE_CHANNEL_STRIDE;
    if ((io->read(io->context, base + DXE_STATUS) & DXE_CHANNEL_ACTIVE) ||
        !(io->read(io->context, 0) & 1u))
        return -1;

    /* Enable external descriptors and select the BMU receive queue. This
     * polled path keeps per-channel interrupt generation disabled. */
    uint32_t control = (1u << 31) | (1u << 26) | (channel << 22) |
                       (3u << 20) | (priority << 13) | (threshold << 9) |
                       RX_PDU_RELEASE | RX_SOURCE_QUEUE | RX_END_OF_PACKET |
                       RX_TRANSFER | DXE_CHANNEL_ACTIVE;
    io->write(io->context, base + DXE_NEXT, descriptor_dma);
    io->write(io->context, base + DXE_SOURCE, queue);
    io->write(io->context, base + DXE_DESTINATION, descriptor_dma);
    io->barrier(io->context);
    io->write(io->context, base, control);
    return 0;
}

int wcnss_rx_stop(const struct wcnss_dxe_io *io, unsigned channel)
{
    if (!io || !io->read || !io->write || !io->barrier ||
        (channel != 1 && channel != 3))
        return -1;
    uint32_t base = DXE_CHANNEL_BASE + channel * DXE_CHANNEL_STRIDE;
    if (!(io->read(io->context, base + DXE_STATUS) & DXE_CHANNEL_ACTIVE))
        return 0;
    io->write(io->context, DXE_CHANNEL_STOP, 1u << channel);
    io->barrier(io->context);
    /* The caller retains all DMA buffers until this reports quiescence. */
    return (io->read(io->context, base + DXE_STATUS) & DXE_CHANNEL_ACTIVE) ? 1 : 0;
}

int wcnss_rx_acquire(struct wcnss_rx_ring *ring, struct wcnss_dxe_mpdu *mpdu,
                     void (*barrier)(void *), void *context)
{
    if (!ring || !ring->descriptors || !mpdu || !barrier || ring->held)
        return -2;
    if (ring->descriptors[ring->next].control & RX_VALID)
        return 0;
    barrier(context);
    ring->held = 1;
    const uint8_t *buffer = ring->buffers + ring->next * ring->stride;
    return wcnss_dxe_rx_mpdu(buffer, ring->stride, mpdu) == 0 ? 1 : -1;
}

int wcnss_rx_release(struct wcnss_rx_ring *ring,
                     void (*barrier)(void *), void *context)
{
    if (!ring || !ring->held || !barrier)
        return -1;
    volatile struct wcnss_dxe_descriptor *descriptor = &ring->descriptors[ring->next];
    descriptor->transfer_size = (uint32_t)ring->stride;
    barrier(context);
    descriptor->control = ring->control | RX_VALID;
    barrier(context);
    if (++ring->next == ring->count)
        ring->next = 0;
    ring->held = 0;
    return 0;
}
