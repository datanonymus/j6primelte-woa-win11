/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_SCAN_H
#define J250F_WCNSS_SCAN_H
#include "wcnss_hal.h"
#define WCNSS_SCAN_TIMEOUT (-6)
#define WCNSS_SCAN_CANCELLED (-7)
#define WCNSS_SCAN_REJECTED (-8)
#define WCNSS_SCAN_NOT_RUN (-9)
#define WCNSS_SCAN_MAP_FAILED (-11)
#define WCNSS_SCAN_STALE_REPLY (-12)
#define WCNSS_SCAN_NO_STATUS UINT32_MAX
#define WCNSS_SCAN_MAX_CHANNELS 14u
struct wcnss_scan_result {
    int result, end_result, finish_result;
    uint32_t failed_step, failed_status, completed_mask;
    uint32_t end_status, finish_status;
    unsigned completed_channels, last_channel;
};
/* Caller exclusively owns an opened WLAN_CTRL channel with MAC started.
 * delay is one bounded polling interval; harvest, if supplied, drains RX
 * while tuned to a channel and must not send commands. Neither may block
 * indefinitely. Scratch storage is caller-owned (4096 bytes; not stack).
 * All channel numbers must already be permitted by the regulatory domain.
 * No probe requests, TX descriptors, BSS or association are generated here.
 * This synchronous helper does not implement an NDIS operation deadline.
 * The owner must bound total elapsed time, not just each polling interval.
 * On an indeterminate exchange (timeout, malformed/stale reply or peer loss),
 * do not reuse this HAL session for another scan. STOP is only best-effort
 * recovery; it does not prove that the command stream is synchronized.
 */
struct wcnss_scan_ops {
    void *context;
    int (*delay)(void *);
    int (*harvest)(void *, uint8_t);
    unsigned attempts, dwell_ticks;
};
int wcnss_scan_run(struct wcnss_smd *channel, const struct wcnss_scan_ops *ops,
                   const uint8_t *channels, size_t count, uint8_t *scratch,
                   size_t capacity, struct wcnss_scan_result *result);
/* STOP is allowed after a failed/uncertain START or scan, for best-effort
 * recovery. An exact STOP response is required. Never retry a sent command.
 */
int wcnss_mac_stop(struct wcnss_smd *channel, const struct wcnss_scan_ops *ops,
                   uint8_t *scratch, size_t capacity, uint32_t *status);
#endif
