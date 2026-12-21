/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_prima.h"

/* No compiler bitfields, packed loads, host enums or pointers on the wire.
 * Offsets follow the source-proven non-VHT/11R Prima ABI; stock host emulation
 * fixtures in tests verify the complete CONFIG_STA/BSS and ADD_SELF packets.
 * See docs/PRIMA-ABI.md for primary-source provenance and evidence limits. */

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8);
}
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)get16(p) | ((uint32_t)get16(p + 2) << 16);
}
static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v)
{
    put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16));
}
static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void copy(uint8_t *p, const uint8_t *q, size_t n)
{
    for (size_t i = 0; i < n; ++i) p[i] = q[i];
}
static void zero(uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i) p[i] = 0;
}
void wcnss_prima_wipe(void *p, size_t n)
{
    volatile uint8_t *q = (volatile uint8_t *)p;
    if (q) while (n--) *q++ = 0;
}
static int mac_valid(const uint8_t *m)
{
    unsigned any = 0;
    if (!m || (m[0] & 1u)) return 0;
    for (unsigned i = 0; i < 6; ++i) any |= m[i];
    return any != 0;
}
static int prepare(uint8_t *out, size_t capacity,
                   enum wcnss_prima_profile profile,
                   enum wcnss_prima_message request, size_t n)
{
    if (!out || capacity < n || profile != WCNSS_PRIMA_J250F_1_5_1_2)
        return 0;
    zero(out, n);
    put16(out, (uint16_t)request); /* msgVersion=0 without DOT11AC. */
    put32(out + 4, (uint32_t)n);
    return 1;
}

enum wcnss_prima_profile wcnss_prima_select_profile(
    const struct wcnss_hal_start_response *s, int dot11ac)
{
    if (s && !s->status && dot11ac == 0 && s->api_major == 1 &&
        s->api_minor == 5 && s->api_version == 1 && s->api_revision == 2)
        return WCNSS_PRIMA_J250F_1_5_1_2;
    return WCNSS_PRIMA_UNSUPPORTED;
}

size_t wcnss_prima_add_self(uint8_t *out, size_t cap,
                           enum wcnss_prima_profile profile, const uint8_t mac[6])
{
    if (!mac_valid(mac) || !prepare(out, cap, profile, WCNSS_PRIMA_ADD_SELF, 22))
        return 0;
    copy(out + 8, mac, 6);
    put32(out + 18, 1); /* tHalIfacePersona: STA=1, not halPersona STA=0. */
    return 22;
}
size_t wcnss_prima_delete_self(uint8_t *out, size_t cap,
                              enum wcnss_prima_profile profile, const uint8_t mac[6])
{
    if (!mac_valid(mac) || !prepare(out, cap, profile, WCNSS_PRIMA_DELETE_SELF, 14))
        return 0;
    copy(out + 8, mac, 6);
    return 14;
}
size_t wcnss_prima_join(uint8_t *out, size_t cap,
                       enum wcnss_prima_profile profile,
                       const uint8_t bssid[6], const uint8_t mac[6],
                       uint8_t channel, uint8_t power_constraint, int8_t power)
{
    if (!mac_valid(bssid) || !mac_valid(mac) || channel < 1 || channel > 14 ||
        !prepare(out, cap, profile, WCNSS_PRIMA_JOIN, 31)) return 0;
    copy(out + 8, bssid, 6); out[14] = channel;
    copy(out + 15, mac, 6); out[21] = power_constraint;
    /* Secondary channel offset=0 (20 MHz). */
    put32(out + 26, WCNSS_PRIMA_LINK_PREASSOC);
    out[30] = (uint8_t)power;
    return 31;
}
size_t wcnss_prima_link_state(uint8_t *out, size_t cap,
                             enum wcnss_prima_profile profile,
                             const uint8_t bssid[6], const uint8_t mac[6],
                             uint32_t state)
{
    if (!mac_valid(bssid) || !mac_valid(mac) || state > WCNSS_PRIMA_LINK_POSTASSOC ||
        !prepare(out, cap, profile, WCNSS_PRIMA_LINK_STATE, 24)) return 0;
    copy(out + 8, bssid, 6); put32(out + 14, state); copy(out + 18, mac, 6);
    return 24;
}

static int rate_valid(uint16_t rate, int cck)
{
    static const uint8_t rates[12] = {2,4,11,22,12,18,24,36,48,72,96,108};
    if (!rate) return 1;
    if (rate > 255) return 0;
    for (unsigned i = cck ? 0u : 4u; i < (cck ? 4u : 12u); ++i)
        if ((rate & 0x7fu) == rates[i]) return 1;
    return 0;
}
static int sta_valid(const struct wcnss_prima_station *s)
{
    if (!s || !mac_valid(s->bssid) || !mac_valid(s->mac) ||
        s->association_id > 2007 || s->type > 3 || s->action > 1 ||
        s->short_preamble > 1 || s->wmm > 1 || s->ht > 1 ||
        s->channel_width || s->rifs > 1 || s->lsig_protection > 1 ||
        s->max_ampdu > 3 || s->ampdu_density > 7 || s->max_amsdu > 1 ||
        s->short_gi40 > 1 || s->short_gi20 > 1 || s->greenfield > 1 ||
        s->delayed_ba > 1 || s->dsss_cck40 > 1 || s->uapsd > 15 || s->max_sp > 3 ||
        s->mimo_power_save > 3 ||
        (s->encryption != WCNSS_PRIMA_ENCRYPT_NONE &&
         s->encryption != WCNSS_PRIMA_ENCRYPT_CCMP) ||
        (s->rates.mode != 3 && s->rates.mode != 4 && s->rates.mode != 6))
        return 0;
    for (unsigned i = 0; i < 4; ++i) if (!rate_valid(s->rates.cck[i], 1)) return 0;
    for (unsigned i = 0; i < 8; ++i) if (!rate_valid(s->rates.ofdm[i], 0)) return 0;
    return 1;
}
static void encode_sta(uint8_t *p, const struct wcnss_prima_station *s)
{
    copy(p, s->bssid, 6); put16(p + 6, s->association_id);
    p[8] = s->type; p[9] = s->short_preamble; copy(p + 10, s->mac, 6);
    put16(p + 16, s->listen_interval);
    p[18] = s->wmm; p[19] = s->ht; p[20] = s->channel_width;
    p[21] = s->rifs; p[22] = s->lsig_protection; p[23] = s->max_ampdu;
    p[24] = s->ampdu_density; p[25] = s->max_amsdu;
    p[26] = s->short_gi40; p[27] = s->short_gi20;
    /* RMF=0: this implementation does not negotiate PMF. */
    put32(p + 29, s->encryption); p[33] = s->action;
    p[34] = s->uapsd; p[35] = s->max_sp; p[36] = s->greenfield;
    put32(p + 37, s->mimo_power_save); p[41] = s->delayed_ba;
    p[42] = s->ampdu_duration; p[43] = s->dsss_cck40;
    p[44] = s->station_index; p[45] = s->bss_index;
    /* p2p=0, reserved=0. The supported-rate block is LAST in Prima v0. */
    put32(p + 48, s->rates.mode);
    for (unsigned i = 0; i < 4; ++i) put16(p + 52 + i * 2, s->rates.cck[i]);
    for (unsigned i = 0; i < 8; ++i) put16(p + 60 + i * 2, s->rates.ofdm[i]);
    copy(p + 88, s->rates.mcs, 16); put16(p + 104, s->rates.rx_highest_rate);
}
static int bss_valid(const struct wcnss_prima_bss *b)
{
    if (!b || !mac_valid(b->bssid) || !mac_valid(b->self_mac) ||
        b->network_type < 1 || b->network_type > 3 || b->short_slot > 1 ||
        b->coexist_11a > 1 || b->coexist_11b > 1 || b->coexist_11g > 1 ||
        b->coexist_ht20 > 1 || b->coexist_nongreenfield > 1 ||
        b->lsig_protection > 1 || b->rifs > 1 || !b->beacon_interval ||
        b->channel_width || b->channel < 1 || b->channel > 14 ||
        b->extension_channel || b->ssid_length > 32 || b->action > 1 ||
        b->rate_count > 12 || b->ht > 1 || b->obss_protection > 1 ||
        b->ht_operating_mode > 3 || b->dual_cts > 1 || b->hidden_ssid > 1 ||
        b->proxy_probe > 1 || b->edca_valid > 1 || !sta_valid(&b->station))
        return 0;
    for (unsigned i = 0; i < b->rate_count; ++i)
        if (!b->rates[i] || (!rate_valid(b->rates[i], 0) &&
                            !rate_valid(b->rates[i], 1))) return 0;
    return 1;
}
static void encode_bss(uint8_t *p, const struct wcnss_prima_bss *b)
{
    copy(p, b->bssid, 6); copy(p + 6, b->self_mac, 6);
    /* BSS type=infra0; operational mode=STA1. */
    p[16] = 1; put32(p + 17, b->network_type); p[21] = b->short_slot;
    p[22] = b->coexist_11a; p[23] = b->coexist_11b; p[24] = b->coexist_11g;
    p[25] = b->coexist_ht20; p[26] = b->coexist_nongreenfield;
    p[27] = b->lsig_protection; p[28] = b->rifs;
    put16(p + 29, b->beacon_interval); p[31] = b->dtim_period;
    p[32] = b->channel_width; p[33] = b->channel; p[34] = b->extension_channel;
    p[36] = b->ssid_length; copy(p + 37, b->ssid, b->ssid_length);
    p[69] = b->action; p[70] = b->rate_count; copy(p + 71, b->rates, b->rate_count);
    p[83] = b->ht; p[84] = b->obss_protection;
    put32(p + 86, b->ht_operating_mode); p[90] = b->dual_cts;
    p[91] = b->probe_retry; p[92] = b->hidden_ssid; p[93] = b->proxy_probe;
    p[94] = b->edca_valid;
    if (b->edca_valid) copy(p + 95, &b->edca[0][0], 16);
    /* 11R ext valid+key block [111,352) is present and zero (no FT).
     * halPersona STA=0, spectrum management=0. */
    p[354] = (uint8_t)b->tx_mgmt_power; p[355] = (uint8_t)b->max_tx_power;
    encode_sta(p + 356, &b->station);
}
size_t wcnss_prima_config_sta(uint8_t *out, size_t cap,
                             enum wcnss_prima_profile profile,
                             const struct wcnss_prima_station *s)
{
    if (!sta_valid(s) || !prepare(out, cap, profile, WCNSS_PRIMA_CONFIG_STA, 114))
        return 0;
    encode_sta(out + 8, s); return 114;
}
size_t wcnss_prima_config_bss(uint8_t *out, size_t cap,
                             enum wcnss_prima_profile profile,
                             const struct wcnss_prima_bss *b)
{
    if (!bss_valid(b) || !prepare(out, cap, profile, WCNSS_PRIMA_CONFIG_BSS, 470))
        return 0;
    encode_bss(out + 8, b); return 470;
}
size_t wcnss_prima_post_assoc(uint8_t *out, size_t cap,
                             enum wcnss_prima_profile profile,
                             const struct wcnss_prima_station *s,
                             const struct wcnss_prima_bss *b)
{
    if (!sta_valid(s) || !bss_valid(b) || s->type != 0 || !s->association_id ||
        !prepare(out, cap, profile, WCNSS_PRIMA_POST_ASSOC, 576)) return 0;
    encode_sta(out + 8, s); encode_bss(out + 114, b); return 576;
}
size_t wcnss_prima_delete_index(uint8_t *out, size_t cap,
                               enum wcnss_prima_profile profile,
                               enum wcnss_prima_message request, uint8_t index)
{
    if ((request != WCNSS_PRIMA_DELETE_STA && request != WCNSS_PRIMA_DELETE_BSS) ||
        index == WCNSS_PRIMA_INVALID_INDEX || !prepare(out, cap, profile, request, 9))
        return 0;
    out[8] = index; return 9;
}

size_t wcnss_prima_set_ccmp(uint8_t *out, size_t cap,
                           enum wcnss_prima_profile profile,
                           int pairwise, uint8_t index, uint8_t id,
                           const uint8_t key[16], const uint8_t rsc[16])
{
    size_t n = pairwise ? 248u : 243u;
    enum wcnss_prima_message request = pairwise ? WCNSS_PRIMA_SET_STA_KEY : WCNSS_PRIMA_SET_BSS_KEY;
    if ((pairwise != 0 && pairwise != 1) || index == WCNSS_PRIMA_INVALID_INDEX ||
        id > 3 || (pairwise && id) || !key || !prepare(out, cap, profile, request, n))
        return 0;
    uint8_t *p = out + 8;
    size_t k;
    if (pairwise) {
        put16(p, index); put32(p + 2, WCNSS_PRIMA_ENCRYPT_CCMP);
        p[239] = 1; /* singleTidRc on TX, follows stock supported key ABI. */
        k = 11;
    } else {
        p[0] = index; put32(p + 1, WCNSS_PRIMA_ENCRYPT_CCMP); p[5] = 1;
        k = 6;
    }
    p[k] = id; p[k + 1] = (uint8_t)pairwise;
    put32(p + k + 2, pairwise ? 2u : 1u); /* TX_RX pairwise / RX group. */
    if (rsc) copy(p + k + 6, rsc, 16);
    put16(p + k + 23, 16); copy(p + k + 25, key, 16);
    return n;
}
size_t wcnss_prima_remove_ccmp(uint8_t *out, size_t cap,
                              enum wcnss_prima_profile profile,
                              int pairwise, uint8_t index, uint8_t id)
{
    size_t n = pairwise ? 16u : 18u;
    enum wcnss_prima_message request = pairwise ? WCNSS_PRIMA_REMOVE_STA_KEY : WCNSS_PRIMA_REMOVE_BSS_KEY;
    if ((pairwise != 0 && pairwise != 1) || index == WCNSS_PRIMA_INVALID_INDEX ||
        id > 3 || (pairwise && id) || !prepare(out, cap, profile, request, n))
        return 0;
    if (pairwise) {
        put16(out + 8, index); put32(out + 10, WCNSS_PRIMA_ENCRYPT_CCMP);
        out[14] = id; out[15] = 1;
    } else {
        out[8] = index; put32(out + 9, WCNSS_PRIMA_ENCRYPT_CCMP); out[13] = id;
        /* WEP type static=0 (unused for CCMP). */
    }
    return n;
}

size_t wcnss_prima_add_ba_session(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                                  uint16_t sta_index, const uint8_t mac[6],
                                  uint8_t dialog_token, uint8_t tid, uint8_t policy,
                                  uint16_t buffer_size, uint16_t timeout,
                                  uint16_t ssn, uint8_t direction)
{
    if (!mac || tid > 15u || policy > 1u || direction > 1u ||
        !prepare(out, cap, profile, WCNSS_PRIMA_ADD_BA_SESSION, 26))
        return 0;
    put16(out + 8, sta_index);
    copy(out + 10, mac, 6);
    out[16] = dialog_token;
    out[17] = tid;
    out[18] = policy;
    put16(out + 19, buffer_size);
    put16(out + 21, timeout);
    put16(out + 23, ssn);
    out[25] = direction;
    return 26;
}
size_t wcnss_prima_add_ba(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                          uint8_t session_id, uint8_t win_size)
{
    if (!win_size || !prepare(out, cap, profile, WCNSS_PRIMA_ADD_BA, 10))
        return 0;
    out[8] = session_id;
    out[9] = win_size;
    return 10;
}
size_t wcnss_prima_del_ba(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                          uint16_t sta_index, uint8_t tid, uint8_t direction)
{
    if (tid > 15u || direction > 1u ||
        !prepare(out, cap, profile, WCNSS_PRIMA_DEL_BA, 12))
        return 0;
    put16(out + 8, sta_index);
    out[10] = tid;
    out[11] = direction;
    return 12;
}
size_t wcnss_prima_get_stats(uint8_t *out, size_t cap, enum wcnss_prima_profile profile,
                             uint32_t sta_index, uint32_t stats_mask)
{
    if (!prepare(out, cap, profile, WCNSS_PRIMA_GET_STATS, 16))
        return 0;
    put32(out + 8, sta_index);
    put32(out + 12, stats_mask);
    return 16;
}

static void parse_sta(const uint8_t *p, struct wcnss_prima_sta_result *r)
{
    r->status = get32(p); r->station_index = p[4]; r->bss_index = p[5];
    r->dpu_index = p[6]; r->group_dpu_index = p[7]; r->mgmt_dpu_index = p[8];
    r->signature = p[9]; r->group_signature = p[10]; r->mgmt_signature = p[11];
}
static void parse_bss(const uint8_t *p, struct wcnss_prima_bss_result *r)
{
    r->status = get32(p); r->bss_index = p[4]; r->dpu_index = p[5];
    r->signature = p[6]; r->group_dpu_index = p[7]; r->group_signature = p[8];
    r->mgmt_dpu_index = p[9]; r->mgmt_signature = p[10];
    r->station_index = p[11]; r->self_station_index = p[12];
    r->broadcast_station_index = p[13]; copy(r->station_mac, p + 14, 6);
    r->tx_mgmt_power = (int8_t)p[20];
}
int wcnss_prima_parse_response(const uint8_t *p, size_t n,
                               enum wcnss_prima_message request,
                               struct wcnss_prima_response *out)
{
    size_t expected;
    switch (request) {
    case WCNSS_PRIMA_CONFIG_STA: expected = 21; break;
    case WCNSS_PRIMA_CONFIG_BSS: expected = 29; break;
    case WCNSS_PRIMA_POST_ASSOC: expected = 42; break;
    case WCNSS_PRIMA_ADD_SELF: expected = 15; break;
    case WCNSS_PRIMA_DELETE_SELF: expected = 18; break;
    case WCNSS_PRIMA_JOIN:
    case WCNSS_PRIMA_DELETE_STA:
    case WCNSS_PRIMA_DELETE_BSS: expected = 13; break;
    case WCNSS_PRIMA_LINK_STATE:
    case WCNSS_PRIMA_SET_BSS_KEY:
    case WCNSS_PRIMA_SET_STA_KEY:
    case WCNSS_PRIMA_REMOVE_BSS_KEY:
    case WCNSS_PRIMA_REMOVE_STA_KEY: expected = 12; break;
    case WCNSS_PRIMA_ADD_BA_SESSION: expected = 20; break;
    case WCNSS_PRIMA_ADD_BA:
    case WCNSS_PRIMA_DEL_BA: expected = 12; break;
    case WCNSS_PRIMA_GET_STATS: expected = 24; break;
    default: return SMD_BAD;
    }
    int is_varlen = (request == WCNSS_PRIMA_ADD_BA_SESSION ||
                     request == WCNSS_PRIMA_ADD_BA ||
                     request == WCNSS_PRIMA_DEL_BA ||
                     request == WCNSS_PRIMA_GET_STATS);
    if (!p || !out || (is_varlen ? (n < expected) : (n != expected)) ||
        get16(p) != (unsigned)request + 1u ||
        get16(p + 2) != 0 || get32(p + 4) != n) return SMD_BAD;
    struct wcnss_prima_response r;
    zero((uint8_t *)&r, sizeof(r));
    r.status = get32(p + 8);
    switch (request) {
    case WCNSS_PRIMA_CONFIG_STA: parse_sta(p + 8, &r.station); break;
    case WCNSS_PRIMA_CONFIG_BSS: parse_bss(p + 8, &r.bss); break;
    case WCNSS_PRIMA_POST_ASSOC:
        parse_sta(p + 8, &r.station); parse_bss(p + 21, &r.bss);
        if (!r.status) r.status = r.bss.status;
        break;
    case WCNSS_PRIMA_ADD_SELF:
        r.station.status = r.status; r.station.station_index = p[12];
        r.station.dpu_index = p[13]; r.station.signature = p[14]; break;
    case WCNSS_PRIMA_DELETE_SELF: copy(r.self_mac, p + 12, 6); break;
    case WCNSS_PRIMA_DELETE_STA: r.station.station_index = p[12]; break;
    case WCNSS_PRIMA_DELETE_BSS: r.bss.bss_index = p[12]; break;
    case WCNSS_PRIMA_JOIN: r.tx_mgmt_power = (int8_t)p[12]; break;
    case WCNSS_PRIMA_ADD_BA_SESSION:
        r.ba_dialog_token = p[12];
        r.ba_tid = p[13];
        r.ba_buffer_size = p[14];
        r.ba_session_id = p[15];
        r.ba_win_size = p[16];
        r.ba_ssn = get16(p + 18);
        break;
    case WCNSS_PRIMA_ADD_BA:
        r.ba_dialog_token = (n >= 13) ? p[12] : 0;
        break;
    case WCNSS_PRIMA_GET_STATS:
        r.stats_mask = get32(p + 16);
        if ((r.stats_mask & 2u) && n >= 56u) {
            r.stats_max_pwr = get32(p + 36);
            r.stats_tx_rate = get32(p + 44);
            r.stats_mcs_index = get32(p + 48);
            r.stats_tx_rate_flags = get32(p + 52);
        }
        break;
    default: break;
    }
    *out = r;
    return SMD_OK;
}

size_t wcnss_prima_tx_bd(uint8_t *out, size_t cap,
                        enum wcnss_prima_profile profile,
                        const struct wcnss_prima_tx_bd *b)
{
    if (!out || !b || cap < WCNSS_PRIMA_TX_BD_BYTES ||
        profile != WCNSS_PRIMA_J250F_1_5_1_2 ||
        b->header_length < 24 || b->header_length > 36 ||
        b->mpdu_length < b->header_length || b->mpdu_length > 4096 ||
        b->station_index == WCNSS_PRIMA_INVALID_INDEX || b->dpu_signature > 7 ||
        b->queue > 10 || b->tid > 7 || b->sequence_mode > 2 || b->rate_mode > 3 ||
        b->no_encrypt > 1 || b->no_ack > 1 || b->multicast > 1 || b->tx_complete > 1 ||
        (b->route != 25 && b->route != 5)) return 0;
    zero(out, WCNSS_PRIMA_TX_BD_BYTES);
    uint32_t control = ((uint32_t)b->route << 24) |
        ((uint32_t)b->dpu_signature << 21) | ((uint32_t)b->multicast << 7) |
        ((uint32_t)b->tx_complete << 5) | ((uint32_t)b->no_encrypt << 3);
    put_be32(out, control);
    put_be32(out + 12, ((uint32_t)b->header_length << 24) | (48u << 16) |
                        ((48u + b->header_length) << 7));
    put_be32(out + 16, ((uint32_t)b->mpdu_length << 16) |
                        ((uint32_t)b->sequence_mode << 12) | ((uint32_t)b->tid << 8));
    put_be32(out + 20, ((uint32_t)b->dpu_index << 24) |
        ((uint32_t)b->station_index << 16) | ((uint32_t)b->no_ack << 14) |
        ((uint32_t)b->rate_mode << 12) | ((uint32_t)b->queue << 7));
    put_be32(out + 24, UINT32_C(0xbdbdbdbd));
    put_be32(out + 44, b->token);
    return WCNSS_PRIMA_TX_BD_BYTES;
}
