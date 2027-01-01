/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef J6P_AUDIO_RENDER_H
#define J6P_AUDIO_RENDER_H

#include "arm64_wdm_compat.h"

#define J6P_ADSP_HANDOFF_PHYS   0xA9541000ULL
#define J6P_ADSP_HANDOFF_BYTES  4096U
#define J6P_ADSP_MAGIC          0x4441364AU /* "J6AD" */
#define J6P_ADSP_REV            1U
#define J6P_ADSP_STATE_LIVE     0x4556494CU /* "LIVE" */
#define J6P_ADSP_FLAG_AVCS_RDY  0x00000001U
#define J6P_ADSP_FLAG_S4_VOTED  0x00000002U
#define J6P_ADSP_FLAG_SMD_CLEAN 0x00000004U

#define J6P_SMEM_BASE           0x86300000ULL
#define J6P_SMEM_BYTES          0x00100000U
#define J6P_ADSP_DOORBELL       0x0B011008ULL
#define J6P_ADSP_DOORBELL_BIT   0x00000100U /* BIT8 */

#define J6P_AUDIO_PERIOD_BYTES  3840U       /* 20 ms @ 48 kHz, 16-bit, stereo */
#define J6P_AUDIO_QUEUED_PERIODS 3U
#define J6P_AUDIO_PCM_MIN_BYTES (J6P_AUDIO_QUEUED_PERIODS * 4096U)

#define J6P_VOL_MIN_DB_Q16      (-60 * 65536)
#define J6P_VOL_MAX_DB_Q16      0
#define J6P_VOL_STEP_DB_Q16     0x8000      /* 0.5 dB */

typedef struct _J6P_ADSP_HANDOFF {
    ULONG Magic;         /* 0x00: 0x4441364A ("J6AD") */
    ULONG Revision;      /* 0x04: 1 */
    ULONG State;         /* 0x08: 0x4556494C ("LIVE") */
    ULONG Flags;         /* 0x0C: BIT0=AvcsReady, BIT1=S4RailVoted, BIT2=SmdClosedClean */
    ULONG AprCid;        /* 0x10 */
    ULONG LocalOff;      /* 0x14 */
    ULONG RemoteOff;     /* 0x18 */
    ULONG TxOff;         /* 0x1C */
    ULONG RxOff;         /* 0x20 */
    ULONG FifoSize;      /* 0x24 */
    ULONG PcmPhysAddr;   /* 0x28: e.g. 0xA9542000 (0 => dynamic alloc fallback) */
    ULONG PcmBytes;      /* 0x2C: >= 0x3000 */
    ULONG TracePhysAddr; /* 0x30: e.g. 0xA9545000 */
    ULONG TraceBytes;    /* 0x34: 0x1000 */
    ULONG AdspBase;      /* 0x38: 0x8C200000 */
    ULONG AdspSize;      /* 0x3C: 0x01800000 */
} J6P_ADSP_HANDOFF;

_Static_assert(sizeof(J6P_ADSP_HANDOFF) == 0x40, "J6P_ADSP_HANDOFF ABI size must match J6pAdspDxe.c");
_Static_assert(offsetof(J6P_ADSP_HANDOFF, Magic) == 0x00, "Handoff.Magic");
_Static_assert(offsetof(J6P_ADSP_HANDOFF, Flags) == 0x0C, "Handoff.Flags");
_Static_assert(offsetof(J6P_ADSP_HANDOFF, LocalOff) == 0x14, "Handoff.LocalOff");
_Static_assert(offsetof(J6P_ADSP_HANDOFF, TxOff) == 0x1C, "Handoff.TxOff");
_Static_assert(offsetof(J6P_ADSP_HANDOFF, FifoSize) == 0x24, "Handoff.FifoSize");
_Static_assert(offsetof(J6P_ADSP_HANDOFF, PcmPhysAddr) == 0x28, "Handoff.PcmPhysAddr");
_Static_assert(offsetof(J6P_ADSP_HANDOFF, TracePhysAddr) == 0x30, "Handoff.TracePhysAddr");

typedef struct _J6P_RENDER {
    PUCHAR        Ring;
    ULONG         Size;
    KSPIN_LOCK    PosLock;
    ULONG         Position;
    ULONG         WritePosition;
    ULONGLONG     PeriodStartHns;
    BOOLEAN       Streaming;
    KEVENT        Stop;
    VOID          (*PeriodComplete)(PVOID Context, ULONG Position);
    PVOID         Context;
} J6P_RENDER;

VOID     J6pAudioInitGlobals(VOID);
NTSTATUS J6pAudioInitHandoff(VOID);
VOID     J6pAudioCloseTransport(VOID);
VOID     J6pAudioCleanupHandoff(VOID);
NTSTATUS J6pAudioRenderPcm(J6P_RENDER *Render);

VOID     J6pAudioDiagLog(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Detail);
VOID     J6pAudioDiagLogFmt(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Format, ...);
VOID     J6pAudioTraceFmt(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Format, ...);

VOID     J6pAudioSetVolumeDb(ULONG Channel, LONG DbQ16);
LONG     J6pAudioGetVolumeDb(ULONG Channel);
VOID     J6pAudioSetMute(BOOLEAN Muted);
BOOLEAN  J6pAudioGetMute(VOID);

VOID     J6pAudioStopActiveStream(VOID);

VOID     J6pAudioNoteNotify(VOID);
VOID     J6pAudioNoteStreamOpen(VOID);
VOID     J6pAudioNoteStreamClose(VOID);
VOID     J6pAudioNotePowerD3(VOID);
VOID     J6pAudioNoteAlloc(ULONG RawRequested, ULONG Actual, ULONG Periods, ULONG AllocMode);
VOID     J6pAudioNoteGetPosition(ULONG PlayOff, ULONG WriteOff);
VOID     J6pAudioNoteRegNotifBusy(VOID);
VOID     J6pAudioNoteVolGet(VOID);
VOID     J6pAudioNoteMuteGet(VOID);

#endif /* J6P_AUDIO_RENDER_H */
