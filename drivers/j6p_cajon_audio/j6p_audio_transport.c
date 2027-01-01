/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "j6p_audio_render.h"
#include "q6_pcm.h"
#include "cajon_speaker.h"

#define J6P_SPMI_MAP_PHYS       0x0200F800ULL
#define J6P_SPMI_WR_BASE        0x02400000ULL
#define J6P_SPMI_RD_BASE        0x02C00000ULL
#define J6P_SPMI_STRIDE         0x8000U
#define J6P_SPMI_PPID_CODEC0    0x1F0U
#define J6P_SPMI_PPID_CODEC1    0x1F1U

#define J6P_CODEC_DIGITAL_PHYS      0x0C0F0000ULL
#define J6P_CODEC_MUX_PHYS          0x0C051000ULL
#define J6P_TLMM_CDC_PHYS           0x01045000ULL /* GPIO 69..74 */

#define J6P_PCM_PAGE_SIZE       4096U
#define J6P_PCM_DSP_BYTES       (J6P_AUDIO_QUEUED_PERIODS * J6P_PCM_PAGE_SIZE)
#define J6P_PCM_PERIOD_TIME     200000ULL     /* 20 ms in 100 ns units */
#define J6P_PCM_TIMER_GRAN      10000UL       /* 1 ms */

#define J6P_TRACE_MAGIC         0x4C41364AU   /* "J6AL" */
#define J6P_TRACE_HDR_BYTES     16U
#define J6P_RECENT_TRACE_MAX    1000U

#define J6P_SMD_STATE_CLOSED    0U
#define J6P_SMD_STATE_OPENING   1U
#define J6P_SMD_STATE_OPENED    2U
#define J6P_SMD_STATE_CLOSING   4U

/* Integer 1st-order HPF (~135 Hz @ 48 kHz) + 4:1 soft-knee limiter (stock -2 dB in 0x29C) */
#define J6P_HPF_ALPHA_Q15       32199LL
#define J6P_LIMIT_KNEE          28000
#define J6P_LIMIT_CEIL          32000

static inline VOID FullDmb(VOID)
{
    __asm__ volatile("dmb sy" ::: "memory");
}

static inline ULONG Read32(volatile UCHAR *Address)
{
    return *(volatile ULONG *)Address;
}

static inline VOID Write32(volatile UCHAR *Address, ULONG Value)
{
    *(volatile ULONG *)Address = Value;
}

static volatile UCHAR *MapPhys(ULONGLONG Physical, SIZE_T Size)
{
    PHYSICAL_ADDRESS Pa;
    Pa.QuadPart = (LONGLONG)Physical;
    return (volatile UCHAR *)MmMapIoSpace(Pa, Size, MmNonCached);
}

static ULONG PacketWord(const UCHAR *Buf)
{
    return (ULONG)Buf[0] | ((ULONG)Buf[1] << 8) |
           ((ULONG)Buf[2] << 16) | ((ULONG)Buf[3] << 24);
}

static VOID CopyAscii(CHAR *Dst, ULONG DstSize, CONST CHAR *Src)
{
    ULONG I = 0;
    if (!DstSize)
        return;
    if (Src) {
        while (Src[I] && I + 1U < DstSize) {
            Dst[I] = Src[I];
            ++I;
        }
    }
    Dst[I] = '\0';
}

/* -------------------------------------------------------------------------
 * Persistent SMD Transport State (KMUTEX keeps IRQL at PASSIVE_LEVEL!)
 * ------------------------------------------------------------------------- */
typedef struct {
    volatile UCHAR *Smem;
    volatile ULONG *Doorbell;
    volatile UCHAR *Local;
    volatile UCHAR *Remote;
    volatile UCHAR *Tx;
    volatile UCHAR *Rx;
    ULONG           FifoSize;
    BOOLEAN         Opened;
} AUDIO_DEVICE;

typedef struct {
    LONG HpfPrevX;
    LONG HpfPrevY;
} J6P_DSP_STATE;

static J6P_ADSP_HANDOFF gHandoff;
static BOOLEAN          gHandoffValid   = FALSE;
static volatile UCHAR  *gTraceMap       = NULL;
static ULONG            gTraceSize      = 0U;
static KSPIN_LOCK       gTraceLock;
static KMUTEX           gTransportMutex; /* KMUTEX stays PASSIVE_LEVEL for Registry writes! */
static FAST_MUTEX       gDiagRegMutex;
static BOOLEAN          gGlobalsInit    = FALSE;
static AUDIO_DEVICE     gAudioDev;
static ULONG            gAprToken       = 1U;

/* Cached last stage/error strings (updated even if a caller runs at elevated IRQL) */
static CHAR             gLastStage[48];
static ULONG            gLastResult     = 0U;
static CHAR             gLastDetail[160];
static BOOLEAN          gHasError       = FALSE;
static CHAR             gLastErrStage[48];
static ULONG            gLastErrResult  = 0U;
static CHAR             gLastErrDetail[160];

/* Minimal release telemetry exported to Registry outside the hot PCM loop */
static volatile LONG    gPlaySessions     = 0;
static volatile LONG    gUnderrunCount    = 0;
static volatile LONG    gLastStartupMs    = 0;
static volatile LONG    gCodecWarmFlag    = 0;
static volatile LONG    gCodecWarmReused  = 0;

VOID J6pAudioNoteNotify(VOID) {}
VOID J6pAudioNoteStreamOpen(VOID) {}
VOID J6pAudioNoteStreamClose(VOID) {}
VOID J6pAudioNotePowerD3(VOID) {}
VOID J6pAudioNoteAlloc(ULONG RawRequested, ULONG Actual, ULONG Periods, ULONG AllocMode)
{
    UNREFERENCED_PARAMETER(RawRequested);
    UNREFERENCED_PARAMETER(Actual);
    UNREFERENCED_PARAMETER(Periods);
    UNREFERENCED_PARAMETER(AllocMode);
}
VOID J6pAudioNoteGetPosition(ULONG PlayOff, ULONG WriteOff)
{
    UNREFERENCED_PARAMETER(PlayOff);
    UNREFERENCED_PARAMETER(WriteOff);
}
VOID J6pAudioNoteRegNotifBusy(VOID) {}
VOID J6pAudioNoteVolGet(VOID) {}
VOID J6pAudioNoteMuteGet(VOID) {}

/* Fallback contiguous DMA buffer used only if Handoff.PcmPhysAddr == 0 */
static PVOID            gDynPcmVa   = NULL;
static ULONGLONG        gDynPcmPa   = 0ULL;
static ULONG            gDynPcmSize = 0U;

/* Volume (-60..0 dB in 16.16 fixed point) & Mute state */
static volatile LONG    gVolumeDbQ16[2] = { 0, 0 };
static volatile LONG    gMuted          = 0;

static inline ULONG NextAprToken(VOID)
{
    ULONG T = gAprToken++;
    if (T == 0U)
        T = gAprToken++;
    return T;
}

static inline VOID LockTransport(VOID)
{
    KeWaitForSingleObject(&gTransportMutex, Executive, KernelMode, FALSE, NULL);
}

static inline VOID UnlockTransport(VOID)
{
    KeReleaseMutex(&gTransportMutex, FALSE);
}

VOID J6pAudioInitGlobals(VOID)
{
    if (!gGlobalsInit) {
        KeInitializeSpinLock(&gTraceLock);
        KeInitializeMutex(&gTransportMutex, 0U);
        ExInitializeFastMutex(&gDiagRegMutex);
        RtlZeroMemory(&gAudioDev, sizeof(gAudioDev));
        gGlobalsInit = TRUE;
    }
}

VOID J6pAudioSetVolumeDb(ULONG Channel, LONG DbQ16)
{
    if (DbQ16 > J6P_VOL_MAX_DB_Q16) DbQ16 = J6P_VOL_MAX_DB_Q16;
    if (DbQ16 < J6P_VOL_MIN_DB_Q16) DbQ16 = J6P_VOL_MIN_DB_Q16;
    if (Channel == (ULONG)-1 || Channel == 0U)
        __atomic_store_n(&gVolumeDbQ16[0], DbQ16, __ATOMIC_RELEASE);
    if (Channel == (ULONG)-1 || Channel == 1U)
        __atomic_store_n(&gVolumeDbQ16[1], DbQ16, __ATOMIC_RELEASE);
}

LONG J6pAudioGetVolumeDb(ULONG Channel)
{
    ULONG Idx = (Channel == 1U) ? 1U : 0U;
    return __atomic_load_n(&gVolumeDbQ16[Idx], __ATOMIC_ACQUIRE);
}

VOID J6pAudioSetMute(BOOLEAN Muted)
{
    __atomic_store_n(&gMuted, Muted ? 1L : 0L, __ATOMIC_RELEASE);
}

BOOLEAN J6pAudioGetMute(VOID)
{
    return (BOOLEAN)(__atomic_load_n(&gMuted, __ATOMIC_ACQUIRE) != 0L);
}

/* -------------------------------------------------------------------------
 * Diagnostics: 4 KB ring buffer @ 0xA9545000 + Structured Registry Summary
 * ------------------------------------------------------------------------- */
static ULONG AsciiToWide(CONST CHAR *Src, WCHAR *Dst, ULONG MaxChars)
{
    ULONG N = 0;
    if (!MaxChars) return 0;
    if (Src) {
        while (Src[N] && N + 1U < MaxChars) {
            Dst[N] = (WCHAR)(UCHAR)Src[N];
            ++N;
        }
    }
    Dst[N] = 0;
    return N;
}

static HANDLE OpenDiagKey(VOID)
{
    static const WCHAR KeyPath[] =
        L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\j6p_cajon_audio\\Parameters";
    UNICODE_STRING KeyName;
    OBJECT_ATTRIBUTES Oa;
    HANDLE Key = NULL;
    RtlInitUnicodeString(&KeyName, KeyPath);
    InitializeObjectAttributes(&Oa, &KeyName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateKey(&Key, KEY_WRITE, &Oa, 0, NULL, REG_OPTION_NON_VOLATILE, NULL)))
        return NULL;
    return Key;
}

static VOID WriteRegSz(HANDLE Key, CONST WCHAR *Name, CONST CHAR *Ascii)
{
    static WCHAR WBuf[J6P_RECENT_TRACE_MAX + 4U];
    UNICODE_STRING ValName;
    if (gGlobalsInit)
        ExAcquireFastMutex(&gDiagRegMutex);
    ULONG Chars = AsciiToWide(Ascii ? Ascii : "", WBuf, RTL_NUMBER_OF(WBuf));
    RtlInitUnicodeString(&ValName, Name);
    ZwSetValueKey(Key, &ValName, 0, REG_SZ, WBuf, (Chars + 1U) * sizeof(WCHAR));
    if (gGlobalsInit)
        ExReleaseFastMutex(&gDiagRegMutex);
}

static VOID WriteRegDword(HANDLE Key, CONST WCHAR *Name, ULONG Value)
{
    UNICODE_STRING ValName;
    RtlInitUnicodeString(&ValName, Name);
    ZwSetValueKey(Key, &ValName, 0, REG_DWORD, &Value, sizeof(Value));
}

static VOID WriteDiagRegistry(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Detail)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;

    HANDLE Key = OpenDiagKey();
    if (!Key)
        return;

    WriteRegSz(Key, L"LastStage", Stage ? Stage : "");
    WriteRegDword(Key, L"LastResult", (ULONG)Status);
    WriteRegSz(Key, L"LastDetail", Detail ? Detail : "");

    if (!NT_SUCCESS(Status)) {
        WriteRegSz(Key, L"LastErrorStage", Stage ? Stage : "");
        WriteRegDword(Key, L"LastErrorResult", (ULONG)Status);
        WriteRegSz(Key, L"LastErrorDetail", Detail ? Detail : "");
    }

    ZwClose(Key);
}

static VOID FlushDiagSummary(VOID)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;

    HANDLE Key = OpenDiagKey();
    if (!Key)
        return;

    WriteRegDword(Key, L"PlaySessions",    (ULONG)__atomic_load_n(&gPlaySessions, __ATOMIC_ACQUIRE));
    WriteRegDword(Key, L"CodecWarm",       (ULONG)__atomic_load_n(&gCodecWarmFlag, __ATOMIC_ACQUIRE));
    WriteRegDword(Key, L"CodecWarmReused", (ULONG)__atomic_load_n(&gCodecWarmReused, __ATOMIC_ACQUIRE));
    WriteRegDword(Key, L"StartupMs",       (ULONG)__atomic_load_n(&gLastStartupMs, __ATOMIC_ACQUIRE));
    WriteRegDword(Key, L"UnderrunCount",   (ULONG)__atomic_load_n(&gUnderrunCount, __ATOMIC_ACQUIRE));

    if (gGlobalsInit) {
        CHAR Stage[48], Detail[160], ErrStage[48], ErrDetail[160];
        ULONG Res, ErrRes;
        BOOLEAN HasErr;
        KIRQL Irql;

        KeAcquireSpinLock(&gTraceLock, &Irql);
        CopyAscii(Stage, sizeof(Stage), gLastStage);
        CopyAscii(Detail, sizeof(Detail), gLastDetail);
        Res = gLastResult;
        HasErr = gHasError;
        CopyAscii(ErrStage, sizeof(ErrStage), gLastErrStage);
        CopyAscii(ErrDetail, sizeof(ErrDetail), gLastErrDetail);
        ErrRes = gLastErrResult;
        KeReleaseSpinLock(&gTraceLock, Irql);

        if (Stage[0]) {
            WriteRegSz(Key, L"LastStage", Stage);
            WriteRegDword(Key, L"LastResult", Res);
            WriteRegSz(Key, L"LastDetail", Detail);
        }
        if (HasErr) {
            WriteRegSz(Key, L"LastErrorStage", ErrStage);
            WriteRegDword(Key, L"LastErrorResult", ErrRes);
            WriteRegSz(Key, L"LastErrorDetail", ErrDetail);
        }
    }

    if (gTraceMap && gTraceSize >= J6P_TRACE_HDR_BYTES + 32U && gGlobalsInit) {
        static CHAR Tail[J6P_RECENT_TRACE_MAX + 1U];
        static CHAR Rev[J6P_RECENT_TRACE_MAX];
        ULONG OutLen = 0U;
        KIRQL Irql;
        KeAcquireSpinLock(&gTraceLock, &Irql);
        ULONG DataCap = gTraceSize - J6P_TRACE_HDR_BYTES;
        if (Read32(gTraceMap) == J6P_TRACE_MAGIC) {
            ULONG WrOff = Read32(gTraceMap + 4);
            if (WrOff < DataCap) {
                ULONG RevLen = 0U;
                ULONG Cur = WrOff;
                while (RevLen < J6P_RECENT_TRACE_MAX && RevLen < DataCap - 1U) {
                    Cur = (Cur == 0U) ? (DataCap - 1U) : (Cur - 1U);
                    UCHAR Ch = gTraceMap[J6P_TRACE_HDR_BYTES + Cur];
                    if (Ch == 0U)
                        break;
                    Rev[RevLen++] = (CHAR)Ch;
                }
                while (RevLen > 0U)
                    Tail[OutLen++] = Rev[--RevLen];
            }
        }
        KeReleaseSpinLock(&gTraceLock, Irql);
        Tail[OutLen] = '\0';
        WriteRegSz(Key, L"RecentTrace", Tail);
    }

    ZwClose(Key);
}

static VOID WriteTraceRing(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Detail)
{
    if (!gGlobalsInit)
        return;

    CHAR Line[192];
    ULONG Pos = 0;
    CONST CHAR *S = Stage ? Stage : "";
    while (*S && Pos < 40U) Line[Pos++] = *S++;
    Line[Pos++] = ':';
    static const CHAR Hex[] = "0123456789ABCDEF";
    Line[Pos++] = '0';
    Line[Pos++] = 'x';
    for (LONG Shift = 28; Shift >= 0; Shift -= 4)
        Line[Pos++] = Hex[((ULONG)Status >> Shift) & 0xFU];
    if (Detail && Detail[0]) {
        Line[Pos++] = ' ';
        CONST CHAR *D = Detail;
        while (*D && Pos + 2U < sizeof(Line)) Line[Pos++] = *D++;
    }
    Line[Pos++] = '|';

    KIRQL Irql;
    KeAcquireSpinLock(&gTraceLock, &Irql);
    CopyAscii(gLastStage, sizeof(gLastStage), Stage ? Stage : "");
    gLastResult = (ULONG)Status;
    CopyAscii(gLastDetail, sizeof(gLastDetail), Detail ? Detail : "");
    if (!NT_SUCCESS(Status)) {
        gHasError = TRUE;
        CopyAscii(gLastErrStage, sizeof(gLastErrStage), Stage ? Stage : "");
        gLastErrResult = (ULONG)Status;
        CopyAscii(gLastErrDetail, sizeof(gLastErrDetail), Detail ? Detail : "");
    }

    if (gTraceMap && gTraceSize >= J6P_TRACE_HDR_BYTES + 32U) {
        ULONG DataCap = gTraceSize - J6P_TRACE_HDR_BYTES;
        ULONG Magic = Read32(gTraceMap);
        ULONG WrOff = Read32(gTraceMap + 4);
        ULONG Seq   = Read32(gTraceMap + 8);
        if (Magic != J6P_TRACE_MAGIC || WrOff >= DataCap) {
            WrOff = 0U;
            Seq   = 0U;
        }
        for (ULONG I = 0; I < Pos; ++I) {
            gTraceMap[J6P_TRACE_HDR_BYTES + WrOff] = (UCHAR)Line[I];
            WrOff = (WrOff + 1U < DataCap) ? (WrOff + 1U) : 0U;
        }
        gTraceMap[J6P_TRACE_HDR_BYTES + WrOff] = 0;
        Write32(gTraceMap + 4, WrOff);
        Write32(gTraceMap + 8, Seq + 1U);
        Write32(gTraceMap + 12, (ULONG)Status);
        Write32(gTraceMap, J6P_TRACE_MAGIC);
        FullDmb();
    }
    KeReleaseSpinLock(&gTraceLock, Irql);
}

VOID J6pAudioDiagLog(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Detail)
{
    WriteTraceRing(Stage, Status, Detail);
    WriteDiagRegistry(Stage, Status, Detail);
}

VOID J6pAudioDiagLogFmt(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Format, ...)
{
    CHAR Buf[160];
    va_list Ap;
    va_start(Ap, Format);
    int Len = _vsnprintf(Buf, sizeof(Buf) - 1U, Format, Ap);
    va_end(Ap);
    if (Len < 0)
        Buf[sizeof(Buf) - 1U] = '\0';
    else
        Buf[(Len < (int)sizeof(Buf)) ? (SIZE_T)Len : (sizeof(Buf) - 1U)] = '\0';
    J6pAudioDiagLog(Stage, Status, Buf);
}

VOID J6pAudioTraceFmt(CONST CHAR *Stage, NTSTATUS Status, CONST CHAR *Format, ...)
{
    CHAR Buf[160];
    va_list Ap;
    va_start(Ap, Format);
    int Len = _vsnprintf(Buf, sizeof(Buf) - 1U, Format, Ap);
    va_end(Ap);
    if (Len < 0)
        Buf[sizeof(Buf) - 1U] = '\0';
    else
        Buf[(Len < (int)sizeof(Buf)) ? (SIZE_T)Len : (sizeof(Buf) - 1U)] = '\0';
    WriteTraceRing(Stage, Status, Buf);
}

/* -------------------------------------------------------------------------
 * Dynamic Handoff Reader (0xA9541000) & Persistent Transport Mapping
 * ------------------------------------------------------------------------- */
static BOOLEAN IsPow2(ULONG V)
{
    return V != 0U && (V & (V - 1U)) == 0U;
}

NTSTATUS J6pAudioInitHandoff(VOID)
{
    J6pAudioInitGlobals();

    if (gHandoffValid)
        return STATUS_SUCCESS;

    volatile UCHAR *Page = MapPhys(J6P_ADSP_HANDOFF_PHYS, J6P_ADSP_HANDOFF_BYTES);
    if (!Page) {
        WriteDiagRegistry("HANDOFF_MAP", STATUS_INSUFFICIENT_RESOURCES, "MmMapIoSpace(0xA9541000) failed");
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    J6P_ADSP_HANDOFF Ho;
    RtlCopyMemory(&Ho, (const VOID *)Page, sizeof(Ho));
    FullDmb();
    MmUnmapIoSpace((PVOID)Page, J6P_ADSP_HANDOFF_BYTES);

    if (Ho.Magic != J6P_ADSP_MAGIC || Ho.Revision != J6P_ADSP_REV ||
        Ho.State != J6P_ADSP_STATE_LIVE || (Ho.Flags & 3U) != 3U) {
        J6pAudioDiagLogFmt("HANDOFF_INVALID", STATUS_DEVICE_NOT_READY,
            "mag=0x%x rev=%u st=0x%x flg=0x%x", Ho.Magic, Ho.Revision, Ho.State, Ho.Flags);
        return STATUS_DEVICE_NOT_READY;
    }

    if (!IsPow2(Ho.FifoSize) || Ho.FifoSize < 128U ||
        Ho.LocalOff > J6P_SMEM_BYTES - 20U ||
        Ho.RemoteOff > J6P_SMEM_BYTES - 20U ||
        Ho.TxOff > J6P_SMEM_BYTES - Ho.FifoSize ||
        Ho.RxOff > J6P_SMEM_BYTES - Ho.FifoSize ||
        (Ho.LocalOff & 3U) || (Ho.RemoteOff & 3U)) {
        J6pAudioDiagLogFmt("HANDOFF_SMEM_OOB", STATUS_DEVICE_CONFIGURATION_ERROR,
            "loc=0x%x rem=0x%x tx=0x%x rx=0x%x fifo=%u",
            Ho.LocalOff, Ho.RemoteOff, Ho.TxOff, Ho.RxOff, Ho.FifoSize);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    if (Ho.PcmPhysAddr != 0U && ((Ho.PcmPhysAddr & 4095U) || Ho.PcmBytes < J6P_PCM_DSP_BYTES)) {
        J6pAudioDiagLogFmt("HANDOFF_PCM_BAD", STATUS_DEVICE_CONFIGURATION_ERROR,
            "pcm=0x%x bytes=0x%x", Ho.PcmPhysAddr, Ho.PcmBytes);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    if (Ho.TracePhysAddr != 0U && Ho.TraceBytes >= 4096U && !(Ho.TracePhysAddr & 4095U)) {
        gTraceMap = MapPhys((ULONGLONG)Ho.TracePhysAddr, Ho.TraceBytes);
        if (gTraceMap) {
            gTraceSize = Ho.TraceBytes;
            if (Read32(gTraceMap) != J6P_TRACE_MAGIC) {
                RtlZeroMemory((PVOID)gTraceMap, gTraceSize);
                Write32(gTraceMap, J6P_TRACE_MAGIC);
                FullDmb();
            }
        }
    }

    gHandoff = Ho;
    gHandoffValid = TRUE;

    J6pAudioDiagLogFmt("HANDOFF_OK", STATUS_SUCCESS,
        "cid=%u loc=0x%x rem=0x%x fifo=%u pcm=0x%x flg=0x%x",
        Ho.AprCid, Ho.LocalOff, Ho.RemoteOff, Ho.FifoSize, Ho.PcmPhysAddr, Ho.Flags);
    FlushDiagSummary();
    return STATUS_SUCCESS;
}

static NTSTATUS EnsureTransportMapped(VOID)
{
    if (gAudioDev.Smem && gAudioDev.Doorbell)
        return STATUS_SUCCESS;

    if (!gAudioDev.Smem)
        gAudioDev.Smem = MapPhys(J6P_SMEM_BASE, J6P_SMEM_BYTES);
    if (!gAudioDev.Doorbell)
        gAudioDev.Doorbell = (volatile ULONG *)MapPhys(J6P_ADSP_DOORBELL, sizeof(ULONG));

    if (!gAudioDev.Smem || !gAudioDev.Doorbell) {
        J6pAudioDiagLog("SMEM_MAP_FAIL", STATUS_INSUFFICIENT_RESOURCES, "SMEM/Doorbell");
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    gAudioDev.Local    = gAudioDev.Smem + gHandoff.LocalOff;
    gAudioDev.Remote   = gAudioDev.Smem + gHandoff.RemoteOff;
    gAudioDev.Tx       = gAudioDev.Smem + gHandoff.TxOff;
    gAudioDev.Rx       = gAudioDev.Smem + gHandoff.RxOff;
    gAudioDev.FifoSize = gHandoff.FifoSize;
    return STATUS_SUCCESS;
}

/* -------------------------------------------------------------------------
 * Codec MMIO & Hardened Isolated SPMI Access (PPID 0x1F0 / 0x1F1 ONLY)
 * ------------------------------------------------------------------------- */
typedef struct {
    volatile UCHAR *Digital;
    volatile UCHAR *Spmi[2][2];
    ULONG           SpmiPpid[2];
    ULONG           LastPpid;
    ULONG           LastReg;
    ULONG           LastWr;
    ULONG           LastSpmiSt;
} CODEC;

static BOOLEAN CodecTransfer(CODEC *Codec, uint16_t Reg, uint8_t *Value, bool Write)
{
    Codec->LastReg = Reg;
    Codec->LastWr = Write ? 1U : 0U;
    Codec->LastPpid = 0U;
    Codec->LastSpmiSt = 0xFFFFFFFFU;

    if (Reg >= 0x400U)
        return false;

    if (Reg >= 0x200U) {
        if (!Codec->Digital)
            return false;
        volatile UCHAR *Address = Codec->Digital + (Reg - 0x200U);
        if (Write) {
            FullDmb();
            Write32(Address, *Value);
            FullDmb();
        } else {
            *Value = (uint8_t)Read32(Address);
            FullDmb();
        }
        Codec->LastPpid = 0xC0F0U;
        Codec->LastSpmiSt = 1U;
        return true;
    }

    /* Hard SPMI peripheral isolation: allow ONLY PM8937 Codec PPID 0x1F0 and 0x1F1 */
    ULONG Index = (Reg >> 8) & 1U;
    ULONG Ppid = Codec->SpmiPpid[Index];
    Codec->LastPpid = Ppid;
    if (Ppid != J6P_SPMI_PPID_CODEC0 && Ppid != J6P_SPMI_PPID_CODEC1)
        return false;

    volatile UCHAR *Base = Codec->Spmi[Index][Write ? 1 : 0];
    if (!Base)
        return false;

    /* Retry transient SPMI arbiter contention (e.g. concurrent j6p_buttons 20 ms poll) */
    for (ULONG Attempt = 0; Attempt < 6U; ++Attempt) {
        if (Write)
            Write32(Base + 16, *Value);
        Write32(Base + 4, 0);
        FullDmb();
        Write32(Base, (Write ? 0U : (1U << 27)) | (((ULONG)Reg & 0xFFU) << 4));
        FullDmb();

        ULONG St = 0U;
        for (ULONG I = 0; I < 4096U; ++I) {
            St = Read32(Base + 8);
            FullDmb();
            if (St != 0U)
                break;
        }
        Codec->LastSpmiSt = St;
        if (St == 1U) {
            if (!Write) {
                *Value = (uint8_t)Read32(Base + 24);
                FullDmb();
            }
            return true;
        }
        if (Attempt + 1U < 6U)
            KeStallExecutionProcessor(50U * (Attempt + 1U));
    }
    return false;
}

static bool CodecRead(void *Ctx, uint16_t Reg, uint8_t *Value)
{
    return CodecTransfer((CODEC *)Ctx, Reg, Value, false);
}

static bool CodecWrite(void *Ctx, uint16_t Reg, uint8_t Value)
{
    return CodecTransfer((CODEC *)Ctx, Reg, &Value, true);
}

static void CodecDelay(void *Ctx, unsigned Microseconds)
{
    UNREFERENCED_PARAMETER(Ctx);
    LARGE_INTEGER Delay;
    Delay.QuadPart = -(LONGLONG)Microseconds * 10LL;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
}

static BOOLEAN MapCodec(CODEC *Codec)
{
    volatile UCHAR *Table = MapPhys(J6P_SPMI_MAP_PHYS, 1024);
    if (!Table)
        return FALSE;

    for (ULONG Ch = 0; Ch < 256U; ++Ch) {
        ULONG Ppid = (Read32(Table + Ch * 4U) >> 8) & 0xFFFU;
        if (Ppid != J6P_SPMI_PPID_CODEC0 && Ppid != J6P_SPMI_PPID_CODEC1)
            continue;
        ULONG Idx = Ppid - J6P_SPMI_PPID_CODEC0;
        if (!Codec->Spmi[Idx][0]) {
            Codec->Spmi[Idx][0] = MapPhys(J6P_SPMI_RD_BASE + (ULONGLONG)Ch * J6P_SPMI_STRIDE, 32);
            Codec->Spmi[Idx][1] = MapPhys(J6P_SPMI_WR_BASE + (ULONGLONG)Ch * J6P_SPMI_STRIDE, 32);
            Codec->SpmiPpid[Idx] = Ppid;
        }
    }
    MmUnmapIoSpace((PVOID)Table, 1024);
    Codec->Digital = MapPhys(J6P_CODEC_DIGITAL_PHYS, 1024);

    return Codec->Digital &&
           Codec->Spmi[0][0] && Codec->Spmi[0][1] &&
           Codec->Spmi[1][0] && Codec->Spmi[1][1] &&
           Codec->SpmiPpid[0] == J6P_SPMI_PPID_CODEC0 &&
           Codec->SpmiPpid[1] == J6P_SPMI_PPID_CODEC1;
}

static VOID UnmapCodec(CODEC *Codec)
{
    for (ULONG I = 0; I < 2; ++I) {
        for (ULONG J = 0; J < 2; ++J) {
            if (Codec->Spmi[I][J]) {
                MmUnmapIoSpace((PVOID)Codec->Spmi[I][J], 32);
                Codec->Spmi[I][J] = NULL;
            }
        }
        Codec->SpmiPpid[I] = 0;
    }
    if (Codec->Digital) {
        MmUnmapIoSpace((PVOID)Codec->Digital, 1024);
        Codec->Digital = NULL;
    }
}

/* Persistent warm-codec state (modified ONLY under gTransportMutex at PASSIVE_LEVEL) */
static BOOLEAN          gCodecWarm          = FALSE;
static CODEC            gWarmCodec;
static CajonSpeaker     gWarmSpeaker;
static volatile UCHAR  *gWarmMux            = NULL;
static volatile UCHAR  *gWarmTlmm           = NULL;
static ULONG            gWarmSavedMux[2]    = {0};
static ULONG            gWarmSavedPins[6]   = {0};
static BOOLEAN          gWarmMuxSet         = FALSE;
static BOOLEAN          gWarmPinsSet        = FALSE;
static BOOLEAN          gWarmCodecClk       = FALSE;

static VOID TeardownWarmCodecLocked(AUDIO_DEVICE *Audio);

/* -------------------------------------------------------------------------
 * SMD apr_audio_svc Helpers (Persistent in D0, Safe Reopen from remSt=4)
 * ------------------------------------------------------------------------- */
static VOID NotifyAdsp(AUDIO_DEVICE *Audio)
{
    FullDmb();
    *Audio->Doorbell = J6P_ADSP_DOORBELL_BIT;
    FullDmb();
}

static VOID SetSmdState(AUDIO_DEVICE *Audio, ULONG State)
{
    UCHAR Up = (State == J6P_SMD_STATE_OPENED) ? 1U : 0U;
    Audio->Local[4] = Up;
    Audio->Local[5] = Up;
    Audio->Local[6] = Up;
    FullDmb();
    Write32(Audio->Local, State);
    FullDmb();
    Audio->Local[10] = 1U;
    NotifyAdsp(Audio);
}

static VOID Sleep100ns(LONGLONG Hns)
{
    LARGE_INTEGER Delay;
    Delay.QuadPart = -Hns;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
}

static VOID DrainRx(AUDIO_DEVICE *Audio)
{
    ULONG Ring = Audio->FifoSize;
    ULONG RHead = Read32(Audio->Remote + 16);
    FullDmb();
    ULONG RTail = Read32(Audio->Remote + 12);
    if (RHead < Ring && RTail < Ring && RHead != RTail) {
        ULONG Dropped = (RHead - RTail) & (Ring - 1U);
        Write32(Audio->Remote + 12, RHead);
        Audio->Local[9] = 1U;
        NotifyAdsp(Audio);
        J6pAudioDiagLogFmt("SMD_DRAIN", STATUS_SUCCESS, "bytes=%u", Dropped);
    }
}

static NTSTATUS OpenChannel(AUDIO_DEVICE *Audio)
{
    ULONG LocSt = Read32(Audio->Local);
    ULONG RemSt = Read32(Audio->Remote);

    J6pAudioDiagLogFmt("SMD_PRE", STATUS_SUCCESS,
        "locSt=%u remSt=%u lH=%u lT=%u rH=%u rT=%u",
        LocSt, RemSt,
        Read32(Audio->Local + 16), Read32(Audio->Local + 12),
        Read32(Audio->Remote + 16), Read32(Audio->Remote + 12));

    if (LocSt != J6P_SMD_STATE_CLOSED || RemSt == J6P_SMD_STATE_OPENED) {
        SetSmdState(Audio, J6P_SMD_STATE_CLOSED);
        for (ULONG I = 0; I < 500U; ++I) {
            RemSt = Read32(Audio->Remote);
            if (RemSt != J6P_SMD_STATE_OPENED)
                break;
            if ((I % 50U) == 49U)
                NotifyAdsp(Audio);
            Sleep100ns(10000LL);
        }
        LocSt = Read32(Audio->Local);
        RemSt = Read32(Audio->Remote);
    }

    if (LocSt != J6P_SMD_STATE_CLOSED ||
        (RemSt != J6P_SMD_STATE_CLOSED &&
         RemSt != J6P_SMD_STATE_OPENING &&
         RemSt != J6P_SMD_STATE_CLOSING)) {
        J6pAudioDiagLogFmt("SMD_PRE_BUSY", STATUS_DEVICE_BUSY, "locSt=%u remSt=%u", LocSt, RemSt);
        return STATUS_DEVICE_BUSY;
    }

    ULONG Tail = Read32(Audio->Local + 12);
    ULONG RHead = Read32(Audio->Remote + 16);
    if (Tail >= Audio->FifoSize || RHead >= Audio->FifoSize) {
        J6pAudioDiagLog("SMD_IDX_BAD", STATUS_DEVICE_PROTOCOL_ERROR, "pre-open");
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    Write32(Audio->Local + 16, Tail);
    Write32(Audio->Remote + 12, RHead);
    FullDmb();

    Audio->Opened = TRUE;
    BOOLEAN SentOpened = FALSE;
    SetSmdState(Audio, J6P_SMD_STATE_OPENING);

    for (ULONG I = 0; I < 1500U; ++I) {
        RemSt = Read32(Audio->Remote);
        if (RemSt == J6P_SMD_STATE_OPENED)
            break;
        if (!SentOpened && RemSt == J6P_SMD_STATE_OPENING) {
            Tail = Read32(Audio->Local + 12);
            RHead = Read32(Audio->Remote + 16);
            if (Tail < Audio->FifoSize && RHead < Audio->FifoSize) {
                Write32(Audio->Local + 16, Tail);
                Write32(Audio->Remote + 12, RHead);
                FullDmb();
            }
            SetSmdState(Audio, J6P_SMD_STATE_OPENED);
            SentOpened = TRUE;
        } else if ((I % 50U) == 49U) {
            NotifyAdsp(Audio);
        }
        Sleep100ns(10000LL);
    }

    RemSt = Read32(Audio->Remote);
    if (RemSt != J6P_SMD_STATE_OPENED) {
        J6pAudioDiagLogFmt("SMD_OPEN_TO", STATUS_IO_TIMEOUT, "locSt=%u remSt=%u sent2=%u",
            Read32(Audio->Local), RemSt, SentOpened ? 1U : 0U);
        return STATUS_IO_TIMEOUT;
    }

    Tail = Read32(Audio->Local + 12);
    RHead = Read32(Audio->Remote + 16);
    FullDmb();
    if (Tail >= Audio->FifoSize || RHead >= Audio->FifoSize)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    Write32(Audio->Local + 16, Tail);
    Write32(Audio->Remote + 12, RHead);
    FullDmb();
    SetSmdState(Audio, J6P_SMD_STATE_OPENED);

    J6pAudioDiagLogFmt("SMD_OPEN_OK", STATUS_SUCCESS,
        "locSt=%u remSt=%u lH=%u lT=%u rH=%u rT=%u",
        Read32(Audio->Local), Read32(Audio->Remote),
        Read32(Audio->Local + 16), Read32(Audio->Local + 12),
        Read32(Audio->Remote + 16), Read32(Audio->Remote + 12));
    return STATUS_SUCCESS;
}

static VOID CloseChannel(AUDIO_DEVICE *Audio)
{
    if (!Audio->Smem || !Audio->Local || !Audio->Remote || !Audio->Opened)
        return;

    SetSmdState(Audio, J6P_SMD_STATE_CLOSED);
    for (ULONG I = 0; I < 500U; ++I) {
        if (Read32(Audio->Remote) != J6P_SMD_STATE_OPENED)
            break;
        if ((I % 50U) == 49U)
            NotifyAdsp(Audio);
        Sleep100ns(10000LL);
    }
    Audio->Opened = FALSE;
    J6pAudioDiagLogFmt("SMD_CLOSED", STATUS_SUCCESS,
        "locSt=%u remSt=%u lH=%u lT=%u rH=%u rT=%u",
        Read32(Audio->Local), Read32(Audio->Remote),
        Read32(Audio->Local + 16), Read32(Audio->Local + 12),
        Read32(Audio->Remote + 16), Read32(Audio->Remote + 12));
}

VOID J6pAudioCloseTransport(VOID)
{
    if (!gGlobalsInit || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;
    LockTransport();
    if (gCodecWarm || gWarmSpeaker.applied || gWarmCodecClk ||
        gWarmPinsSet || gWarmMuxSet || gWarmTlmm || gWarmMux) {
        TeardownWarmCodecLocked(&gAudioDev);
        J6pAudioDiagLog("WARM_TEARDOWN", STATUS_SUCCESS, "D3/Stop/Shutdown");
    }
    CloseChannel(&gAudioDev);
    UnlockTransport();
    FlushDiagSummary();
}

VOID J6pAudioCleanupHandoff(VOID)
{
    J6pAudioCloseTransport();
    if (gGlobalsInit && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        LockTransport();
        if (gAudioDev.Doorbell) {
            MmUnmapIoSpace((PVOID)gAudioDev.Doorbell, sizeof(ULONG));
            gAudioDev.Doorbell = NULL;
        }
        if (gAudioDev.Smem) {
            MmUnmapIoSpace((PVOID)gAudioDev.Smem, J6P_SMEM_BYTES);
            gAudioDev.Smem = NULL;
        }
        gAudioDev.Local = NULL;
        gAudioDev.Remote = NULL;
        gAudioDev.Tx = NULL;
        gAudioDev.Rx = NULL;
        UnlockTransport();
    }
    if (gDynPcmVa) {
        MmFreeContiguousMemory(gDynPcmVa);
        gDynPcmVa = NULL;
        gDynPcmPa = 0ULL;
        gDynPcmSize = 0U;
    }
    if (gTraceMap) {
        MmUnmapIoSpace((PVOID)gTraceMap, gTraceSize);
        gTraceMap = NULL;
        gTraceSize = 0U;
    }
    gHandoffValid = FALSE;
}

static NTSTATUS SendPacket(AUDIO_DEVICE *Audio, const UCHAR *Request, ULONG Length)
{
    ULONG Ring = Audio->FifoSize;
    ULONG Mask = Ring - 1U;
    ULONG Head = Read32(Audio->Local + 16);
    ULONG Tail = Read32(Audio->Local + 12);

    if (Head >= Ring || Tail >= Ring)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    if (((Tail - Head - 1U) & Mask) < Length + 20U)
        return STATUS_DEVICE_BUSY;

    for (ULONG I = 0; I < 20U + Length; ++I) {
        UCHAR Value = (I == 0U) ? (UCHAR)Length : 0U;
        if (I >= 20U)
            Value = Request[I - 20U];
        Audio->Tx[(Head + I) & Mask] = Value;
    }
    FullDmb();
    Write32(Audio->Local + 16, (Head + 20U + Length) & Mask);
    Audio->Local[8] = 1U;
    NotifyAdsp(Audio);
    return STATUS_SUCCESS;
}

static NTSTATUS ReceivePacket(AUDIO_DEVICE *Audio, const UCHAR *Request,
                              ULONG Expected, UCHAR Reply[128], ULONG *ReplySize, ULONG *Payload,
                              ULONG PendingTokens[J6P_AUDIO_QUEUED_PERIODS],
                              ULONG *InOutPending, J6P_RENDER *Render,
                              ULONG MapHandle, ULONGLONG PcmPhysBase)
{
    ULONG Ring = Audio->FifoSize;
    ULONG Mask = Ring - 1U;
    ULONG MaxPolls = PendingTokens ? 1000U : 500U;
    LONGLONG PollHns = PendingTokens ? 5000LL : 10000LL;

    for (ULONG I = 0; I < MaxPolls; ++I) {
        if (Render && KeReadStateEvent(&Render->Stop) != 0)
            return STATUS_CANCELLED;

        ULONG End = Read32(Audio->Remote + 16);
        FullDmb();
        ULONG Tail = Read32(Audio->Remote + 12);
        if (End >= Ring || Tail >= Ring)
            return STATUS_DEVICE_PROTOCOL_ERROR;

        ULONG Available = (End - Tail) & Mask;
        if (Available >= 20U) {
            UCHAR Prefix[4];
            for (ULONG J = 0; J < 4U; ++J)
                Prefix[J] = Audio->Rx[(Tail + J) & Mask];
            ULONG Size = PacketWord(Prefix);
            if (Size < 20U || Size > 128U)
                return STATUS_DEVICE_PROTOCOL_ERROR;
            if (Available >= 20U + Size) {
                for (ULONG J = 0; J < Size; ++J)
                    Reply[J] = Audio->Rx[(Tail + 20U + J) & Mask];
                FullDmb();
                Write32(Audio->Remote + 12, (Tail + 20U + Size) & Mask);
                Audio->Local[9] = 1U;
                NotifyAdsp(Audio);

                ULONG Offset = ((Reply[0] >> 4) & 15U) * 4U;
                if (Offset < 20U || Offset > Size ||
                    ((ULONG)Reply[2] | ((ULONG)Reply[3] << 8)) != Size)
                    return STATUS_DEVICE_PROTOCOL_ERROR;
                if (Reply[4] != Request[8] || Reply[5] != 4U ||
                    Reply[8] != Request[4] || Reply[9] != 5U)
                    continue;

                ULONG Opcode = PacketWord(Reply + 16);
                ULONG Token = PacketWord(Reply + 12);
                if (PendingTokens && Opcode == 0x10D99U) {
                    BOOLEAN IsStreaming = (Expected == 0x10D99U);
                    for (ULONG Slot = 0; Slot < J6P_AUDIO_QUEUED_PERIODS; ++Slot) {
                        if (!PendingTokens[Slot] || PendingTokens[Slot] != Token)
                            continue;
                        if (Size - Offset < 16U ||
                            PacketWord(Reply + Offset) != (ULONG)(PcmPhysBase + Slot * J6P_PCM_PAGE_SIZE) ||
                            PacketWord(Reply + Offset + 4) != 0U ||
                            PacketWord(Reply + Offset + 8) != MapHandle ||
                            (IsStreaming && PacketWord(Reply + Offset + 12) != 0U)) {
                            return STATUS_DEVICE_PROTOCOL_ERROR;
                        }
                        PendingTokens[Slot] = 0U;
                        if (InOutPending && *InOutPending > 0U)
                            --(*InOutPending);
                        if (IsStreaming && Token == PacketWord(Request + 12))
                            return STATUS_SUCCESS;
                        break;
                    }
                    continue;
                }
                if (Opcode == 0x110E8U) {
                    if (Token != PacketWord(Request + 12)) {
                        ULONG Slot = 0;
                        if (PendingTokens) {
                            while (Slot < J6P_AUDIO_QUEUED_PERIODS && PendingTokens[Slot] != Token)
                                ++Slot;
                        }
                        if (!PendingTokens || !Token || Slot == J6P_AUDIO_QUEUED_PERIODS)
                            continue;
                    }
                    if (Size - Offset < 8U)
                        return STATUS_DEVICE_PROTOCOL_ERROR;
                    if (PacketWord(Reply + Offset) != PacketWord(Request + 16))
                        continue;
                    if (PacketWord(Reply + Offset + 4) != 0U) {
                        J6pAudioDiagLogFmt("APR_ERR", STATUS_DEVICE_PROTOCOL_ERROR,
                            "op=0x%x rc=%u", PacketWord(Request + 16), PacketWord(Reply + Offset + 4));
                        return STATUS_DEVICE_PROTOCOL_ERROR;
                    }
                }
                if (Token != PacketWord(Request + 12))
                    continue;
                if (Opcode == Expected) {
                    *ReplySize = Size;
                    *Payload = Offset;
                    return STATUS_SUCCESS;
                }
                continue;
            }
        }
        Sleep100ns(PollHns);
    }
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS Exchange(AUDIO_DEVICE *Audio, const UCHAR *Request, ULONG Length,
                         ULONG Expected, UCHAR Reply[128], ULONG *ReplySize, ULONG *Payload)
{
    NTSTATUS Status = SendPacket(Audio, Request, Length);
    return NT_SUCCESS(Status)
        ? ReceivePacket(Audio, Request, Expected, Reply, ReplySize, Payload, NULL, NULL, NULL, 0, 0)
        : Status;
}

static VOID TeardownWarmCodecLocked(AUDIO_DEVICE *Audio)
{
    if (gWarmSpeaker.applied) {
        if (!cajon_speaker_disable(&gWarmSpeaker)) {
            J6pAudioDiagLogFmt("WARM_DIS_FAIL", STATUS_DEVICE_PROTOCOL_ERROR,
                "step=%u ppid=0x%x reg=0x%x wr=%u st=0x%x",
                gWarmSpeaker.fail_step, gWarmCodec.LastPpid, gWarmSpeaker.fail_reg,
                gWarmSpeaker.fail_write, gWarmCodec.LastSpmiSt);
        }
        gWarmSpeaker.applied = 0;
    }

    UnmapCodec(&gWarmCodec);

    if (gWarmCodecClk) {
        if (Audio && Audio->Opened && Audio->Local && Audio->Remote &&
            Read32(Audio->Local) == J6P_SMD_STATE_OPENED &&
            Read32(Audio->Remote) == J6P_SMD_STATE_OPENED) {
            UCHAR Request[Q6_MI2S_CLOCK_SIZE], Reply[128];
            ULONG Size, Payload;
            q6_codec_clock(Request, NextAprToken(), false);
            NTSTATUS Ts = Exchange(Audio, Request, Q6_MI2S_CLOCK_SIZE, 0x110E8U, Reply, &Size, &Payload);
            if (!NT_SUCCESS(Ts))
                J6pAudioDiagLog("WARM_TD_CODEC_CLK", Ts, "");
        }
        gWarmCodecClk = FALSE;
    }

    if (gWarmPinsSet && gWarmTlmm) {
        for (ULONG Pin = 0; Pin < 6U; ++Pin)
            Write32(gWarmTlmm + Pin * 4096U, gWarmSavedPins[Pin]);
        FullDmb();
        gWarmPinsSet = FALSE;
    }

    if (gWarmMuxSet && gWarmMux) {
        Write32(gWarmMux, gWarmSavedMux[0]);
        Write32(gWarmMux + 4, gWarmSavedMux[1]);
        FullDmb();
        gWarmMuxSet = FALSE;
    }

    if (gWarmTlmm) {
        MmUnmapIoSpace((PVOID)gWarmTlmm, 0x6000);
        gWarmTlmm = NULL;
    }
    if (gWarmMux) {
        MmUnmapIoSpace((PVOID)gWarmMux, 8);
        gWarmMux = NULL;
    }

    gCodecWarm = FALSE;
    __atomic_store_n(&gCodecWarmFlag, 0L, __ATOMIC_RELEASE);
}

static NTSTATUS ExchangeWithDrain(AUDIO_DEVICE *Audio, const UCHAR *Request, ULONG Length,
                                  ULONG Expected, UCHAR Reply[128], ULONG *ReplySize, ULONG *Payload,
                                  ULONG PendingTokens[J6P_AUDIO_QUEUED_PERIODS], ULONG *InOutPending,
                                  ULONG MapHandle, ULONGLONG PcmPhysBase)
{
    NTSTATUS Status = SendPacket(Audio, Request, Length);
    return NT_SUCCESS(Status)
        ? ReceivePacket(Audio, Request, Expected, Reply, ReplySize, Payload,
                        PendingTokens, InOutPending, NULL, MapHandle, PcmPhysBase)
        : Status;
}

static VOID DrainPendingWrites(AUDIO_DEVICE *Audio,
                               ULONG PendingTokens[J6P_AUDIO_QUEUED_PERIODS],
                               ULONG *InOutPending, ULONG MapHandle, ULONGLONG PcmPhysBase,
                               ULONG TimeoutMs)
{
    UCHAR Reply[128];
    ULONG Ring = Audio->FifoSize;
    ULONG Mask = Ring - 1U;
    ULONG MaxPolls = TimeoutMs * 2U; /* 500 us per poll */

    for (ULONG I = 0; I < MaxPolls && *InOutPending > 0U; ++I) {
        ULONG End = Read32(Audio->Remote + 16);
        FullDmb();
        ULONG Tail = Read32(Audio->Remote + 12);
        if (End >= Ring || Tail >= Ring)
            return;

        ULONG Available = (End - Tail) & Mask;
        if (Available >= 20U) {
            UCHAR Prefix[4];
            for (ULONG J = 0; J < 4U; ++J)
                Prefix[J] = Audio->Rx[(Tail + J) & Mask];
            ULONG Size = PacketWord(Prefix);
            if (Size < 20U || Size > 128U)
                return;
            if (Available >= 20U + Size) {
                for (ULONG J = 0; J < Size; ++J)
                    Reply[J] = Audio->Rx[(Tail + 20U + J) & Mask];
                FullDmb();
                Write32(Audio->Remote + 12, (Tail + 20U + Size) & Mask);
                Audio->Local[9] = 1U;
                NotifyAdsp(Audio);

                ULONG Offset = ((Reply[0] >> 4) & 15U) * 4U;
                if (Offset >= 20U && Offset <= Size &&
                    PacketWord(Reply + 16) == 0x10D99U) {
                    ULONG Token = PacketWord(Reply + 12);
                    for (ULONG Slot = 0; Slot < J6P_AUDIO_QUEUED_PERIODS; ++Slot) {
                        if (!PendingTokens[Slot] || PendingTokens[Slot] != Token)
                            continue;
                        if (Size - Offset >= 16U &&
                            PacketWord(Reply + Offset) == (ULONG)(PcmPhysBase + Slot * J6P_PCM_PAGE_SIZE) &&
                            PacketWord(Reply + Offset + 8) == MapHandle) {
                            PendingTokens[Slot] = 0U;
                            if (*InOutPending > 0U)
                                --(*InOutPending);
                        }
                        break;
                    }
                }
                continue;
            }
        }
        Sleep100ns(5000LL);
    }
}

static NTSTATUS CheckAvcsReady(AUDIO_DEVICE *Audio)
{
    UCHAR Request[Q6_CORE_QUERY_SIZE], Reply[128];
    ULONG Size, Payload;
    ULONG Tok = NextAprToken();
    q6_core_query(Request, Tok);
    NTSTATUS Status = Exchange(Audio, Request, sizeof(Request), 0x1290DU, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) {
        J6pAudioDiagLog("AVCS_QUERY_FAIL", Status, "Exchange(0x1290C)");
        return Status;
    }
    bool Ready = false;
    if (!q6_core_ready(Reply, Size, Tok, &Ready)) {
        J6pAudioDiagLog("AVCS_BAD_RSP", STATUS_DEVICE_PROTOCOL_ERROR, "invalid 0x1290D");
        return STATUS_DEVICE_PROTOCOL_ERROR;
    }
    if (!Ready) {
        J6pAudioDiagLog("AVCS_NOT_READY", STATUS_DEVICE_NOT_READY, "ready=0");
        return STATUS_DEVICE_NOT_READY;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS EnsureTransportOpen(AUDIO_DEVICE *Audio)
{
    if (Audio->Opened &&
        Read32(Audio->Local) == J6P_SMD_STATE_OPENED &&
        Read32(Audio->Remote) == J6P_SMD_STATE_OPENED) {
        DrainRx(Audio);
        NTSTATUS Status = CheckAvcsReady(Audio);
        if (NT_SUCCESS(Status)) {
            J6pAudioDiagLog("SMD_REUSE_OK", STATUS_SUCCESS, "persistent D0 channel");
            return STATUS_SUCCESS;
        }
        TeardownWarmCodecLocked(Audio);
        CloseChannel(Audio);
    }

    NTSTATUS Status = OpenChannel(Audio);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = CheckAvcsReady(Audio);
    if (NT_SUCCESS(Status))
        J6pAudioDiagLog("AVCS_READY", STATUS_SUCCESS, "ready=1");
    return Status;
}

/* Pure-integer QueuePeriod: stereo->mono Q15 + symmetric ~135 Hz HPF + 4:1 soft-knee limiter */
static NTSTATUS QueuePeriod(AUDIO_DEVICE *Audio, J6P_RENDER *Render, volatile UCHAR *OutBuf,
                            ULONG Cursor, ULONGLONG PhysAddr, ULONG MapHandle, ULONG Token,
                            UCHAR *Request, J6P_DSP_STATE *Dsp)
{
    const volatile SHORT *Samples = (const volatile SHORT *)(Render->Ring + Cursor);
    volatile SHORT *Output = (volatile SHORT *)OutBuf;

    LONG PrevX = Dsp->HpfPrevX;
    LONG PrevY = Dsp->HpfPrevY;

    for (ULONG I = 0; I < J6P_AUDIO_PERIOD_BYTES / sizeof(SHORT); I += 2U) {
        SHORT RawL = Samples[I];
        SHORT RawR = Samples[I + 1U];

        /* Unity gain (0 dB): AudioDg.exe handles software volume & mute */
        LONG Mono = ((LONG)RawL + (LONG)RawR) >> 1;

        /* 1st-order HPF (~135 Hz @ 48 kHz), symmetric truncation toward 0 avoids -1 latch */
        LONG Diff = Mono - PrevX;
        LONGLONG Prod = (LONGLONG)(PrevY + Diff) * J6P_HPF_ALPHA_Q15;
        LONG Y = (Prod >= 0) ? (LONG)(Prod >> 15) : (LONG)(-((-Prod) >> 15));
        PrevX = Mono;
        PrevY = Y;

        /* Direct 4:1 soft-knee limiter above +/-28000, hard clamp +/-32000 */
        LONG Out = Y;
        if (Out > J6P_LIMIT_KNEE)
            Out = J6P_LIMIT_KNEE + ((Out - J6P_LIMIT_KNEE) >> 2);
        else if (Out < -J6P_LIMIT_KNEE)
            Out = -J6P_LIMIT_KNEE + ((Out + J6P_LIMIT_KNEE) >> 2);

        if (Out > J6P_LIMIT_CEIL)
            Out = J6P_LIMIT_CEIL;
        else if (Out < -J6P_LIMIT_CEIL)
            Out = -J6P_LIMIT_CEIL;

        SHORT S = (SHORT)Out;
        Output[I] = S;
        Output[I + 1U] = S;
    }

    Dsp->HpfPrevX = PrevX;
    Dsp->HpfPrevY = PrevY;

    FullDmb();
    q6_pcm_write(Request, 1, 1, Token, PhysAddr, MapHandle, J6P_AUDIO_PERIOD_BYTES);
    return SendPacket(Audio, Request, Q6_PCM_WRITE_SIZE);
}

static ULONGLONG RenderTime(VOID)
{
    ULONGLONG Counter;
    return KeQueryInterruptTimePrecise(&Counter);
}

static NTSTATUS AcquirePcmBuffer(volatile UCHAR **OutVa, ULONGLONG *OutPa, BOOLEAN *OutNeedUnmap)
{
    *OutVa = NULL;
    *OutPa = 0ULL;
    *OutNeedUnmap = FALSE;

    if (gHandoff.PcmPhysAddr != 0U) {
        volatile UCHAR *Buf = MapPhys((ULONGLONG)gHandoff.PcmPhysAddr, J6P_PCM_DSP_BYTES);
        if (!Buf)
            return STATUS_INSUFFICIENT_RESOURCES;
        *OutVa = Buf;
        *OutPa = (ULONGLONG)gHandoff.PcmPhysAddr;
        *OutNeedUnmap = TRUE;
        return STATUS_SUCCESS;
    }

    if (!gDynPcmVa) {
        PHYSICAL_ADDRESS Low, High, Boundary;
        Low.QuadPart = 0LL;
        High.QuadPart = 0xFFFFFFFFLL;
        Boundary.QuadPart = 0LL;
        gDynPcmVa = MmAllocateContiguousMemorySpecifyCache(
            J6P_PCM_DSP_BYTES, Low, High, Boundary, MmNonCached);
        if (!gDynPcmVa)
            return STATUS_INSUFFICIENT_RESOURCES;
        PHYSICAL_ADDRESS Pa = MmGetPhysicalAddress(gDynPcmVa);
        if (Pa.QuadPart == 0LL || (ULONGLONG)Pa.QuadPart > 0xFFFFFFFFULL) {
            MmFreeContiguousMemory(gDynPcmVa);
            gDynPcmVa = NULL;
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        gDynPcmPa = (ULONGLONG)Pa.QuadPart;
        gDynPcmSize = J6P_PCM_DSP_BYTES;
    }
    *OutVa = (volatile UCHAR *)gDynPcmVa;
    *OutPa = gDynPcmPa;
    *OutNeedUnmap = FALSE;
    return STATUS_SUCCESS;
}

static NTSTATUS PlayStream(AUDIO_DEVICE *Audio, J6P_RENDER *Render)
{
    UCHAR Request[Q6_MI2S_CONFIG_SIZE], Reply[128];
    ULONG Size, Payload, MapHandle = 0U;
    USHORT Endpoint = 0xFFFFU;
    BOOLEAN StreamOpen = FALSE, Mi2sClk = FALSE, PortOpen = FALSE;
    BOOLEAN TimerRes = FALSE;
    BOOLEAN WarmReuse = gCodecWarm;
    J6P_DSP_STATE Dsp = { 0, 0 };

    volatile UCHAR *Buffer = NULL;
    ULONGLONG PcmPhysBase = 0ULL;
    BOOLEAN NeedUnmapPcm = FALSE;
    NTSTATUS Status = AcquirePcmBuffer(&Buffer, &PcmPhysBase, &NeedUnmapPcm);
    if (!NT_SUCCESS(Status)) {
        J6pAudioDiagLog("PCM_MAP_FAIL", Status, "AcquirePcmBuffer");
        return Status;
    }

    ULONGLONG StartHns = RenderTime();
    UCHAR Writes[J6P_AUDIO_QUEUED_PERIODS][Q6_PCM_WRITE_SIZE];
    ULONG PendingTokens[J6P_AUDIO_QUEUED_PERIODS] = {0};
    ULONG Next;
    {
        KIRQL Irql;
        KeAcquireSpinLock(&Render->PosLock, &Irql);
        Next = Render->Position;
        KeReleaseSpinLock(&Render->PosLock, Irql);
    }
    ULONG Pending = 0U, Slot = 0U;
    ULONG LoopIdx = 0U;

    q6_pcm_open(Request, 1, 1, NextAprToken());
    Status = Exchange(Audio, Request, Q6_PCM_OPEN_SIZE, 0x110E8U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("ASM_OPEN_FAIL", Status, ""); goto cleanup; }
    StreamOpen = TRUE;

    q6_pcm_format(Request, 1, 1, NextAprToken());
    Status = Exchange(Audio, Request, Q6_PCM_FORMAT_SIZE, 0x110E8U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("ASM_FMT_FAIL", Status, ""); goto cleanup; }

    if (!WarmReuse) {
        /* Match msm8952.c:1174-1214: program Mux BEFORE enabling SCLK/MCLK */
        RtlZeroMemory(&gWarmCodec, sizeof(gWarmCodec));
        gWarmMux = MapPhys(J6P_CODEC_MUX_PHYS, 8);
        gWarmTlmm = MapPhys(J6P_TLMM_CDC_PHYS, 0x6000);
        if (!gWarmMux || !gWarmTlmm || !MapCodec(&gWarmCodec)) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
            J6pAudioDiagLog("CODEC_MAP_FAIL", Status, "mux/tlmm/spmi(1F0,1F1)");
            goto cleanup;
        }

        gWarmSavedMux[0] = Read32(gWarmMux);
        gWarmSavedMux[1] = Read32(gWarmMux + 4);
        Write32(gWarmMux, gWarmSavedMux[0] | 0x200000U);
        Write32(gWarmMux + 4, gWarmSavedMux[1] | 0x10000U);
        FullDmb();
        gWarmMuxSet = TRUE;

        q6_mi2s_clock(Request, NextAprToken(), true);
        Status = Exchange(Audio, Request, Q6_MI2S_CLOCK_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("MI2S_CLK_FAIL", Status, ""); goto cleanup; }
        Mi2sClk = TRUE;

        q6_codec_clock(Request, NextAprToken(), true);
        Status = Exchange(Audio, Request, Q6_MI2S_CLOCK_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("CODEC_CLK_FAIL", Status, ""); goto cleanup; }
        gWarmCodecClk = TRUE;
        Sleep100ns(20000LL); /* 2 ms settle after enabling 9.6 MHz MCLK */

        for (ULONG Pin = 0; Pin < 6U; ++Pin) {
            volatile UCHAR *Cfg = gWarmTlmm + Pin * 4096U;
            gWarmSavedPins[Pin] = Read32(Cfg);
            Write32(Cfg, (gWarmSavedPins[Pin] & ~0x3FFU) | (Pin < 4U ? 0xC9U : 0xC5U));
        }
        FullDmb();
        gWarmPinsSet = TRUE;
        Sleep100ns(10000LL); /* 1 ms settle after GPIO routing */
    } else {
        q6_mi2s_clock(Request, NextAprToken(), true);
        Status = Exchange(Audio, Request, Q6_MI2S_CLOCK_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("MI2S_CLK_FAIL", Status, ""); goto cleanup; }
        Mi2sClk = TRUE;
    }

    q6_mi2s_config(Request, NextAprToken());
    Status = Exchange(Audio, Request, Q6_MI2S_CONFIG_SIZE, 0x110E8U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("AFE_CFG_FAIL", Status, ""); goto cleanup; }

    q6_mi2s_control(Request, NextAprToken(), true);
    Status = Exchange(Audio, Request, Q6_MI2S_CONTROL_SIZE, 0x110E8U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("AFE_START_FAIL", Status, ""); goto cleanup; }
    PortOpen = TRUE;

    q6_speaker_open(Request, NextAprToken());
    Status = Exchange(Audio, Request, Q6_SPEAKER_OPEN_SIZE, 0x10329U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("ADM_OPEN_FAIL", Status, ""); goto cleanup; }
    if (Size - Payload < 8U || PacketWord(Reply + Payload) != 0U ||
        (Endpoint = (USHORT)PacketWord(Reply + Payload + 4)) == 0xFFFFU) {
        Status = STATUS_DEVICE_PROTOCOL_ERROR;
        J6pAudioDiagLog("ADM_OPEN_BAD", Status, "");
        goto cleanup;
    }

    q6_speaker_route(Request, NextAprToken(), 1, Endpoint);
    Status = Exchange(Audio, Request, Q6_SPEAKER_ROUTE_SIZE, 0x110E8U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("ADM_ROUTE_FAIL", Status, ""); goto cleanup; }

    q6_pcm_map(Request, NextAprToken(), PcmPhysBase, J6P_PCM_DSP_BYTES);
    Status = Exchange(Audio, Request, Q6_PCM_MAP_SIZE, 0x10D93U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("ASM_MAP_FAIL", Status, ""); goto cleanup; }
    if (Size - Payload < 4U || !(MapHandle = PacketWord(Reply + Payload))) {
        Status = STATUS_DEVICE_PROTOCOL_ERROR;
        J6pAudioDiagLog("ASM_MAP_BAD", Status, "");
        goto cleanup;
    }

    q6_pcm_run(Request, 1, 1, NextAprToken());
    Status = Exchange(Audio, Request, Q6_PCM_RUN_SIZE, 0x110E8U, Reply, &Size, &Payload);
    if (!NT_SUCCESS(Status)) { J6pAudioDiagLog("ASM_RUN_FAIL", Status, ""); goto cleanup; }

    if (!WarmReuse) {
        RtlZeroMemory(&gWarmSpeaker, sizeof(gWarmSpeaker));
        gWarmSpeaker.context  = &gWarmCodec;
        gWarmSpeaker.read     = CodecRead;
        gWarmSpeaker.write    = CodecWrite;
        gWarmSpeaker.delay_us = CodecDelay;

        /* Match J250fAudioTransport.c: bring up Digital/Analog Codec AFTER AFE_START + ASM_RUN */
        if (!cajon_speaker_enable(&gWarmSpeaker)) {
            Status = STATUS_DEVICE_PROTOCOL_ERROR;
            J6pAudioDiagLogFmt("SPEAKER_EN_FAIL", Status,
                "step=%u ppid=0x%x reg=0x%x wr=%u st=0x%x",
                gWarmSpeaker.fail_step, gWarmCodec.LastPpid, gWarmSpeaker.fail_reg,
                gWarmSpeaker.fail_write, gWarmCodec.LastSpmiSt);
            goto cleanup;
        }

        /* Unmute RX3 bit 0 once Codec + ADSP MI2S graph are both live */
        if (!cajon_speaker_unmute(&gWarmSpeaker)) {
            Status = STATUS_DEVICE_PROTOCOL_ERROR;
            J6pAudioDiagLogFmt("SPEAKER_UNMUTE_FAIL", Status,
                "step=%u ppid=0x%x reg=0x%x wr=%u st=0x%x",
                gWarmSpeaker.fail_step, gWarmCodec.LastPpid, gWarmSpeaker.fail_reg,
                gWarmSpeaker.fail_write, gWarmCodec.LastSpmiSt);
            goto cleanup;
        }

        gCodecWarm = TRUE;
        __atomic_store_n(&gCodecWarmFlag, 1L, __ATOMIC_RELEASE);
    } else {
        if (!cajon_speaker_unmute(&gWarmSpeaker)) {
            Status = STATUS_DEVICE_PROTOCOL_ERROR;
            J6pAudioDiagLogFmt("SPEAKER_UNMUTE_FAIL", Status,
                "step=%u ppid=0x%x reg=0x%x wr=%u st=0x%x",
                gWarmSpeaker.fail_step, gWarmCodec.LastPpid, gWarmSpeaker.fail_reg,
                gWarmSpeaker.fail_write, gWarmCodec.LastSpmiSt);
            goto cleanup;
        }
        __atomic_add_fetch(&gCodecWarmReused, 1L, __ATOMIC_RELAXED);
    }

    ExSetTimerResolution(J6P_PCM_TIMER_GRAN, TRUE);
    TimerRes = TRUE;

    while (Pending < J6P_AUDIO_QUEUED_PERIODS) {
        ULONG Enqueue = (Slot + Pending) % J6P_AUDIO_QUEUED_PERIODS;
        ULONG Offset = Enqueue * J6P_PCM_PAGE_SIZE;
        ULONG Tok = NextAprToken();
        PendingTokens[Enqueue] = Tok;
        Status = QueuePeriod(Audio, Render, Buffer + Offset, Next,
                             PcmPhysBase + Offset, MapHandle, Tok, Writes[Enqueue], &Dsp);
        if (!NT_SUCCESS(Status))
            goto cleanup;
        Next += J6P_AUDIO_PERIOD_BYTES;
        if (Next >= Render->Size)
            Next = 0U;
        ++Pending;
    }

    ULONGLONG StreamStartHns = RenderTime();
    ULONG StartupMs = (StreamStartHns >= StartHns)
        ? (ULONG)((StreamStartHns - StartHns) / 10000ULL) : 0U;
    __atomic_store_n(&gLastStartupMs, (LONG)StartupMs, __ATOMIC_RELAXED);
    {
        KIRQL Irql;
        KeAcquireSpinLock(&Render->PosLock, &Irql);
        Render->WritePosition = Next;
        Render->PeriodStartHns = StreamStartHns;
        Render->Streaming = TRUE;
        KeReleaseSpinLock(&Render->PosLock, Irql);
    }

    J6pAudioTraceFmt("PLAYING", STATUS_SUCCESS,
        "s=%d ep=%u stMs=%u warm=%u",
        (LONG)__atomic_load_n(&gPlaySessions, __ATOMIC_RELAXED),
        Endpoint, StartupMs, WarmReuse ? 1U : 0U);

    ULONGLONG Deadline = StreamStartHns + J6P_PCM_PERIOD_TIME;

    while (KeReadStateEvent(&Render->Stop) == 0) {
        if (PendingTokens[Slot]) {
            Status = ReceivePacket(Audio, Writes[Slot], 0x10D99U, Reply, &Size, &Payload,
                                   PendingTokens, &Pending, Render, MapHandle, PcmPhysBase);
            if (Status == STATUS_CANCELLED) {
                Status = STATUS_SUCCESS;
                goto cleanup;
            }
            if (!NT_SUCCESS(Status))
                goto cleanup;
        }

        Slot = (Slot + 1U) % J6P_AUDIO_QUEUED_PERIODS;

        while (Pending < J6P_AUDIO_QUEUED_PERIODS) {
            ULONG Enqueue = (Slot + Pending) % J6P_AUDIO_QUEUED_PERIODS;
            ULONG Offset = Enqueue * J6P_PCM_PAGE_SIZE;
            ULONG Tok = NextAprToken();
            PendingTokens[Enqueue] = Tok;
            Status = QueuePeriod(Audio, Render, Buffer + Offset, Next,
                                 PcmPhysBase + Offset, MapHandle, Tok, Writes[Enqueue], &Dsp);
            if (!NT_SUCCESS(Status))
                goto cleanup;
            Next += J6P_AUDIO_PERIOD_BYTES;
            if (Next >= Render->Size)
                Next = 0U;
            ++Pending;
        }

        if (LoopIdx < 4U) {
            if (LoopIdx == 3U)
                Deadline = RenderTime() + J6P_PCM_PERIOD_TIME;
        } else {
            ULONGLONG Now = RenderTime();
            if (Now < Deadline) {
                LARGE_INTEGER Remaining;
                Remaining.QuadPart = -(LONGLONG)(Deadline - Now);
                if (KeWaitForSingleObject(&Render->Stop, Executive, KernelMode, FALSE, &Remaining) == STATUS_SUCCESS)
                    goto cleanup;
                Deadline += J6P_PCM_PERIOD_TIME;
            } else if (Now > Deadline + J6P_PCM_PERIOD_TIME) {
                __atomic_add_fetch(&gUnderrunCount, 1L, __ATOMIC_RELAXED);
                Deadline = Now;
            } else {
                Deadline += J6P_PCM_PERIOD_TIME;
            }
        }

        ULONG Cursor;
        ULONGLONG PeriodNow = RenderTime();
        {
            KIRQL Irql;
            KeAcquireSpinLock(&Render->PosLock, &Irql);
            Cursor = Render->Position + J6P_AUDIO_PERIOD_BYTES;
            if (Cursor >= Render->Size)
                Cursor = 0U;
            Render->Position = Cursor;
            Render->WritePosition = Next;
            Render->PeriodStartHns = PeriodNow;
            KeReleaseSpinLock(&Render->PosLock, Irql);
        }
        if (Render->PeriodComplete)
            Render->PeriodComplete(Render->Context, Cursor);
        ++LoopIdx;
    }

cleanup:
    {
        KIRQL Irql;
        KeAcquireSpinLock(&Render->PosLock, &Irql);
        Render->Streaming = FALSE;
        Render->PeriodStartHns = 0ULL;
        Render->WritePosition = Render->Position;
        KeReleaseSpinLock(&Render->PosLock, Irql);
    }
    BOOLEAN TeardownErr = FALSE;
    if (TimerRes)
        ExSetTimerResolution(0, FALSE);
    if (gCodecWarm && NT_SUCCESS(Status)) {
        if (!cajon_speaker_mute(&gWarmSpeaker)) {
            J6pAudioDiagLogFmt("SPEAKER_MUTE_FAIL", STATUS_DEVICE_PROTOCOL_ERROR,
                "step=%u ppid=0x%x reg=0x%x wr=%u st=0x%x",
                gWarmSpeaker.fail_step, gWarmCodec.LastPpid, gWarmSpeaker.fail_reg,
                gWarmSpeaker.fail_write, gWarmCodec.LastSpmiSt);
            TeardownErr = TRUE;
        }
    } else if (gWarmSpeaker.applied) {
        if (!cajon_speaker_disable(&gWarmSpeaker)) {
            J6pAudioDiagLogFmt("SPEAKER_DIS_FAIL", STATUS_DEVICE_PROTOCOL_ERROR,
                "step=%u ppid=0x%x reg=0x%x wr=%u st=0x%x",
                gWarmSpeaker.fail_step, gWarmCodec.LastPpid, gWarmSpeaker.fail_reg,
                gWarmSpeaker.fail_write, gWarmCodec.LastSpmiSt);
            TeardownErr = TRUE;
        }
        gWarmSpeaker.applied = 0;
    }
    if (StreamOpen) {
        if (Pending > 0U || MapHandle != 0U) {
            q6_pcm_pause(Request, NextAprToken(), 1, 1);
            NTSTATUS Ts = ExchangeWithDrain(Audio, Request, Q6_PCM_CLOSE_SIZE, 0x110E8U,
                                            Reply, &Size, &Payload,
                                            PendingTokens, &Pending, MapHandle, PcmPhysBase);
            if (!NT_SUCCESS(Ts)) {
                J6pAudioDiagLog("TD_ASM_PAUSE", Ts, "");
                TeardownErr = TRUE;
            }
            q6_pcm_flush(Request, NextAprToken(), 1, 1);
            Ts = ExchangeWithDrain(Audio, Request, Q6_PCM_CLOSE_SIZE, 0x110E8U,
                                   Reply, &Size, &Payload,
                                   PendingTokens, &Pending, MapHandle, PcmPhysBase);
            if (!NT_SUCCESS(Ts)) {
                J6pAudioDiagLog("TD_ASM_FLUSH", Ts, "");
                TeardownErr = TRUE;
            }
            if (Pending > 0U) {
                DrainPendingWrites(Audio, PendingTokens, &Pending, MapHandle, PcmPhysBase, 100U);
                if (Pending > 0U)
                    J6pAudioDiagLogFmt("TD_PEND_REM", STATUS_IO_TIMEOUT, "rem=%u", Pending);
            }
        }
        q6_pcm_close(Request, NextAprToken(), 1, 1);
        NTSTATUS Ts = Exchange(Audio, Request, Q6_PCM_CLOSE_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Ts)) {
            J6pAudioDiagLog("TD_ASM_CLOSE", Ts, "");
            TeardownErr = TRUE;
        }
    }
    if (Endpoint != 0xFFFFU) {
        q6_speaker_close(Request, NextAprToken(), Endpoint);
        NTSTATUS Ts = Exchange(Audio, Request, Q6_PCM_CLOSE_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Ts)) {
            J6pAudioDiagLog("TD_ADM_CLOSE", Ts, "");
            TeardownErr = TRUE;
        }
    }
    if (PortOpen) {
        q6_mi2s_control(Request, NextAprToken(), false);
        NTSTATUS Ts = Exchange(Audio, Request, Q6_MI2S_CONTROL_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Ts)) {
            J6pAudioDiagLog("TD_AFE_STOP", Ts, "");
            TeardownErr = TRUE;
        }
    }
    if (MapHandle) {
        q6_pcm_unmap(Request, NextAprToken(), MapHandle);
        NTSTATUS Ts = Exchange(Audio, Request, Q6_PCM_UNMAP_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Ts)) {
            J6pAudioDiagLog("TD_ASM_UNMAP", Ts, "");
            TeardownErr = TRUE;
        }
    }
    if (Mi2sClk) {
        q6_mi2s_clock(Request, NextAprToken(), false);
        NTSTATUS Ts = Exchange(Audio, Request, Q6_MI2S_CLOCK_SIZE, 0x110E8U, Reply, &Size, &Payload);
        if (!NT_SUCCESS(Ts)) {
            J6pAudioDiagLog("TD_MI2S_CLK", Ts, "");
            TeardownErr = TRUE;
        }
    }
    if (!gCodecWarm || !NT_SUCCESS(Status) || TeardownErr)
        TeardownWarmCodecLocked(Audio);
    DrainRx(Audio);
    if (NeedUnmapPcm && Buffer)
        MmUnmapIoSpace((PVOID)Buffer, J6P_PCM_DSP_BYTES);

    if (TeardownErr && NT_SUCCESS(Status))
        Status = STATUS_DEVICE_PROTOCOL_ERROR;

    J6pAudioDiagLogFmt("STOPPED", Status,
        "s=%d ur=%d warm=%u",
        (LONG)__atomic_load_n(&gPlaySessions, __ATOMIC_RELAXED),
        (LONG)__atomic_load_n(&gUnderrunCount, __ATOMIC_RELAXED),
        gCodecWarm ? 1U : 0U);
    return Status;
}

NTSTATUS J6pAudioRenderPcm(J6P_RENDER *Render)
{
    NTSTATUS Status = J6pAudioInitHandoff();
    if (!NT_SUCCESS(Status))
        return Status;

    __atomic_add_fetch(&gPlaySessions, 1L, __ATOMIC_ACQ_REL);

    LockTransport();
    Status = EnsureTransportMapped();
    if (NT_SUCCESS(Status))
        Status = EnsureTransportOpen(&gAudioDev);
    if (NT_SUCCESS(Status))
        Status = PlayStream(&gAudioDev, Render);

    /* Close SMD on ANY failure so the next session recovers cleanly from scratch */
    if (!NT_SUCCESS(Status))
        CloseChannel(&gAudioDev);
    UnlockTransport();

    FlushDiagSummary();
    return Status;
}
