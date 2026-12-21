/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_STATION_H
#define J250F_WCNSS_STATION_H

#include "wcnss_radio.h"
#include "wcnss_prima.h"

/* Legacy 2.4 GHz infrastructure station, Open System authentication.
 * RSNA-PSK means CCMP-128/PSK association policy; Windows supplies EAPOL and
 * keys after association. This module never derives passwords or opens the
 * controlled data port. No HT, QoS, PMF, SAE, FT, WEP, TKIP or roaming.
 */
enum wcnss_station_phase {
    STATION_IDLE, STATION_SEND_AUTH, STATION_WAIT_AUTH,
    STATION_SEND_ASSOC, STATION_WAIT_ASSOC, STATION_ASSOCIATED, STATION_FAILED
};
struct wcnss_station_profile {
    uint8_t mac[6], bssid[6], ssid[32], ssid_length, channel;
    uint8_t rates[12], rate_count, dtim_period, erp_protection;
    uint8_t ht_enabled, wmm_enabled, short_gi20, ap_mcs0;
    uint8_t ampdu_enabled, ap_max_ampdu, ap_ampdu_density;
    uint8_t ht_op_mode, ht_nongreenfield, ht_obss_prot, ht_dual_cts;
    uint8_t edca_valid, edca[4][4];
    uint16_t capability, beacon_interval, listen_interval;
    enum wcnss_radio_auth auth;
};
struct wcnss_station {
    enum wcnss_station_phase phase;
    struct wcnss_station_profile profile;
    struct wcnss_radio_association association;
    uint64_t deadline_ms, last_now_ms;
    uint8_t authentication[30];
    uint16_t next_sequence, disconnect_reason;
    int result, auth_sent, authenticated;
};
typedef int (*wcnss_station_send)(void *, const uint8_t *, size_t);

/* Caller supplies exclusively owned state and a previously validated BSS
 * cache entry. The source of all BSS IEs must be that entry's own ies array.
 * Builds requests without transmitting. Additional association IEs may be
 * one selected RSN IE and/or opaque vendor IEs; WPA/WMM vendor IEs and other
 * capability overrides are refused because they advertise unsupported modes.
 */
int wcnss_station_prepare(struct wcnss_station *, const struct wcnss_radio_join *,
                          const uint8_t mac[6], uint64_t now_ms);
/* All calls and callbacks must be serialized. send copies accepted bytes
 * before returning RADIO_OK. RADIO_PENDING/NO_SPACE means nothing was queued;
 * poll may retry later. Accepted management frames are never resubmitted by
 * this module. Hardware MAC retries are a separate responsibility.
 */
int wcnss_station_poll(struct wcnss_station *, uint64_t now_ms, int cancelled,
                       wcnss_station_send send, void *context);
/* Frame is a contiguous raw 802.11 MPDU without FCS. Unrelated addresses and
 * subtypes are ignored. Matching malformed replies fail the operation.
 * Associated status means link-layer association only, not key establishment.
 */
int wcnss_station_receive(struct wcnss_station *, const uint8_t *, size_t,
                          uint64_t now_ms);
int wcnss_station_result(const struct wcnss_station *, struct wcnss_radio_association *);
/* The radio owner still tears down HAL BSS/STA state, keys and DMA. This only
 * builds an optional best-effort deauthentication MPDU after auth was sent. */
size_t wcnss_station_deauthenticate(struct wcnss_station *, uint16_t reason,
                                    uint8_t *, size_t);
void wcnss_station_clear(struct wcnss_station *);

/* Fill the source-proven legacy Prima parameter structures; all unsupported
 * feature bits remain zero. Before authentication pass associated=0 and
 * station_index=255. After association pass firmware indices and associated=1.
 * max_tx_power is supplied by the radio's regulatory/platform owner.
 */
int wcnss_station_prima_bss(const struct wcnss_station *, int associated,
    uint8_t station_index, uint8_t bss_index, int8_t max_tx_power,
    struct wcnss_prima_bss *);
int wcnss_station_prima_self(const struct wcnss_station *, uint8_t self_index,
    uint8_t bss_index, struct wcnss_prima_station *);

#endif
