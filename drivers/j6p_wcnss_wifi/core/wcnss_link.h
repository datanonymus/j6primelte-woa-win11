/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_LINK_H
#define J250F_WCNSS_LINK_H
#include "wcnss_smd.h"
/* Version-only laboratory handoff contract, separate from JNW3 trial report. */
/* Default Rev-7 handoff address reference (miniport.c discovers the 4 KB page dynamically from ACPI _CRS). */
#define J250F_REPORT_PHYS 0xA9540000u
#define J250F_REPORT_MAGIC 0x33574E4Au
#define J250F_LIVE_REV 6u
#define J250F_LIVE_STAGE 56u
#define J250F_LIVE_VALUE 0x4556494Cu
#define J250F_EXPECTED_VERSION 0x02010501u
#define J250F_LINK_TIMEOUT (-6)
#define J250F_LINK_DELAY_FAILED (-7)
#define J250F_LINK_WRONG_VERSION (-8)
#define J250F_LINK_DIRTY (-9)
enum wcnss_link_stage { LINK_DISCOVER=1, LINK_OPEN, LINK_SEND, LINK_REPLY, LINK_CLOSE, LINK_COMPLETE };
struct wcnss_link_result { uint32_t version, local, remote; enum wcnss_link_stage stage; int close_result; uint32_t local_state, remote_state; };
/* Check a snapshot of the first eight report words. No hardware writes. */
int wcnss_link_report_valid(const uint32_t words[8]);
/* Passive, serialized version-only transaction. delay returns zero for success.
 * Each polling phase is bounded by attempts; scratch must hold >=4096 bytes.
 * Always close an APPS channel opened by us; never take over active sessions.
 * The result preserves the fresh reply even if the remote close fails. */
int wcnss_link_probe(const struct wcnss_io *, int (*delay)(void *), void *delay_context,
                    unsigned attempts, uint8_t *scratch, size_t capacity,
                    struct wcnss_link_result *result, uint32_t handed_off_local);
#endif
