/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_RX_H
#define J250F_WCNSS_RX_H

#include "wcnss_bss.h"

struct wcnss_rx_ring {
    volatile struct wcnss_dxe_descriptor *descriptors;
    const uint8_t *buffers;
    size_t count;
    size_t stride;
    size_t next;
    uint32_t control;
    size_t held;
};

/* Use coherent, OS-mapped memory. Initialize with DXE stopped. The barrier
 * orders CPU access to DMA memory and must also run on completion. */
int wcnss_rx_init(struct wcnss_rx_ring *ring,
                  struct wcnss_dxe_descriptor *descriptors, uint64_t descriptor_dma,
                  uint8_t *buffers, uint64_t buffer_dma, size_t count,
                  size_t stride, unsigned channel,
                  void (*barrier)(void *), void *context);

/* 1 is a frame, 0 is no completion, -1 is a malformed completed frame,
 * -2 is invalid use. Release both valid and malformed completions. A frame's
 * slices remain borrowed until release. The caller serializes access. */
int wcnss_rx_acquire(struct wcnss_rx_ring *ring, struct wcnss_dxe_mpdu *mpdu,
                     void (*barrier)(void *), void *context);
int wcnss_rx_release(struct wcnss_rx_ring *ring,
                     void (*barrier)(void *), void *context);

struct wcnss_dxe_io {
    void *context;
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    void (*barrier)(void *);
};

/* Register offsets are relative to the DXE window at WLAN + 0x202000.
 * The OS must own the engine and initialize its common registers first. */
int wcnss_rx_start(const struct wcnss_dxe_io *io, const struct wcnss_rx_ring *ring,
                   unsigned channel, uint32_t descriptor_dma);
int wcnss_rx_stop(const struct wcnss_dxe_io *io, unsigned channel);

#endif
