/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_CTRL_H
#define J250F_WCNSS_CTRL_H
#include <stddef.h>
#include <stdint.h>

#define WCNSS_CTRL_HEADER_SIZE 8u
#define WCNSS_CTRL_NV_HEADER_SIZE 16u
#define WCNSS_CTRL_NV_FRAGMENT_SIZE 3072u
#define WCNSS_CTRL_NV_PACKET_MAX (WCNSS_CTRL_NV_HEADER_SIZE + WCNSS_CTRL_NV_FRAGMENT_SIZE)
#define WCNSS_CTRL_MAX_PACKET 4096u
#define WCNSS_CTRL_BUILD_MAX 256u

enum wcnss_ctrl_type {
    WCNSS_CTRL_VERSION_REQ = 0x01000000u,
    WCNSS_CTRL_VERSION_RSP = 0x01000001u,
    WCNSS_CTRL_NV_REQ      = 0x01000002u,
    WCNSS_CTRL_NV_RSP      = 0x01000003u,
    WCNSS_CTRL_CAL_UPLOAD  = 0x01000004u,
    WCNSS_CTRL_CAL_RSP    = 0x01000007u,
    WCNSS_CTRL_BUILD_REQ  = 0x01000009u,
    WCNSS_CTRL_BUILD_RSP  = 0x0100000au,
    WCNSS_CTRL_CBC_IND    = 0x0100000cu
};
enum wcnss_ctrl_result {
    WCNSS_CTRL_OK = 0,
    WCNSS_CTRL_INVALID = -1,
    WCNSS_CTRL_NO_SPACE = -2,
    WCNSS_CTRL_UNSUPPORTED = -3
};
/* Returned payload borrows storage from the input packet. */
struct wcnss_ctrl_response {
    uint32_t type;
    const uint8_t *payload;
    size_t payload_size;
};

/* Encode VERSION_REQ or BUILD_REQ (8 bytes). Return zero on error. */
size_t wcnss_ctrl_query(uint32_t type, uint8_t *out, size_t capacity);
/* Return fragment count, or zero for an invalid/too-large stock NV file. */
uint32_t wcnss_ctrl_nv_count(size_t stock_nv_size);
/* The stock NV file starts with a 4-byte validity bitmap (not sent).
 * Caller MUST supply the correct board/revision NV data. Do not claim
 * calibration reception unless that separate protocol is implemented.
 * Input/output must not overlap. On error, *written is set to zero.
 */
int wcnss_ctrl_nv_packet(const uint8_t *stock_nv, size_t stock_nv_size,
                         uint32_t index, int can_receive_calibration,
                         uint8_t *out, size_t capacity, size_t *written);
/* Validate a single, already-reassembled SMD packet, not SMD FIFO framing.
 * Supported: version, build version, one-byte NV/CAL status, empty CBC.
 * Calibration upload and all other message types are not implemented.
 */
int wcnss_ctrl_parse(const uint8_t *packet, size_t length,
                     struct wcnss_ctrl_response *response);
#endif
