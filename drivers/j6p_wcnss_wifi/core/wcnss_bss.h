/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_BSS_H
#define J250F_WCNSS_BSS_H
#include "wcnss_dxe.h"
#define WCNSS_BSS_MAX_IE 2304u

struct wcnss_bss {
    uint8_t bssid[6];
    uint8_t ssid[32];
    uint8_t ssid_length;
    uint8_t channel;
    uint16_t beacon_interval;
    uint16_t capability;
    const uint8_t *ies;
    size_t ie_length;
    uint64_t timestamp;
};

/* Parse a received legacy beacon or probe response. IE storage borrows the
 * MPDU. The supported IE list is bounded by WCNSS_BSS_MAX_IE. Empty/all-zero
 * SSID elements are reported as hidden (ssid_length == 0). The advertised
 * channel can differ from receive_channel because adjacent-channel beacons
 * may be decoded. Conflicting DS/HT primary-channel elements are rejected.
 * Output is cleared on failure so old borrowed pointers are not reused. */
int wcnss_bss_parse(const struct wcnss_dxe_mpdu *mpdu, uint8_t receive_channel,
                    struct wcnss_bss *bss);
#endif
