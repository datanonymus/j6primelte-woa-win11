/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_hal.h"

enum {
    HAL_HEADER_SIZE = 8,
    HAL_START_FIXED_SIZE = 16,
    HAL_START_RESPONSE = 1,
    HAL_AVOID_FREQ_RANGE_IND = 233,
    HAL_STATUS_OFFSET = 8,
    HAL_CRM_OFFSET = 16,
    HAL_WLAN_OFFSET = HAL_CRM_OFFSET + WCNSS_HAL_VERSION_LENGTH
};

static uint16_t read16(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
}

static uint32_t read32(const uint8_t *bytes)
{
    return (uint32_t)read16(bytes) | ((uint32_t)read16(bytes + 2) << 16);
}

static void write32(uint8_t *bytes, uint32_t value)
{
    for (unsigned index = 0; index < 4; ++index)
        bytes[index] = (uint8_t)(value >> (index * 8));
}

size_t wcnss_hal_cfg_tlv(uint8_t *out, size_t capacity, uint16_t type,
                        const uint8_t *value, uint16_t value_size)
{
    const unsigned padding = (4u - (value_size & 3u)) & 3u;
    const size_t total = HAL_HEADER_SIZE + (size_t)value_size + padding;
    if (!out || !value || !value_size || capacity < total)
        return 0;
    write32(out, (uint32_t)type | ((uint32_t)value_size << 16));
    write32(out + 4, padding);
    for (size_t index = 0; index < value_size; ++index)
        out[HAL_HEADER_SIZE + index] = value[index];
    for (unsigned index = 0; index < padding; ++index)
        out[HAL_HEADER_SIZE + value_size + index] = 0;
    return total;
}

size_t wcnss_hal_cfg_u32(uint8_t *out, size_t capacity, uint16_t type,
                        uint32_t value)
{
    uint8_t bytes[4];
    write32(bytes, value);
    return wcnss_hal_cfg_tlv(out, capacity, type, bytes, sizeof(bytes));
}

size_t wcnss_hal_start_request(uint8_t *out, size_t capacity,
                               const uint8_t *config, size_t config_size)
{
    if (!out || !config || !config_size ||
        config_size > WCNSS_SMD_MAX_PACKET - HAL_START_FIXED_SIZE ||
        capacity < HAL_START_FIXED_SIZE + config_size)
        return 0;

    size_t packet_size = HAL_START_FIXED_SIZE + config_size;
    write32(out, 0); /* START_REQ, message version 0. */
    write32(out + 4, (uint32_t)packet_size);
    write32(out + HAL_HEADER_SIZE, 0); /* Production driver mode. */
    write32(out + 12, (uint32_t)config_size);
    for (size_t index = 0; index < config_size; ++index)
        out[HAL_START_FIXED_SIZE + index] = config[index];
    return packet_size;
}

static void read_version(char *out, const uint8_t *bytes)
{
    for (size_t index = 0; index < WCNSS_HAL_VERSION_LENGTH; ++index)
        out[index] = (char)bytes[index];
    out[WCNSS_HAL_VERSION_LENGTH] = '\0';
}

int wcnss_hal_parse_start(const uint8_t *packet, size_t length,
                          struct wcnss_hal_start_response *response)
{
    if (!packet || !response || length != WCNSS_HAL_START_RESPONSE_SIZE ||
        read16(packet) != HAL_START_RESPONSE || read16(packet + 2) > 1 ||
        read32(packet + 4) != length)
        return SMD_BAD;

    response->status = read16(packet + HAL_STATUS_OFFSET);
    response->max_stations = packet[10];
    response->max_bssids = packet[11];
    response->api_revision = packet[12];
    response->api_version = packet[13];
    response->api_minor = packet[14];
    response->api_major = packet[15];
    read_version(response->crm_build, packet + HAL_CRM_OFFSET);
    read_version(response->wlan_build, packet + HAL_WLAN_OFFSET);
    return SMD_OK;
}

int wcnss_hal_prepare_start(struct wcnss_hal_session *session,
                            struct wcnss_smd *channel,
                            const uint8_t *config, size_t config_size)
{
    if (!session || session->phase != WCNSS_HAL_IDLE ||
        !channel || !channel->opened)
        return SMD_BAD;
    size_t size = wcnss_hal_start_request(session->packet,
                                           sizeof(session->packet),
                                           config, config_size);
    if (!size || channel->size < size + 24u)
        return SMD_SMALL;
    session->channel = channel;
    session->packet_size = size;
    session->phase = WCNSS_HAL_SEND_START;
    return SMD_OK;
}

int wcnss_hal_poll_start(struct wcnss_hal_session *session)
{
    if (!session || session->phase == WCNSS_HAL_IDLE)
        return SMD_BAD;
    if (session->phase == WCNSS_HAL_STARTED)
        return SMD_OK;
    if (session->phase == WCNSS_HAL_FAILED)
        return session->error;

    int result;
    if (session->phase == WCNSS_HAL_SEND_START) {
        result = wcnss_smd_send(session->channel, session->packet,
                               session->packet_size);
        if (result == SMD_OK) {
            session->phase = WCNSS_HAL_WAIT_START;
            return SMD_AGAIN;
        }
    } else {
        size_t length;
        result = wcnss_smd_receive(session->channel, session->packet,
                                   sizeof(session->packet), &length);
        if (result == SMD_OK) {
            /* Pronto can publish its frequency avoidance list before the
             * START response. It is an indication, not a transaction reply. */
            if (length == 132 && read16(session->packet) == HAL_AVOID_FREQ_RANGE_IND &&
                read32(session->packet + 4) == length)
                return SMD_AGAIN;
            result = wcnss_hal_parse_start(session->packet, length,
                                           &session->response);
            if (result == SMD_OK && session->response.status)
                result = SMD_UNSUPPORTED;
            if (result == SMD_OK) {
                session->phase = WCNSS_HAL_STARTED;
                return SMD_OK;
            }
        }
    }

    if (result != SMD_AGAIN) {
        session->error = result;
        session->phase = WCNSS_HAL_FAILED;
    }
    return result;
}

size_t wcnss_hal_scan_request_ex(uint8_t *out, size_t capacity,
                                 enum wcnss_hal_scan_step step,
                                 uint8_t channel, uint8_t bss_index)
{
    size_t size;
    switch (step) {
    case WCNSS_HAL_SCAN_INIT: size = 48; break;
    case WCNSS_HAL_SCAN_CHANNEL:
    case WCNSS_HAL_SCAN_END_CHANNEL: size = 9; break;
    case WCNSS_HAL_SCAN_FINISH: size = 53; break;
    default: return 0;
    }
    if (!out || capacity < size ||
        (size == 9 && (!channel || channel > 14)) ||
        (step == WCNSS_HAL_SCAN_FINISH && channel > 14) ||
        (channel && step == WCNSS_HAL_SCAN_INIT))
        return 0;
    for (size_t index = 0; index < size; ++index)
        out[index] = 0;
    write32(out, step);
    write32(out + 4, (uint32_t)size);
    if (size == 9)
        out[8] = channel;
    else {
        write32(out + 8, 2); /* eHAL_SYS_MODE_SCAN */
        if (step == WCNSS_HAL_SCAN_INIT && bss_index != 255) {
            out[18] = 1;         /* notify active BSS */
            out[19] = 2;         /* frame_type: Data Null */
            out[45] = bss_index; /* scan_entry.bss_index[0] */
            out[47] = 1;         /* scan_entry.active_bss_count */
        } else if (step == WCNSS_HAL_SCAN_FINISH) {
            out[12] = channel;   /* oper_channel */
            if (bss_index != 255) {
                out[23] = 1;         /* notify active BSS */
                out[24] = 2;         /* frame_type: Data Null */
                out[50] = bss_index; /* scan_entry.bss_index[0] */
                out[52] = 1;         /* scan_entry.active_bss_count */
            }
        }
    }
    return size;
}

size_t wcnss_hal_scan_request(uint8_t *out, size_t capacity,
                              enum wcnss_hal_scan_step step, uint8_t channel)
{
    return wcnss_hal_scan_request_ex(out, capacity, step, channel, 255);
}

int wcnss_hal_scan_response(const uint8_t *packet, size_t length,
                            enum wcnss_hal_scan_step step, uint32_t *status)
{
    size_t expected;
    switch (step) {
    case WCNSS_HAL_SCAN_CHANNEL: expected = 21; break;
    case WCNSS_HAL_SCAN_INIT:
    case WCNSS_HAL_SCAN_END_CHANNEL:
    case WCNSS_HAL_SCAN_FINISH: expected = 12; break;
    default: return SMD_BAD;
    }
    if (!packet || !status || length != expected ||
        read16(packet) != step + 1 || read16(packet + 2) > 1 ||
        read32(packet + 4) != length)
        return SMD_BAD;
    *status = read32(packet + 8);
    return SMD_OK;
}
