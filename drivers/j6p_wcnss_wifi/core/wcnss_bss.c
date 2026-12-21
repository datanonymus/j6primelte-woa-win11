/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_bss.h"

static uint16_t read16(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
}

int wcnss_bss_parse(const struct wcnss_dxe_mpdu *mpdu, uint8_t receive_channel,
                    struct wcnss_bss *bss)
{
    if (!bss) return -1;
    *bss = (struct wcnss_bss){0};
    if (!mpdu || !mpdu->header || mpdu->header_size != 24 ||
        !mpdu->payload || mpdu->payload_size < 12 ||
        mpdu->payload_size - 12 > WCNSS_BSS_MAX_IE ||
        !receive_channel || receive_channel > 14)
        return -1;

    uint16_t frame_control = read16(mpdu->header);
    if (((frame_control & 255) != 0x80 && (frame_control & 255) != 0x50) ||
        (frame_control & 0xc700) || (mpdu->header[22] & 15) ||
        (mpdu->header[16] & 1))
        return -1;

    unsigned bssid_nonzero = 0;
    for (unsigned i = 0; i < 6; ++i) bssid_nonzero |= mpdu->header[16 + i];
    if (!bssid_nonzero) return -1;

    const uint8_t *ies = mpdu->payload + 12;
    size_t remaining = mpdu->payload_size - 12;
    const uint8_t *ssid = 0;
    uint8_t ssid_length = 0, channel = receive_channel;
    int channel_seen = 0, ht_seen = 0;
    uint8_t ds_channel = 0, ht_channel = 0;
    for (const uint8_t *ie = ies; remaining; ) {
        if (remaining < 2 || ie[1] > remaining - 2)
            return -1;
        size_t length = ie[1];
        if (ie[0] == 0) {
            if (ssid || length > sizeof(bss->ssid))
                return -1;
            ssid = ie + 2;
            ssid_length = (uint8_t)length;
        } else if (ie[0] == 3) {
            if (channel_seen || length != 1 || !ie[2] || ie[2] > 14)
                return -1;
            channel_seen = 1;
            ds_channel = ie[2];
        } else if (ie[0] == 61) {
            /* Legacy HT Operation: 1-byte primary channel and 21 other bytes. */
            if (ht_seen || length != 22 || !ie[2] || ie[2] > 14)
                return -1;
            ht_seen = 1;
            ht_channel = ie[2];
        }
        ie += 2 + length;
        remaining -= 2 + length;
    }
    if (!ssid)
        return -1;
    if (channel_seen && ht_seen && ds_channel != ht_channel) return -1;
    if (channel_seen) channel = ds_channel;
    else if (ht_seen) channel = ht_channel;
    unsigned ssid_nonzero = 0;
    for (unsigned i = 0; i < ssid_length; ++i) ssid_nonzero |= ssid[i];
    if (!ssid_nonzero) ssid_length = 0;

    for (unsigned i = 0; i < sizeof(bss->bssid); ++i)
        bss->bssid[i] = mpdu->header[16 + i];
    for (unsigned i = 0; i < sizeof(bss->ssid); ++i)
        bss->ssid[i] = i < ssid_length ? ssid[i] : 0;
    bss->ssid_length = ssid_length;
    bss->channel = channel;
    bss->beacon_interval = read16(mpdu->payload + 8);
    bss->capability = read16(mpdu->payload + 10);
    bss->ies = ies;
    bss->ie_length = mpdu->payload_size - 12;
    for (unsigned i = 0; i < 8; ++i)
        bss->timestamp |= (uint64_t)mpdu->payload[i] << (8 * i);
    return 0;
}
