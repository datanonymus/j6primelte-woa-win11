/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_SECURITY_H
#define J250F_WCNSS_SECURITY_H
#include "wcnss_dxe.h"

/* Exact stock WCN3610/Pronto non-CSU RX metadata, decoded from BE DMA words.
 * This metadata is meaningful only on the ordinary DXE RX queues (11/4),
 * after DMA ownership is acquired. The error/logging queues are not accepted.
 * Firmware/DPU performs CCMP authentication/decryption; the host enforces
 * per-key replay counters. Metadata alone is not a cryptographic proof. */
struct wcnss_rx_metadata {
    uint64_t packet_number;
    uint8_t channel,scan,rf_band,no_encrypt,key_id,multicast;
    uint8_t dpu_feedback,adu_feedback,dpu_signature,dpu_index;
    uint8_t address1_index,address2_index,address3_index,tid;
    int8_t rssi;
    uint8_t signal_valid,legacy_rate; /* legacy rate in 500 kb/s units, 0 unknown */
    uint32_t raw_phy_stat0, raw_phy_stat1;
};
/* Refuses short/translated/fragmented-BD/AMSDU/reordered/offload/flow-control
 * records. The returned MPDU borrows the DMA buffer. Output unchanged on error.
 * 0=valid supported raw single MPDU, -1=malformed/unsupported. */
int wcnss_security_rx_metadata(const uint8_t *,size_t,
    struct wcnss_rx_metadata *,struct wcnss_dxe_mpdu *);

enum wcnss_security_result {
    WCNSS_SECURITY_OK=0, WCNSS_SECURITY_SAME_KEY=1,
    WCNSS_SECURITY_BAD=-1, WCNSS_SECURITY_NO_KEY=-2,
    WCNSS_SECURITY_REPLAY=-3, WCNSS_SECURITY_RETIRED_KEY=-4,
    WCNSS_SECURITY_DECRYPT=-5, WCNSS_SECURITY_KEY_LIMIT=-6
};
#define WCNSS_SECURITY_MAX_KEY_EPOCHS 128u
struct wcnss_ccmp_key_state {
    uint8_t key[16],known,active;
    uint64_t last[17];   /* QoS TIDs0..15 plus non-QoS16. */
    uint64_t window[17]; /* 64-bit sliding replay bitmap per TID. */
};
struct wcnss_security {
    struct wcnss_ccmp_key_state keys[5]; /* PTK + GTK0..3 */
    /* Every successfully committed key in this association, including keys
     * replaced in a different slot. No eviction: reuse could reset TX PN or
     * reopen the RX replay window. Bounded storage fails closed when full. */
    uint8_t history[WCNSS_SECURITY_MAX_KEY_EPOCHS][16];
    uint16_t history_count;
};
void wcnss_security_clear(struct wcnss_security *);
/* Call prepare BEFORE a firmware SET_KEY. SAME_KEY means acknowledge locally,
 * preserve counters and do not send SET_KEY (would reset hardware TX PN).
 * RETIRED_KEY refuses reuse after removal/replacement or in another key slot.
 * KEY_LIMIT refuses a new key after 128 distinct committed keys; BSS teardown
 * and a new association are needed to create another key epoch. */
int wcnss_security_key_prepare(const struct wcnss_security *,int pairwise,
                               uint8_t key_id,const uint8_t key[16]);
/* Commit only after exact successful firmware SET_KEY reply. RX sequence is
 * the 48-bit CCMP RSC in little-endian byte order, or NULL for initial zero.
 * An unchanged active key never lowers any replay counter. */
int wcnss_security_key_commit(struct wcnss_security *,int pairwise,
    uint8_t key_id,const uint8_t key[16],const uint8_t receive_sequence[6]);
void wcnss_security_key_remove(struct wcnss_security *,int pairwise,uint8_t key_id);
int wcnss_security_key_active(const struct wcnss_security *,int pairwise,uint8_t key_id);
/* Call only after source/destination/BSSID and policy checks, immediately
 * before delivering a protected DATA frame. Input is raw 802.11 without IV,
 * MIC or FCS (normal stock RX path); Protected bit must remain set. Requires
 * matching installed key, no DPU/ADU error feedback, and strictly increasing
 * PN, including group frames. Drops fragmentation/aggregation/non-data.
 * Success commits PN; failure never advances it. The caller must enforce a
 * controlled-port policy for plaintext, including EAPOL exceptions. */
int wcnss_security_accept(struct wcnss_security *,const struct wcnss_rx_metadata *,
                          const uint8_t *frame,size_t bytes);
#endif
