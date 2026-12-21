/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_HAL_H
#define J250F_WCNSS_HAL_H

#include "wcnss_smd.h"

/* WLAN_CTRL MAC startup wire format from Samsung's Prima HAL interface. */
enum {
    WCNSS_HAL_VERSION_LENGTH = 64,
    WCNSS_HAL_START_RESPONSE_SIZE = 144
};

struct wcnss_hal_start_response {
    uint16_t status;
    uint8_t max_stations;
    uint8_t max_bssids;
    uint8_t api_revision;
    uint8_t api_version;
    uint8_t api_minor;
    uint8_t api_major;
    char crm_build[WCNSS_HAL_VERSION_LENGTH + 1];
    char wlan_build[WCNSS_HAL_VERSION_LENGTH + 1];
};

/* Append a Prima configuration TLV. Return its size or zero on error. */
size_t wcnss_hal_cfg_tlv(uint8_t *out, size_t capacity, uint16_t type,
                        const uint8_t *value, uint16_t value_size);
size_t wcnss_hal_cfg_u32(uint8_t *out, size_t capacity, uint16_t type,
                        uint32_t value);

/* Use the board's production HAL TLV configuration after NV setup. */
size_t wcnss_hal_start_request(uint8_t *out, size_t capacity,
                               const uint8_t *config, size_t config_size);
int wcnss_hal_parse_start(const uint8_t *packet, size_t length,
                          struct wcnss_hal_start_response *response);

enum wcnss_hal_phase {
    WCNSS_HAL_IDLE,
    WCNSS_HAL_SEND_START,
    WCNSS_HAL_WAIT_START,
    WCNSS_HAL_STARTED,
    WCNSS_HAL_FAILED
};

struct wcnss_hal_session {
    struct wcnss_smd *channel;
    enum wcnss_hal_phase phase;
    size_t packet_size;
    int error;
    uint8_t packet[WCNSS_SMD_MAX_PACKET];
    struct wcnss_hal_start_response response;
};

/* Use a dedicated, opened WLAN_CTRL channel after calibration completes.
 * The caller serializes access, imposes a timeout and closes on failure. */
int wcnss_hal_prepare_start(struct wcnss_hal_session *session,
                            struct wcnss_smd *channel,
                            const uint8_t *config, size_t config_size);
int wcnss_hal_poll_start(struct wcnss_hal_session *session);

enum wcnss_hal_scan_step {
    WCNSS_HAL_SCAN_INIT = 4,
    WCNSS_HAL_SCAN_CHANNEL = 6,
    WCNSS_HAL_SCAN_END_CHANNEL = 8,
    WCNSS_HAL_SCAN_FINISH = 10
};

/* Unassociated STA legacy scan commands for the stock J250F ABI.
 * The caller supplies channels permitted by the active regulatory domain. */
size_t wcnss_hal_scan_request_ex(uint8_t *out, size_t capacity,
                                 enum wcnss_hal_scan_step step,
                                 uint8_t channel, uint8_t bss_index);
size_t wcnss_hal_scan_request(uint8_t *out, size_t capacity,
                              enum wcnss_hal_scan_step step, uint8_t channel);
int wcnss_hal_scan_response(const uint8_t *packet, size_t length,
                            enum wcnss_hal_scan_step step, uint32_t *status);

#endif
