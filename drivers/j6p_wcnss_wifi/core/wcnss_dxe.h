/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_DXE_H
#define J250F_WCNSS_DXE_H

#include <stddef.h>
#include <stdint.h>

/* Pronto DXE short descriptor fields. The stock driver allocates each
 * descriptor with space for the long layout and links by device address. */
struct wcnss_dxe_descriptor {
    uint32_t control;
    uint32_t transfer_size;
    uint32_t source;
    uint32_t destination;
    uint32_t next;
    uint32_t reserved[3];
};

/* Set next pointers in a disabled ring. The address must be a device DMA
 * address obtained from the OS, with the entire ring below 4 GiB. */
int wcnss_dxe_init_ring(struct wcnss_dxe_descriptor *ring, size_t count,
                        uint64_t dma_address);

/* The caller owns an inactive descriptor and supplies channel-specific
 * control bits. Publish VALID only after a DMA write barrier. */
int wcnss_dxe_prepare_tx(struct wcnss_dxe_descriptor *descriptor,
                         uint64_t buffer_dma, uint32_t bytes, uint32_t control);

/* Stock RX channels 1 and 3 consume BMU queues 11 and 4 respectively.
 * The caller supplies an OS-mapped receive buffer and publishes VALID. */
int wcnss_dxe_prepare_rx(struct wcnss_dxe_descriptor *descriptor,
                         uint64_t buffer_dma, uint32_t capacity,
                         unsigned channel, uint32_t control);

struct wcnss_dxe_mpdu {
    const uint8_t *header;
    const uint8_t *payload;
    size_t header_size;
    size_t payload_size;
};

/* Decode a complete single-MPDU receive buffer after DMA synchronization.
 * The returned slices borrow the receive buffer until the caller rearms it. */
int wcnss_dxe_rx_mpdu(const uint8_t *buffer, size_t bytes,
                      struct wcnss_dxe_mpdu *mpdu);

#endif
