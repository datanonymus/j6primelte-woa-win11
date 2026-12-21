/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_TX_H
#define J250F_WCNSS_TX_H

#include "wcnss_dxe.h"

struct wcnss_tx_ring {
    volatile struct wcnss_dxe_descriptor *descriptors;
    size_t count;
    size_t produce;
    size_t consume;
    size_t pending;
    uint32_t control;
};

/* Initialize a stopped ring. Access is serialized by the caller. */
int wcnss_tx_init(struct wcnss_tx_ring *ring, struct wcnss_dxe_descriptor *descriptors,
                  size_t count, uint64_t descriptor_dma, unsigned channel);

/* Queue an already mapped TX buffer descriptor and its frame. Return 1
 * when the ring is full, 0 on success, or -1 on invalid input. Keep both
 * mappings alive until reclaim or a verified hardware stop. */
int wcnss_tx_queue(struct wcnss_tx_ring *ring, uint64_t bd_dma, uint32_t bd_size,
                   uint64_t frame_dma, uint32_t frame_size,
                   void (*barrier)(void *), void *context);

/* Return 1 and the first descriptor index once both descriptors are done. */
int wcnss_tx_reclaim(struct wcnss_tx_ring *ring, size_t *first,
                     void (*barrier)(void *), void *context);

#endif
