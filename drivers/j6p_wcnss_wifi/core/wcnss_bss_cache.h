/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_BSS_CACHE_H
#define J250F_WCNSS_BSS_CACHE_H
#include "wcnss_rx.h"
struct wcnss_bss_entry {
    struct wcnss_bss info;
    uint8_t ies[WCNSS_BSS_MAX_IE];
    int8_t rssi;
    uint8_t signal_valid;
    uint64_t host_timestamp_ms;
};
struct wcnss_bss_cache {
    struct wcnss_bss_entry *entries;
    size_t count, capacity;
    uint32_t frames, malformed, dropped;
};
/* Caller supplies nonpaged storage and serializes access. No pointers to
 * DMA buffers survive release. Full cache keeps existing entries; never
 * returns a partially copied or truncated information-element list. A later
 * hidden observation refreshes capability/security IEs and timestamp while
 * retaining a previously learned name in info.ssid; info.ies preserves the
 * newer raw hidden SSID element. Cache storage must not overlap input MPDUs. */
int wcnss_bss_cache_init(struct wcnss_bss_cache *, struct wcnss_bss_entry *, size_t);
int wcnss_bss_cache_insert(struct wcnss_bss_cache *, const struct wcnss_dxe_mpdu *, uint8_t);
int wcnss_bss_cache_drain(struct wcnss_bss_cache *, struct wcnss_rx_ring *, uint8_t,
                          size_t budget, void (*barrier)(void *), void *context);
#endif
