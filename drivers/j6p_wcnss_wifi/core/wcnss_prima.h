/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_PRIMA_H
#define J250F_WCNSS_PRIMA_H

#include "wcnss_hal.h"

/* Packed Prima ABI, independently checked against the stock J250F Android
 * host serializer. This profile is for WCN3610, API 1.5.1.2, no DOT11AC.
 * It selects a wire format only: it neither starts a radio nor establishes
 * that the device/OS DMA, power or association lifecycle is ready. */
enum wcnss_prima_profile {
    WCNSS_PRIMA_UNSUPPORTED = 0,
    WCNSS_PRIMA_J250F_1_5_1_2 = 1
};
enum wcnss_prima_message {
    WCNSS_PRIMA_CONFIG_STA = 12,
    WCNSS_PRIMA_DELETE_STA = 14,
    WCNSS_PRIMA_CONFIG_BSS = 16,
    WCNSS_PRIMA_DELETE_BSS = 18,
    WCNSS_PRIMA_JOIN = 20,
    WCNSS_PRIMA_POST_ASSOC = 22,
    WCNSS_PRIMA_SET_BSS_KEY = 24,
    WCNSS_PRIMA_SET_STA_KEY = 26,
    WCNSS_PRIMA_REMOVE_BSS_KEY = 28,
    WCNSS_PRIMA_REMOVE_STA_KEY = 30,
    WCNSS_PRIMA_ADD_BA = 38,
    WCNSS_PRIMA_DEL_BA = 40,
    WCNSS_PRIMA_LINK_STATE = 44,
    WCNSS_PRIMA_GET_STATS = 46,
    WCNSS_PRIMA_ADD_BA_SESSION = 57,
    WCNSS_PRIMA_ADD_SELF = 125,
    WCNSS_PRIMA_DELETE_SELF = 127
};
enum {
    WCNSS_PRIMA_STA_BYTES = 106,
    WCNSS_PRIMA_BSS_BYTES = 462,
    WCNSS_PRIMA_MAX_COMMAND = 576,
    WCNSS_PRIMA_TX_BD_BYTES = 48,
    WCNSS_PRIMA_INVALID_INDEX = 255,
    WCNSS_PRIMA_ENCRYPT_NONE = 0,
    WCNSS_PRIMA_ENCRYPT_CCMP = 4,
    WCNSS_PRIMA_LINK_IDLE = 0,
    WCNSS_PRIMA_LINK_PREASSOC = 1,
    WCNSS_PRIMA_LINK_POSTASSOC = 2
};

struct wcnss_prima_rates {
    uint32_t mode;                 /* 3=11b, 4=11bg, 6=11n. */
    uint16_t cck[4];               /* 500 kb/s units, basic bit allowed. */
    uint16_t ofdm[8];
    uint8_t mcs[16];
    uint16_t rx_highest_rate;      /* Mb/s. */
};

struct wcnss_prima_station {
    uint8_t bssid[6], mac[6];
    uint16_t association_id, listen_interval;
    uint8_t type;                 /* 0=self, 1=peer, 2=BSSID, 3=broadcast. */
    uint8_t short_preamble, wmm, ht, channel_width, rifs, lsig_protection;
    uint8_t max_ampdu, ampdu_density, max_amsdu, short_gi40, short_gi20;
    uint32_t encryption;          /* NONE or CCMP. */
    uint8_t action;               /* 0=add, 1=update. */
    uint8_t uapsd, max_sp, greenfield;
    uint32_t mimo_power_save;     /* 0=static, 1=dynamic, 2=NA, 3=unlimited. */
    uint8_t delayed_ba, ampdu_duration, dsss_cck40;
    uint8_t station_index, bss_index;
    struct wcnss_prima_rates rates;
};

struct wcnss_prima_bss {
    uint8_t bssid[6], self_mac[6];
    uint32_t network_type;        /* 1=11b, 2=11g, 3=11n. Infra/STA only. */
    uint8_t short_slot, coexist_11a, coexist_11b, coexist_11g, coexist_ht20;
    uint8_t coexist_nongreenfield, lsig_protection, rifs;
    uint16_t beacon_interval;
    uint8_t dtim_period, channel_width, channel, extension_channel;
    uint8_t ssid_length, ssid[32], action, rate_count, rates[12];
    uint8_t ht, obss_protection;
    uint32_t ht_operating_mode;    /* 0..3. */
    uint8_t dual_cts, probe_retry, hidden_ssid, proxy_probe, edca_valid;
    uint8_t edca[4][4];           /* HAL byte order: ACI/AIFSN, ECW, LE16 TXOP;
                                    AC order BE, BK, VI, VO. */
    int8_t tx_mgmt_power, max_tx_power;
    struct wcnss_prima_station station;
};

/* All encoders return byte count, or zero without changing out on bad input.
 * Callers must pass distinct input/output storage. Output includes 8B header.
 * The codec is 2.4 GHz infrastructure only. It rejects unsupported ABI and
 * encryption selections instead of constructing a guessed request. */
enum wcnss_prima_profile wcnss_prima_select_profile(
    const struct wcnss_hal_start_response *, int firmware_dot11ac);
size_t wcnss_prima_add_self(uint8_t *, size_t, enum wcnss_prima_profile,
                           const uint8_t mac[6]);
size_t wcnss_prima_delete_self(uint8_t *, size_t, enum wcnss_prima_profile,
                              const uint8_t mac[6]);
size_t wcnss_prima_join(uint8_t *, size_t, enum wcnss_prima_profile,
                       const uint8_t bssid[6], const uint8_t self_mac[6],
                       uint8_t channel, uint8_t local_power_constraint,
                       int8_t max_tx_power);
size_t wcnss_prima_link_state(uint8_t *, size_t, enum wcnss_prima_profile,
                             const uint8_t bssid[6], const uint8_t self_mac[6],
                             uint32_t state);
size_t wcnss_prima_config_sta(uint8_t *, size_t, enum wcnss_prima_profile,
                             const struct wcnss_prima_station *);
size_t wcnss_prima_config_bss(uint8_t *, size_t, enum wcnss_prima_profile,
                             const struct wcnss_prima_bss *);
size_t wcnss_prima_post_assoc(uint8_t *, size_t, enum wcnss_prima_profile,
                             const struct wcnss_prima_station *self,
                             const struct wcnss_prima_bss *);
size_t wcnss_prima_delete_index(uint8_t *, size_t, enum wcnss_prima_profile,
                               enum wcnss_prima_message, uint8_t index);

/* Only CCMP-128 key operations. RSC is the 16-byte HAL replay-counter field.
 * A NULL RSC means zero. Pairwise key ID must be zero; group key IDs 0..3.
 * Packets contain secrets: caller must wipe after submission/completion. */
size_t wcnss_prima_set_ccmp(uint8_t *, size_t, enum wcnss_prima_profile,
                           int pairwise, uint8_t index, uint8_t key_id,
                           const uint8_t key[16], const uint8_t rsc[16]);
size_t wcnss_prima_remove_ccmp(uint8_t *, size_t, enum wcnss_prima_profile,
                              int pairwise, uint8_t index, uint8_t key_id);
size_t wcnss_prima_add_ba_session(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                                  uint16_t sta_index, const uint8_t mac[6],
                                  uint8_t dialog_token, uint8_t tid, uint8_t policy,
                                  uint16_t buffer_size, uint16_t timeout,
                                  uint16_t ssn, uint8_t direction);
size_t wcnss_prima_add_ba(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                          uint8_t session_id, uint8_t win_size);
size_t wcnss_prima_del_ba(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                          uint16_t sta_index, uint8_t tid, uint8_t direction);
size_t wcnss_prima_get_stats(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                             uint32_t sta_index, uint32_t stats_mask);
void wcnss_prima_wipe(void *, size_t);

struct wcnss_prima_sta_result {
    uint32_t status;
    uint8_t station_index, bss_index, dpu_index, group_dpu_index, mgmt_dpu_index;
    uint8_t signature, group_signature, mgmt_signature;
};
struct wcnss_prima_bss_result {
    uint32_t status;
    uint8_t bss_index, dpu_index, signature, group_dpu_index, group_signature;
    uint8_t mgmt_dpu_index, mgmt_signature, station_index, self_station_index;
    uint8_t broadcast_station_index, station_mac[6];
    int8_t tx_mgmt_power;
};
struct wcnss_prima_response {
    uint32_t status;
    struct wcnss_prima_sta_result station;
    struct wcnss_prima_bss_result bss;
    uint8_t self_mac[6];
    int8_t tx_mgmt_power;
    uint8_t ba_session_id, ba_win_size, ba_buffer_size, ba_tid, ba_dialog_token;
    uint16_t ba_ssn;
    uint32_t stats_mask, stats_max_pwr, stats_tx_rate, stats_mcs_index, stats_tx_rate_flags;
};
/* Request type is supplied by the transaction owner, not inferred from an
 * unsolicited frame. SMD_OK means valid packet; inspect status fields too.
 * Exact type/version/length checked; response is untouched on malformed data. */
int wcnss_prima_parse_response(const uint8_t *, size_t,
                               enum wcnss_prima_message request,
                               struct wcnss_prima_response *);

struct wcnss_prima_tx_bd {
    uint16_t mpdu_length;
    uint8_t header_length, station_index, dpu_index, dpu_signature;
    uint8_t queue;                /* 0..7 TID, 8 non-QoS, 9 unicast management,
                                    10 multicast management. */
    uint8_t tid, sequence_mode;   /* 0=host seq, 1=non-QoS HW, 2=QoS HW. */
    uint8_t rate_mode;            /* 0=station rate, 1=BD1, 2=BD2, 3=BD3. */
    uint8_t no_encrypt, no_ack, multicast, tx_complete;
    uint8_t route;                /* 25=BTQM, 5=firmware (e.g. EAPOL).
                                    This is not the DXE destination WQ. */
    uint32_t token;
};
/* Big-endian words, as required by Pronto's BD parser. Raw 802.11 only:
 * offset=48, data=48+header_length, no CSU/translation/UMA. DMA descriptor
 * control is separate and remains in wcnss_dxe. */
size_t wcnss_prima_tx_bd(uint8_t *, size_t, enum wcnss_prima_profile,
                        const struct wcnss_prima_tx_bd *);

#endif
