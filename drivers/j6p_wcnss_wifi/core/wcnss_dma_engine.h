/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_DMA_ENGINE_H
#define J250F_WCNSS_DMA_ENGINE_H
#include "wcnss_rx.h"
#include "wcnss_tx.h"

#define WCNSS_DMA_SLOTS 64u
#define WCNSS_DMA_STRIDE 4096u
#define WCNSS_DMA_BYTES 1060864u
struct wcnss_dma_ops {
    void *context;
    uint32_t (*read)(void *,uint32_t); /* relative to entire WLAN aperture */
    void (*write)(void *,uint32_t,uint32_t);
    void (*barrier)(void *);
    uint64_t (*now_ms)(void *);
    int (*delay_ms)(void *,uint32_t);
    void (*receive)(void *,const uint8_t *,size_t,
                    const struct wcnss_dxe_mpdu *);
    void (*complete)(void *,uintptr_t,int);
};
struct wcnss_dma_engine {
    struct wcnss_dma_ops ops;
    struct wcnss_rx_ring rx[2];
    struct wcnss_tx_ring tx[2];
    uint8_t *tx_buffers[2];
    uint32_t descriptor_address[4],tx_address[2];
    uintptr_t token[2][WCNSS_DMA_SLOTS];
    uint8_t occupied[2][WCNSS_DMA_SLOTS];
    int initialized,owned,started,quiescent,failed;
    uint32_t dropped_rx, error_mask, error_channel, error_status;
    uint32_t rx_rekick;
    uint32_t last_poll_activity;
    uint32_t stop_pre_ch_en, stop_pre_csr, stop_pre_st[4];
    uint32_t stop_post_ch_en, stop_post_csr, stop_post_st[4];
    uint32_t stop_forced_reset;
};
/* No MMIO writes. The OS must supply one coherent common buffer. */
int wcnss_dma_initialize(struct wcnss_dma_engine *,const struct wcnss_dma_ops *,
                         void *,uint64_t,size_t);
/* Requires exclusive ownership of all DXE channels, no existing transfers.
 * Returns 0 on success; a failed start can still own DMA: call stop. */
int wcnss_dma_start(struct wcnss_dma_engine *);
/* high=1 management, high=0 data. Copies BD and frame before returning.
 * 0=accepted, 1=full, -1=invalid or failed engine. */
int wcnss_dma_send(struct wcnss_dma_engine *,int high,const uint8_t bd[48],
                   const uint8_t *,size_t,uintptr_t);
/* Bounded to one ring traversal per channel. All callbacks are serialized. */
int wcnss_dma_poll(struct wcnss_dma_engine *);
/* A timeout or inaccessible MMIO leaves quiescent false. Never release the
 * common buffer until this succeeds, even when MAC STOP succeeded. */
int wcnss_dma_stop(struct wcnss_dma_engine *,uint32_t timeout_ms);
/* Shutdown-only: request stop without waiting or invoking callbacks. */
void wcnss_dma_emergency_stop(struct wcnss_dma_engine *);
unsigned wcnss_dma_rx_free_count(const struct wcnss_dma_engine *e, unsigned ring_index);
#endif
