/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_tx.h"

enum {
    TX_VALID = 1u,
    TX_HOST_TO_BMU = 4u,
    TX_EOP = 1u << 3,
    TX_DESTINATION_QUEUE = 1u << 6,
    TX_INTERRUPT = 1u << 17,
    TX_BD_SWAP = 1u << 20,
    TX_LITTLE_ENDIAN = 1u << 21,
    TX_CONTROL = TX_HOST_TO_BMU | TX_DESTINATION_QUEUE |
                 TX_BD_SWAP | TX_LITTLE_ENDIAN
};

static size_t advance(const struct wcnss_tx_ring *ring, size_t index)
{
    return index + 1 == ring->count ? 0 : index + 1;
}

int wcnss_tx_init(struct wcnss_tx_ring *ring, struct wcnss_dxe_descriptor *descriptors,
                  size_t count, uint64_t descriptor_dma, unsigned channel)
{
    uint32_t control;
    if (channel == 0)
        control = TX_CONTROL | (4u << 13) | (5u << 9);
    else if (channel == 4)
        control = TX_CONTROL | (6u << 13) | (7u << 9);
    else
        return -1;
    if (!ring || count < 4 || (count & 1u) ||
        wcnss_dxe_init_ring(descriptors, count, descriptor_dma) != 0)
        return -1;
    *ring = (struct wcnss_tx_ring){descriptors,count,0,0,0,control};
    return 0;
}

int wcnss_tx_queue(struct wcnss_tx_ring *ring, uint64_t bd_dma, uint32_t bd_size,
                   uint64_t frame_dma, uint32_t frame_size,
                   void (*barrier)(void *), void *context)
{
    if (!ring || !ring->descriptors || !barrier || bd_size != 48 || (bd_dma & 3u))
        return -1;
    if (ring->pending == ring->count / 2)
        return 1;

    size_t first = ring->produce;
    size_t last = advance(ring,first);
    volatile struct wcnss_dxe_descriptor *first_desc = &ring->descriptors[first];
    volatile struct wcnss_dxe_descriptor *last_desc = &ring->descriptors[last];
    struct wcnss_dxe_descriptor bd = {0}, frame = {0};
    bd.control = first_desc->control;
    bd.next = first_desc->next;
    frame.control = last_desc->control;
    frame.next = last_desc->next;
    if (wcnss_dxe_prepare_tx(&bd,bd_dma,bd_size,ring->control) != 0 ||
        wcnss_dxe_prepare_tx(&frame,frame_dma,frame_size,ring->control | TX_EOP | TX_INTERRUPT) != 0)
        return -1;

    /* Common buffers can require naturally aligned accesses on ARM. */
    first_desc->source = bd.source;
    first_desc->destination = bd.destination;
    first_desc->transfer_size = bd.transfer_size;
    last_desc->source = frame.source;
    last_desc->destination = frame.destination;
    last_desc->transfer_size = frame.transfer_size;
    barrier(context);
    /* Publish the last fragment first. Hardware can begin only after it
     * sees the first fragment become valid. */
    ring->descriptors[last].control = frame.control | TX_VALID;
    barrier(context);
    ring->descriptors[first].control = bd.control | TX_VALID;
    barrier(context);
    ring->produce = advance(ring,last);
    ++ring->pending;
    return 0;
}

int wcnss_tx_reclaim(struct wcnss_tx_ring *ring, size_t *first,
                     void (*barrier)(void *), void *context)
{
    if (!ring || !ring->descriptors || !first || !barrier)
        return -1;
    size_t last = advance(ring,ring->consume);
    if (!ring->pending ||
        ((ring->descriptors[ring->consume].control | ring->descriptors[last].control) & TX_VALID))
        return 0;
    barrier(context);
    *first = ring->consume;
    ring->consume = advance(ring,last);
    --ring->pending;
    return 1;
}
