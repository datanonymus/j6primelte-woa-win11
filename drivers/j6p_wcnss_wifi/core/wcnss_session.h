/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_SESSION_H
#define J250F_WCNSS_SESSION_H
#include "wcnss_smd.h"
#include "wcnss_ctrl.h"
/* Bounded nonblocking state machine. Caller sets a deadline, serializes
 * all access, and closes on errors. No automatic retries after peer loss.
 * Passing NV=NULL is a version-only diagnostic (no RF configuration).
 * Optional NV transfer requires explicit matching stock board calibration.
 */
enum wcnss_session_phase { WS_SEND_VERSION, WS_WAIT_VERSION, WS_SEND_BUILD,
    WS_WAIT_BUILD, WS_SEND_NV, WS_WAIT_NV, WS_WAIT_CBC, WS_DONE, WS_FAILED };
struct wcnss_session {
    enum wcnss_session_phase phase;
    struct wcnss_smd *channel;
    const uint8_t *nv;
    size_t nv_size;
    uint32_t fragments, fragment;
    uint8_t version[4];
    char build[WCNSS_CTRL_BUILD_MAX+1];
    uint8_t packet[WCNSS_CTRL_MAX_PACKET];
    int last_error;
};
int wcnss_session_init(struct wcnss_session *,struct wcnss_smd *,const uint8_t *,size_t);
/* Returns SMD_AGAIN while progressing or waiting, SMD_OK only at WS_DONE. */
int wcnss_session_step(struct wcnss_session *);
#endif
