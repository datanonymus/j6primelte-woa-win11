/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_WCNSS_SMD_H
#define J250F_WCNSS_SMD_H
#include <stddef.h>
#include <stdint.h>

#define WCNSS_SMEM_BASE 0x86300000u
#define WCNSS_SMEM_SIZE 0x00100000u
#define WCNSS_DOORBELL 0x0b011008u
#define WCNSS_DOORBELL_MASK 0x00020000u
#define WCNSS_EDGE 6u
#define WCNSS_SMD_MAX_PACKET 4096u
/* One serialized APPS owner. All addresses below are offsets into an existing
 * uncached SMEM mapping. Read/write32 callbacks MUST be aligned atomic MMIO.
 * No allocator, no remote-spinlock acquisition, no takeover of active channels.
 * Discovery assumes published immutable allocations, not concurrent teardown.
 */
struct wcnss_io {
    void *ctx;
    uint8_t (*r8)(void *, uint32_t);
    uint32_t (*r32)(void *, uint32_t);
    void (*w8)(void *, uint32_t, uint8_t);
    void (*w32)(void *, uint32_t, uint32_t);
    void (*fence)(void *);
    void (*notify)(void *);
    uint32_t physical_base, size;
};
enum wcnss_smd_result {
    SMD_OK=0, SMD_AGAIN=1, SMD_NOT_FOUND=2, SMD_BAD=-1,
    SMD_UNSUPPORTED=-2, SMD_BUSY=-3, SMD_PEER_LOST=-4, SMD_SMALL=-5
};
struct wcnss_smd {
    const struct wcnss_io *io;
    uint32_t local, remote, tx, rx, size;
    int owned, opened;
};
/* Finds only packet channels on APPS/WCNSS edge 6. No SMEM writes. */
int wcnss_smd_discover(const struct wcnss_io *, const char *name, struct wcnss_smd *);
/* Fresh close/open handshake, never reclaims an inherited active session. */
int wcnss_smd_begin_open(struct wcnss_smd *);
int wcnss_smd_poll_open(struct wcnss_smd *);
int wcnss_smd_close(struct wcnss_smd *);
int wcnss_smd_send(struct wcnss_smd *, const uint8_t *, size_t);
/* Nonblocking, preserves unread packet if buffer too short; zero-length
 * packet headers are consumed as padding. Only complete packets are returned.
 */
int wcnss_smd_receive(struct wcnss_smd *, uint8_t *, size_t, size_t *);
#endif
