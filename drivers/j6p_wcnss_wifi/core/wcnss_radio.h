/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_RADIO_H
#define J250F_WCNSS_RADIO_H

#include "wcnss_smd.h"
#include "wcnss_bss_cache.h"

/* Platform-independent radio backend. All entry points and callbacks are
 * serialized by one PASSIVE_LEVEL worker. No call is valid at DIRQL. */
#define WCNSS_RADIO_MAX_FRAME 4096u
#define WCNSS_RADIO_BSS_CAPACITY 64u
#define WCNSS_RADIO_MAX_ASSOC_FRAME 1024u
#define WCNSS_RADIO_DMA_BYTES 1060864u

enum wcnss_radio_status {
    RADIO_OK=0, RADIO_PENDING=1, RADIO_BAD=-1, RADIO_NOT_READY=-2,
    RADIO_NO_SPACE=-3, RADIO_IO=-4, RADIO_TIMEOUT=-5, RADIO_CANCELLED=-6,
    RADIO_UNSUPPORTED=-7, RADIO_REJECTED=-8, RADIO_RESET_REQUIRED=-9
};
enum wcnss_radio_auth { RADIO_AUTH_OPEN=0, RADIO_AUTH_RSNA_PSK=1 };
struct wcnss_radio;

struct wcnss_radio_services {
    struct wcnss_io smem;
    void *context;
    /* Offsets into the entire translated 0x280000-byte WLAN aperture. */
    uint32_t (*read_register)(void *,uint32_t);
    void (*write_register)(void *,uint32_t,uint32_t);
    void (*barrier)(void *);
    uint64_t (*now_ms)(void *);
    int (*delay_ms)(void *,uint32_t);
    int (*cancelled)(void *);
    /* Callbacks consume borrowed data before returning. Raw RX excludes the
     * firmware BD and FCS; includes an 802.11 header. decrypted is true only
     * when RX metadata establishes successful hardware decryption. */
    /* rate_500kbps is the proven legacy PHY rate, zero if unknown. */
    void (*receive)(void *,const uint8_t *,size_t,uint8_t,int8_t,uint8_t,int);
    void (*transmit_complete)(void *,uintptr_t,int);
    void (*disconnected)(void *,uint16_t);
    void (*beacon_rssi)(void *,int8_t);
    void (*unknown_ind)(void *context,uint16_t msg_id,uint32_t bytes,const uint32_t dwords[6]);
    void (*ba_event)(void *context,int ok,uint8_t tid,uint16_t ssn,uint8_t win,uint8_t sess,int rc,uint32_t fw);
};
struct wcnss_radio_memory {
    void *cpu;
    uint64_t device_address; /* OS DMA logical address, never MmGetPhysicalAddress */
    size_t bytes;
};
struct wcnss_radio_scan {
    const uint8_t *channels;
    size_t channel_count;
    uint32_t dwell_ms;
    uint32_t timeout_ms; /* capped at 14000; includes cleanup */
};
struct wcnss_radio_join {
    const struct wcnss_bss_entry *bss;
    enum wcnss_radio_auth auth;
    const uint8_t *association_ies;
    size_t association_ies_length;
    uint32_t timeout_ms; /* capped at 9000 */
    uint8_t disable_ht;
    uint8_t disable_ampdu;
};
struct wcnss_radio_association {
    uint8_t bssid[6];
    uint16_t status_code;
    uint16_t aid;
    uint8_t request[WCNSS_RADIO_MAX_ASSOC_FRAME];
    uint8_t response[WCNSS_RADIO_MAX_ASSOC_FRAME];
    size_t request_length,response_length;
    int auth_retry_safe; /* No reply and firmware confirmed teardown. */
    uint8_t ht_enabled, wmm_enabled, short_gi20, ap_mcs0, rate_count, rates[12];
};
struct wcnss_radio_key {
    int pairwise,remove;
    uint8_t index,peer[6],key[16],receive_sequence[6];
};

size_t wcnss_radio_size(void);
/* Caller allocates zeroed nonpaged state (size above), one noncached/coherent
 * OS common DMA buffer (DMA_BYTES) and mapped resources. Configures only the
 * exact revision-7 build-231 handoff. MAC must be a unique unicast address.
 * Starting consumes the handoff; errors after consumption require cold boot. */
int wcnss_radio_initialize(struct wcnss_radio *,size_t,
    const struct wcnss_radio_services *,const struct wcnss_radio_memory *,
    volatile uint32_t *report,size_t report_bytes,const uint8_t mac[6]);
int wcnss_radio_start(struct wcnss_radio *);
/* Reopen the same calibrated firmware only after an acknowledged clean
 * MAC/channel stop and verified DMA quiescence. Never recovers a timeout or
 * peer loss; those require a fresh cold-boot UEFI handoff. */
int wcnss_radio_restart(struct wcnss_radio *);
int wcnss_radio_soft_recover(struct wcnss_radio *);
int wcnss_radio_scan(struct wcnss_radio *,const struct wcnss_radio_scan *);
const struct wcnss_bss_cache *wcnss_radio_bss(const struct wcnss_radio *);
int wcnss_radio_flush_bss(struct wcnss_radio *);
int wcnss_radio_join(struct wcnss_radio *,const struct wcnss_radio_join *,
    struct wcnss_radio_association *);
int wcnss_radio_disconnect(struct wcnss_radio *,uint16_t);
int wcnss_radio_disconnect_budget(struct wcnss_radio *,uint16_t,uint32_t budget_ms);
int wcnss_radio_set_key(struct wcnss_radio *,const struct wcnss_radio_key *);
/* Copies frame bytes before return. Completion after DMA reclamation (not an
 * over-the-air ACK) is delivered exactly once for each accepted token. */
int wcnss_radio_send(struct wcnss_radio *,const uint8_t *,size_t,uintptr_t,int no_encrypt);
int wcnss_radio_poll(struct wcnss_radio *);
unsigned wcnss_radio_last_activity(const struct wcnss_radio *);
/* On failure, hardware may retain DMA ownership: caller MUST retain the
 * common buffer and mappings. No allocation may be freed on that failure. */
int wcnss_radio_stop(struct wcnss_radio *);
int wcnss_radio_dma_quiescent(const struct wcnss_radio *);
struct wcnss_radio_diag {
    uint32_t init_slot;
    uint32_t init_fail_step;
    int init_ctrl_rc, init_ch_rc, init_need_reopen;
    int stop_disc_rc, stop_delself_rc, stop_dma_rc, stop_hal_rc, stop_drain_rc;
    int stop_kept_open;
    uint32_t stop_final_slot;
    uint32_t stop_elapsed_ms, stop_disc_ms, stop_dma_ms, stop_hal_ms;
    uint32_t ctrl_loc_st, ctrl_rem_st, ctrl_loc_h, ctrl_loc_t, ctrl_rem_h, ctrl_rem_t;
    uint32_t ch_loc_st, ch_rem_st, ch_loc_h, ch_loc_t, ch_rem_h, ch_rem_t;
    uint32_t dxe_ch_en, dxe_csr, dxe_st1, dxe_st3;
    uint32_t dxe_pre_ch_en, dxe_pre_csr, dxe_post_ch_en, dxe_post_csr;
    uint32_t dxe_err_mask, dxe_err_ch, dxe_err_st, dxe_rx_rekick, dxe_stop_forced;
    uint32_t rx_free_ch1, rx_free_ch3, tx_pend0, tx_pend1;
    int poisoned, last_error;
    uint32_t last_req, last_reply, fw_status;
    uint32_t unknown_ind_id, unknown_ind_len;
    uint32_t received, transmitted, dropped;
    uint32_t raw_phy_stat0_beacon, raw_phy_stat1_beacon;
    uint32_t raw_phy_stat0_data, raw_phy_stat1_data;
    uint32_t keepalive_count;
    uint32_t drop_meta, drop_dpu, drop_filter, drop_sec;
    uint32_t drop_probe, drop_short, drop_beacon;
    uint32_t sec_bad, sec_dec, sec_nokey, sec_replay, sec_unenc;
    uint32_t sec_last_fc, sec_last_flags, sec_last_meta;
    uint64_t sec_last_pn;
    uint32_t drop_last_flags, drop_last_len, drop_last_reorder;
    uint32_t addba_rx, addba_ok, addba_fail, rx_ba_mask;
    uint32_t last_rx_rate, max_rx_rate;
};
/* HIGH_LEVEL shutdown path: only bounded MMIO, no waiting or completion.
 * Does not establish DMA quiescence. */
void wcnss_radio_emergency_stop(struct wcnss_radio *);
struct wcnss_radio_tx_stats {
    uint32_t mask, max_pwr, tx_rate, mcs_index, tx_rate_flags;
};
int wcnss_radio_get_tx_stats(struct wcnss_radio *, struct wcnss_radio_tx_stats *);
void wcnss_radio_get_diag(const struct wcnss_radio *, struct wcnss_radio_diag *);
void wcnss_radio_reset_rate_peak(struct wcnss_radio *);
#endif
