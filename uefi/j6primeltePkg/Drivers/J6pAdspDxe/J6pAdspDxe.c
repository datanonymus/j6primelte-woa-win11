/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * J6pAdspDxe.c - Phase 5B-1 Opt-In Non-Fatal AArch64 ADSP PIL + APR Smoke Probe
 * Target: Samsung Galaxy J6+ (SM-J610F / j6primelte / MSM8917 Rev06)
 *
 * Strictly opt-in via \EFI\j6p_fw\adsp\adsp_probe.flag on GPT ESP (p50).
 * Runs strictly AFTER J6pWcnssDxe signals mJ6pWcnssDoneProtocolGuid so RPM-SMD
 * rails (S2/CX), shared XO, and scm_* clocks are already settled.
 *
 * Verifies:
 *   1. Relocatable ELF32 Hexagon adsp.mdt load into 0x8C200000..0x8DA00000 (+0x02000000)
 *   2. TrustZone SMC64/SMC32 PAS_ID=1 (INIT_IMAGE -> MEM_SETUP -> AUTH_AND_RESET)
 *   3. SMEM 0x86300000 TOC discovery of "apr_audio_svc" (edge 1, type 0x201)
 *   4. SMD handshake + APCS IPC doorbell 0x0B011008 BIT8 (0x100)
 *   5. APR AVCS_GET_STATE (0x1290C) -> AVCS_GET_STATE_RESPONSE (0x1290D) ready=1
 *   6. Clean SMD close + PAS_SHUTDOWN(1) + \EFI\j6p_fw\adsp\adsp_probe.log flush
 *
 * 100% NON-FATAL: always returns EFI_SUCCESS so Windows 11 boots normally.
 */

#include <Uefi.h>

#include <Library/ArmSmcLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Guid/Gpt.h>
#include <Protocol/SimpleFileSystem.h>

// Ordering protocol installed by J6pWcnssDxe after rail/XO/WCNSS/SDCC2/USB init
STATIC CONST EFI_GUID mJ6pWcnssDoneProtocolGuid = {
  0x6A10F610, 0xAD50, 0x4B51, { 0x9E, 0x10, 0xA5, 0xD0, 0x5B, 0x01, 0x00, 0x01 }
};

// Hardware constants verified against j6primelte_rev06.dts & MemoryMapLib.c
#define J6P_ADSP_FW_BASE        0x8C200000ULL
#define J6P_ADSP_FW_SIZE        0x01800000ULL
#define J6P_ADSP_FW_END         (J6P_ADSP_FW_BASE + J6P_ADSP_FW_SIZE)
#define J6P_ADSP_EXP_MIN_PA     0x8A200000U
#define J6P_ADSP_PAS_ID         1U
#define J6P_ADSP_MAX_MDT        65536U
#define J6P_ADSP_MAX_SEGS       64U

#define J6P_SMEM_BASE           0x86300000U
#define J6P_SMEM_BYTES          0x00100000U
#define J6P_SMEM_TOC_OFFSET     (J6P_SMEM_BYTES - 4096U)
#define J6P_SMEM_TOC_MAGIC      0x434F5424U // "$TOC"
#define J6P_SMEM_PART_MAGIC     0x54525024U // "$PRT"
#define J6P_APCS_IPC_DOORBELL   0x0B011008U
#define J6P_IPC_ADSP_BIT        0x00000100U // BIT8 per j6primelte_rev06.dts qcom,smd-adsp

#define J6P_WCNSS_REPORT_ADDR   0xA9540000U

#define J6P_GCC_CRYPTO_CFG      0x01816008U
#define J6P_GCC_CRYPTO_CBCR     0x0181601CU
#define J6P_GCC_CRYPTO_AXI      0x01816020U
#define J6P_GCC_CRYPTO_AHB      0x01816024U
#define J6P_GCC_CLOCK_VOTE      0x01845004U
#define J6P_GCC_CRYPTO_MASK     0x00000007U

// TrustZone SCM / PAS base function IDs
#define J6P_SCM_ATOMIC_BIT      0x80000000U
#define J6P_SCM_SMC64_BIT       0x40000000U
#define J6P_SCM_QUERY_BASE      0x02000601U
#define J6P_PAS_INIT_BASE       0x02000201U
#define J6P_PAS_MEM_BASE        0x02000202U
#define J6P_PAS_START_BASE      0x02000205U
#define J6P_PAS_STOP_BASE       0x02000206U
#define J6P_SCM_INTERRUPTED     1U
#define J6P_SCM_BUSY            0xFFFFFFF4U

// APR constants verified against J250_Windows_Drivers/drivers/qualcomm_cajon_audio/q6_pcm.c
#define APR_SVC_CORE            3U
#define APR_DOM_ADSP            4U
#define APR_DOM_APPS            5U
#define APR_PKT_SEQ_CMD         2U
#define APR_HDR_WORDS           5U
#define AVCS_GET_STATE          0x0001290CU
#define AVCS_GET_STATE_RSP      0x0001290DU

// SMD packet prefix size & bounds
#define ADSP_SMD_PREFIX         20U
#define ADSP_SMD_MAX_PKT        256U

// ESP paths (strictly on GPT ESP p50)
#define J6P_ADSP_LIVE_FLAG_PATH L"\\EFI\\j6p_fw\\adsp\\adsp_live.flag"
#define J6P_ADSP_FLAG_PATH      L"\\EFI\\j6p_fw\\adsp\\adsp_probe.flag"
#define J6P_ADSP_LOG_PATH       L"\\EFI\\j6p_fw\\adsp\\adsp_probe.log"
#define J6P_ADSP_MDT_PATH       L"\\EFI\\j6p_fw\\adsp\\adsp.mdt"
#define J6P_ADSP_SEG_FMT        L"\\EFI\\j6p_fw\\adsp\\adsp.b%02u"

// Phase 5B-2 ADSP Live Handoff layout inside existing 64 KB MEM_RES (0xA9540000..0xA954FFFF)
// Leaves 0xA9540000 (WCNSS) and 0xA954F000 (ResetDiag) completely untouched.
#define J6P_ADSP_HANDOFF_ADDR   0xA9541000ULL
#define J6P_ADSP_HANDOFF_BYTES  4096U
#define J6P_ADSP_PCM_ADDR       0xA9542000ULL
#define J6P_ADSP_PCM_BYTES      0x3000U      // 12 KB (3 x 4 KB periods)
#define J6P_ADSP_TRACE_ADDR     0xA9545000ULL
#define J6P_ADSP_TRACE_BYTES    0x1000U      // 4 KB

#define J6P_ADSP_MAGIC          0x4441364AU  // "J6AD"
#define J6P_ADSP_REV            1U
#define J6P_ADSP_STATE_LIVE     0x4556494CU  // "LIVE"
#define J6P_ADSP_FLAG_AVCS_RDY  BIT0
#define J6P_ADSP_FLAG_S4_VOTED  BIT1
#define J6P_ADSP_FLAG_SMD_CLEAN BIT2

#define J6P_WCNSS_DONE_MAGIC    0x454E4F44U  // "DONE"

// Logging buffer (16 KB)
#define J6P_ADSP_LOG_CAP        16384U

typedef struct {
  UINT32  Magic;          // 0x454E4F44 ("DONE")
  UINT32  Version;        // 1
  BOOLEAN RpmReady;       // TRUE if Shared XO + S2/L5 are active
  BOOLEAN S4RailVoted;    // TRUE ONLY if RPM-SMD ACK'd smpa4 (2.05V, 470mA)
  UINT32  S4Status;       // EFI_STATUS truncated to UINT32
} J6P_WCNSS_DONE_INFO;

typedef struct {
  UINT32 Magic;         // 0x00: 0x4441364A ("J6AD")
  UINT32 Revision;      // 0x04: 1
  UINT32 State;         // 0x08: 0x4556494C ("LIVE")
  UINT32 Flags;         // 0x0C: BIT0=AvcsReady, BIT1=S4RailVoted, BIT2=SmdClosedClean
  UINT32 AprCid;        // 0x10: dynamic from SMEM TOC
  UINT32 LocalOff;      // 0x14
  UINT32 RemoteOff;     // 0x18
  UINT32 TxOff;         // 0x1C
  UINT32 RxOff;         // 0x20
  UINT32 FifoSize;      // 0x24
  UINT32 PcmPhysAddr;   // 0x28: 0xA9542000
  UINT32 PcmBytes;      // 0x2C: 0x3000
  UINT32 TracePhysAddr; // 0x30: 0xA9545000
  UINT32 TraceBytes;    // 0x34: 0x1000
  UINT32 AdspBase;      // 0x38: 0x8C200000
  UINT32 AdspSize;      // 0x3C: 0x01800000
} J6P_ADSP_HANDOFF;

typedef struct {
  UINT32 Offset;
  UINT32 Size;
} SMEM_ITEM;

typedef struct {
  UINT32  LocalOff;
  UINT32  RemoteOff;
  UINT32  TxOff;
  UINT32  RxOff;
  UINT32  FifoSize;
  UINT32  Cid;
  UINT32  Type;
  BOOLEAN Owned;
} ADSP_SMD_CHAN;

STATIC BOOLEAN mAdspAttempted = FALSE;
STATIC VOID   *mWcnssDoneReg  = NULL;
STATIC UINT32  mSmc64Bit      = 0U;
STATIC CHAR8   mLogBuf[J6P_ADSP_LOG_CAP];
STATIC UINTN   mLogLen        = 0U;
STATIC UINT64  mStartTicks    = 0ULL;

// ---------------------------------------------------------------------------
// Helpers: LE accessors & timestamped logger
// ---------------------------------------------------------------------------
STATIC
UINT16
ReadLe16 (
  IN CONST UINT8 *P
  )
{
  return (UINT16)((UINT16)P[0] | ((UINT16)P[1] << 8));
}

STATIC
UINT32
ReadLe32 (
  IN CONST UINT8 *P
  )
{
  return (UINT32)ReadLe16 (P) | ((UINT32)ReadLe16 (P + 2) << 16);
}

STATIC
VOID
WriteLe16 (
  OUT UINT8  *P,
  IN  UINT16  V
  )
{
  P[0] = (UINT8)(V & 0xFFU);
  P[1] = (UINT8)((V >> 8) & 0xFFU);
}

STATIC
VOID
WriteLe32 (
  OUT UINT8  *P,
  IN  UINT32  V
  )
{
  WriteLe16 (P, (UINT16)(V & 0xFFFFU));
  WriteLe16 (P + 2, (UINT16)((V >> 16) & 0xFFFFU));
}

STATIC
UINT64
ElapsedMs (VOID)
{
  UINT64 Now = GetPerformanceCounter ();
  UINT64 Delta = (Now >= mStartTicks) ? (Now - mStartTicks) : 0ULL;
  return GetTimeInNanoSecond (Delta) / 1000000ULL;
}

STATIC
VOID
AdspLog (
  IN CONST CHAR8 *Format,
  ...
  )
{
  CHAR8   Line[320];
  CHAR8   Body[288];
  VA_LIST Marker;
  UINTN   Len;

  VA_START (Marker, Format);
  AsciiVSPrint (Body, sizeof (Body), Format, Marker);
  VA_END (Marker);

  UINT64 Ms = ElapsedMs ();
  Len = AsciiSPrint (Line, sizeof (Line), "[%5llu ms] %a\r\n", Ms, Body);
  DEBUG ((EFI_D_ERROR, "[J6P-ADSP] [%5llu ms] %a\n", Ms, Body));

  if (mLogLen < J6P_ADSP_LOG_CAP - 1U) {
    UINTN Avail = (J6P_ADSP_LOG_CAP - 1U) - mLogLen;
    UINTN Copy  = (Len < Avail) ? Len : Avail;
    CopyMem (mLogBuf + mLogLen, Line, Copy);
    mLogLen += Copy;
    mLogBuf[mLogLen] = '\0';
  }
}

STATIC
VOID
FlushProbeLog (
  IN EFI_FILE_PROTOCOL *EspRoot
  )
{
  EFI_FILE_PROTOCOL *File = NULL;
  EFI_STATUS         Status;

  if (EspRoot == NULL || mLogLen == 0U) {
    return;
  }

  // Delete old probe log if present
  if (!EFI_ERROR (EspRoot->Open (EspRoot, &File, J6P_ADSP_LOG_PATH, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0)) && File != NULL) {
    File->Delete (File);
    File = NULL;
  }

  Status = EspRoot->Open (
                      EspRoot,
                      &File,
                      J6P_ADSP_LOG_PATH,
                      EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                      0
                      );
  if (!EFI_ERROR (Status) && File != NULL) {
    UINTN WriteLen = mLogLen;
    File->Write (File, &WriteLen, mLogBuf);
    File->Flush (File);
    File->Close (File);
  }
}

// ---------------------------------------------------------------------------
// ESP helpers (strictly GPT EFI System Partition p50)
// ---------------------------------------------------------------------------
STATIC
EFI_STATUS
OpenTargetEspRoot (
  OUT EFI_FILE_PROTOCOL **OutRoot
  )
{
  EFI_STATUS  Status;
  UINTN       Count   = 0;
  EFI_HANDLE *Handles = NULL;

  *OutRoot = NULL;
  Status   = gBS->LocateHandleBuffer (
                    ByProtocol,
                    &gEfiSimpleFileSystemProtocolGuid,
                    NULL,
                    &Count,
                    &Handles
                    );
  if (EFI_ERROR (Status) || Count == 0) {
    return EFI_NOT_FOUND;
  }

  for (UINTN I = 0; I < Count; I++) {
    VOID                            *Dummy = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs    = NULL;
    EFI_FILE_PROTOCOL               *Root  = NULL;

    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiPartTypeSystemPartGuid, &Dummy))) {
      continue;
    }
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) || Fs == NULL) {
      continue;
    }
    if (EFI_ERROR (Fs->OpenVolume (Fs, &Root)) || Root == NULL) {
      continue;
    }

    FreePool (Handles);
    *OutRoot = Root;
    return EFI_SUCCESS;
  }

  FreePool (Handles);
  return EFI_NOT_FOUND;
}

STATIC
BOOLEAN
EspFileExists (
  IN EFI_FILE_PROTOCOL *Root,
  IN CONST CHAR16      *Path
  )
{
  EFI_FILE_PROTOCOL *File = NULL;
  if (EFI_ERROR (Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0)) || File == NULL) {
    return FALSE;
  }
  File->Close (File);
  return TRUE;
}

STATIC
EFI_STATUS
GetOpenFileSize (
  IN  EFI_FILE_PROTOCOL *File,
  OUT UINT64            *OutSize
  )
{
  UINT8          InfoBuf[256];
  UINTN          InfoSize = sizeof (InfoBuf);
  EFI_STATUS     Status;
  EFI_FILE_INFO *Info;

  *OutSize = 0;
  Status   = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, InfoBuf);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Info     = (EFI_FILE_INFO *)InfoBuf;
  *OutSize = Info->FileSize;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
ReadExactEspFile (
  IN  EFI_FILE_PROTOCOL *Root,
  IN  CONST CHAR16      *Path,
  IN  UINTN              ExpectedSize,
  OUT VOID              *Dest
  )
{
  EFI_FILE_PROTOCOL *File     = NULL;
  EFI_STATUS         Status;
  UINT64             FileSize = 0;
  UINTN              ReadLen  = ExpectedSize;

  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status) || File == NULL) {
    return Status;
  }

  Status = GetOpenFileSize (File, &FileSize);
  if (EFI_ERROR (Status)) {
    File->Close (File);
    return Status;
  }
  if (FileSize != (UINT64)ExpectedSize) {
    AdspLog ("ERR size mismatch %s: file=%llu exp=%u", Path, FileSize, (UINT32)ExpectedSize);
    File->Close (File);
    return EFI_BAD_BUFFER_SIZE;
  }

  Status = File->Read (File, &ReadLen, Dest);
  File->Close (File);
  if (EFI_ERROR (Status) || ReadLen != ExpectedSize) {
    return EFI_ERROR (Status) ? Status : EFI_COMPROMISED_DATA;
  }
  return EFI_SUCCESS;
}

// ---------------------------------------------------------------------------
// TrustZone SCM / PAS helpers (logs r0/r1/r2 on every call)
// ---------------------------------------------------------------------------
STATIC
UINT32
ScmRawCall (
  IN  UINT32  FnId,
  IN  UINT32  ArgInfo,
  IN  UINT32  A,
  IN  UINT32  B,
  IN  UINT32  C,
  OUT UINT32 *OutR1,
  OUT UINT32 *OutR2
  )
{
  ARM_SMC_ARGS Args;
  UINT32       R0 = 0xFFFFFFFFU;

  *OutR1 = 0xFFFFFFFFU;
  *OutR2 = 0xFFFFFFFFU;

  for (UINTN BusyTry = 0; BusyTry < 30U; BusyTry++) {
    ZeroMem (&Args, sizeof (Args));
    Args.Arg0 = FnId;
    Args.Arg1 = ArgInfo;
    Args.Arg2 = A;
    Args.Arg3 = B;
    Args.Arg4 = C;

    for (UINTN IntrTry = 0; IntrTry < 64U; IntrTry++) {
      ArmCallSmc (&Args);
      if ((UINT32)Args.Arg0 != J6P_SCM_INTERRUPTED) {
        break;
      }
    }

    R0     = (UINT32)Args.Arg0;
    *OutR1 = (UINT32)Args.Arg1;
    *OutR2 = (UINT32)Args.Arg2;
    if (R0 != J6P_SCM_BUSY) {
      return R0;
    }
    if (BusyTry < 29U) {
      MicroSecondDelay (10000);
    }
  }
  return R0;
}

STATIC
BOOLEAN
ScmIsAvailable (
  IN UINT32 BaseFn,
  IN UINT32 Smc64Bit
  )
{
  UINT32 QueryFn = J6P_SCM_QUERY_BASE | J6P_SCM_ATOMIC_BIT | Smc64Bit;
  UINT32 R1 = 0, R2 = 0;
  UINT32 R0 = ScmRawCall (QueryFn, 1U, BaseFn, 0U, 0U, &R1, &R2);

  AdspLog ("SCM probe(%a) q=0x%08x target=0x%08x -> r0=0x%08x r1=0x%08x r2=0x%08x",
           Smc64Bit ? "SMC64" : "SMC32", QueryFn, BaseFn, R0, R1, R2);
  return (R0 == 0U && R1 == 1U);
}

STATIC
BOOLEAN
ScmPasCall (
  IN UINT32       BaseFn,
  IN UINT32       ArgInfo,
  IN UINT32       A,
  IN UINT32       B,
  IN UINT32       C,
  IN CONST CHAR8 *Label
  )
{
  UINT32 Fn = BaseFn | mSmc64Bit;
  UINT32 R1 = 0, R2 = 0;
  UINT32 R0 = ScmRawCall (Fn, ArgInfo, A, B, C, &R1, &R2);

  AdspLog ("SCM %a (fn=0x%08x info=0x%x a=%u b=0x%x c=0x%x) -> r0=0x%08x r1=0x%08x r2=0x%08x",
           Label, Fn, ArgInfo, A, B, C, R0, R1, R2);
  return (R0 == 0U && R1 == 0U);
}

// ---------------------------------------------------------------------------
// SMEM 0x86300000 TOC + SMD "apr_audio_svc" discovery (edge 1, PID 2 / 0xFFFE)
// ---------------------------------------------------------------------------
STATIC
VOID
AdspRingBell (VOID)
{
  MemoryFence ();
  MmioWrite32 (J6P_APCS_IPC_DOORBELL, J6P_IPC_ADSP_BIT);
  MemoryFence ();
}

STATIC
VOID
AdspSmdSetState (
  IN ADSP_SMD_CHAN *Ch,
  IN UINT32         State
  )
{
  UINT8 Up = (State == 2U) ? 1U : 0U;
  MmioWrite8 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 4U, Up);
  MmioWrite8 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 5U, Up);
  MmioWrite8 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 6U, Up);
  MemoryFence ();
  MmioWrite32 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff, State);
  MemoryFence ();
  MmioWrite8 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 10U, 1U);
  AdspRingBell ();
}

STATIC
BOOLEAN
AdspNameEq (
  IN UINT32       Off,
  IN CONST CHAR8 *Target
  )
{
  for (UINTN I = 0; I < 20U; I++) {
    UINT8 B = MmioRead8 ((UINTN)J6P_SMEM_BASE + Off + I);
    if (B != (UINT8)Target[I]) {
      return FALSE;
    }
    if (B == 0U) {
      return TRUE;
    }
  }
  return FALSE;
}

STATIC
EFI_STATUS
FindAprAudioSvc (
  IN  SMEM_ITEM     *Items,
  OUT ADSP_SMD_CHAN *Ch
  )
{
  STATIC CONST UINT32 Ids[2][3] = {
    { 13U,  14U,  338U },
    { 266U, 138U, 202U }
  };
  UINT32 TocBase = J6P_SMEM_BASE + J6P_SMEM_TOC_OFFSET;
  UINT32 TocMagic = MmioRead32 (TocBase);
  UINT32 TocVer   = MmioRead32 (TocBase + 4U);
  UINT32 TocCount = MmioRead32 (TocBase + 8U);

  ZeroMem (Items, sizeof (SMEM_ITEM) * 512U);
  ZeroMem (Ch, sizeof (*Ch));

  if (TocMagic != J6P_SMEM_TOC_MAGIC || TocVer != 1U || TocCount > 84U) {
    return EFI_COMPROMISED_DATA;
  }

  for (UINT32 I = 0; I < TocCount; I++) {
    UINT32 EntryOff = TocBase + 32U + I * 48U;
    UINT32 Off      = MmioRead32 (EntryOff);
    UINT32 Size     = MmioRead32 (EntryOff + 4U);
    UINT16 HostA    = MmioRead16 (EntryOff + 12U);
    UINT16 HostB    = MmioRead16 (EntryOff + 14U);

    if (!((HostA == 0U && HostB == 2U) || (HostA == 2U && HostB == 0U) ||
          (HostA == 0xFFFEU && HostB == 0xFFFEU)))
    {
      continue;
    }
    if (Off < 0x2000U || Off > J6P_SMEM_TOC_OFFSET || Size < 32U || Size > J6P_SMEM_TOC_OFFSET - Off) {
      return EFI_COMPROMISED_DATA;
    }

    UINT32 PartBase = J6P_SMEM_BASE + Off;
    UINT32 End      = MmioRead32 (PartBase + 12U);
    if (MmioRead32 (PartBase) != J6P_SMEM_PART_MAGIC || MmioRead32 (PartBase + 8U) != Size ||
        End < 32U || End > Size)
    {
      return EFI_COMPROMISED_DATA;
    }

    for (UINT32 Cursor = 32U; Cursor < End;) {
      if (End - Cursor < 16U || MmioRead16 (PartBase + Cursor) != 0xA5A5U) {
        return EFI_COMPROMISED_DATA;
      }
      UINT32 ItemId  = MmioRead16 (PartBase + Cursor + 2U);
      UINT32 Length  = MmioRead32 (PartBase + Cursor + 4U);
      UINT32 Padding = MmioRead16 (PartBase + Cursor + 8U);
      UINT32 Gap     = MmioRead16 (PartBase + Cursor + 10U);
      Cursor += 16U;
      if (Gap > End - Cursor || Length > End - Cursor - Gap || Padding > Length) {
        return EFI_COMPROMISED_DATA;
      }
      Cursor += Gap;
      if (ItemId < 512U) {
        Items[ItemId].Offset = Off + Cursor;
        Items[ItemId].Size   = Length - Padding;
      }
      Cursor += Length;
    }
  }

  for (UINTN T = 0; T < 2U; T++) {
    SMEM_ITEM Table = Items[Ids[T][0]];
    if (Table.Size == 0U || Table.Size > 2048U || (Table.Size % 32U) != 0U) {
      continue;
    }
    for (UINT32 Off = 0; Off < Table.Size; Off += 32U) {
      UINT32 E    = Table.Offset + Off;
      UINT32 Type = MmioRead32 ((UINTN)J6P_SMEM_BASE + E + 24U);
      UINT32 Ref  = MmioRead32 ((UINTN)J6P_SMEM_BASE + E + 28U);
      UINT32 Cid;

      if (Type != 0x201U || Ref == 0U) {
        continue;
      }
      if (!AdspNameEq (E, "apr_audio_svc")) {
        continue;
      }
      Cid = MmioRead32 ((UINTN)J6P_SMEM_BASE + E + 20U);
      if (Cid >= 64U) {
        return EFI_COMPROMISED_DATA;
      }
      SMEM_ITEM ChanItem = Items[Ids[T][1] + Cid];
      SMEM_ITEM FifoItem = Items[Ids[T][2] + Cid];
      if (ChanItem.Size != 40U || FifoItem.Size < 128U ||
          (FifoItem.Size & (FifoItem.Size - 1U)) != 0U ||
          ((ChanItem.Offset | FifoItem.Offset) & 3U) != 0U)
      {
        return EFI_COMPROMISED_DATA;
      }

      Ch->LocalOff  = ChanItem.Offset;
      Ch->RemoteOff = ChanItem.Offset + 20U;
      Ch->TxOff     = FifoItem.Offset;
      Ch->FifoSize  = FifoItem.Size / 2U;
      Ch->RxOff     = FifoItem.Offset + Ch->FifoSize;
      Ch->Cid       = Cid;
      Ch->Type      = Type;
      return EFI_SUCCESS;
    }
  }

  return EFI_NOT_FOUND;
}

STATIC
EFI_STATUS
AdspSmdSend (
  IN ADSP_SMD_CHAN *Ch,
  IN CONST UINT8   *Pkt,
  IN UINT32         Len
  )
{
  UINT32 Ring = Ch->FifoSize;
  UINT32 Mask = Ring - 1U;
  UINT32 Head = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 16U);
  UINT32 Tail = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 12U);

  if (Head >= Ring || Tail >= Ring) {
    return EFI_COMPROMISED_DATA;
  }
  if (((Tail - Head - 1U) & Mask) < ADSP_SMD_PREFIX + Len) {
    return EFI_NOT_READY;
  }

  for (UINT32 I = 0; I < ADSP_SMD_PREFIX + Len; I++) {
    UINT8 B = (I < 4U) ? (UINT8)(Len >> (I * 8U)) : ((I >= ADSP_SMD_PREFIX) ? Pkt[I - ADSP_SMD_PREFIX] : 0U);
    MmioWrite8 ((UINTN)J6P_SMEM_BASE + Ch->TxOff + ((Head + I) & Mask), B);
  }
  MemoryFence ();
  MmioWrite32 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 16U, (Head + ADSP_SMD_PREFIX + Len) & Mask);
  MmioWrite8 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 8U, 1U);
  AdspRingBell ();
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
AdspQueryAvcsState (
  IN ADSP_SMD_CHAN *Ch
  )
{
  UINT8      Req[20];
  UINT8      Rsp[ADSP_SMD_MAX_PKT];
  UINT32     Token = 1U;
  UINT32     Ring  = Ch->FifoSize;
  UINT32     Mask  = Ring - 1U;
  EFI_STATUS Status;

  // Build APR AVCS_GET_STATE (0x1290C): src=CORE/APPS(3/5:0), dst=CORE/ADSP(3/4:0)
  ZeroMem (Req, sizeof (Req));
  WriteLe16 (Req + 0, (UINT16)((APR_PKT_SEQ_CMD << 8) | (APR_HDR_WORDS << 4)));
  WriteLe16 (Req + 2, (UINT16)sizeof (Req));
  Req[4] = APR_SVC_CORE;
  Req[5] = APR_DOM_APPS;
  WriteLe16 (Req + 6, 0U);
  Req[8] = APR_SVC_CORE;
  Req[9] = APR_DOM_ADSP;
  WriteLe16 (Req + 10, 0U);
  WriteLe32 (Req + 12, Token);
  WriteLe32 (Req + 16, AVCS_GET_STATE);

  Status = AdspSmdSend (Ch, Req, sizeof (Req));
  if (EFI_ERROR (Status)) {
    AdspLog ("ERR SMD send AVCS_GET_STATE failed: %r", Status);
    return Status;
  }
  AdspLog ("Sent APR AVCS_GET_STATE (0x%05x) token=%u (%u B)", AVCS_GET_STATE, Token, (UINT32)sizeof (Req));

  // Poll RX up to 1500 ms (draining any auxiliary packets)
  for (UINTN Poll = 0; Poll < 1500U; Poll++) {
    UINT32 Head = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff + 16U);
    MemoryFence ();
    UINT32 Tail = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff + 12U);
    UINT32 Avail;

    if (Head >= Ring || Tail >= Ring) {
      AdspLog ("ERR SMD RX ring corrupt head=%u tail=%u ring=%u", Head, Tail, Ring);
      return EFI_COMPROMISED_DATA;
    }

    Avail = (Head - Tail) & Mask;
    if (Avail >= ADSP_SMD_PREFIX) {
      UINT8  Pfx[4];
      UINT32 PktSize;
      for (UINT32 J = 0; J < 4U; J++) {
        Pfx[J] = MmioRead8 ((UINTN)J6P_SMEM_BASE + Ch->RxOff + ((Tail + J) & Mask));
      }
      PktSize = ReadLe32 (Pfx);
      if (PktSize < 20U || PktSize > ADSP_SMD_MAX_PKT) {
        AdspLog ("ERR invalid SMD RX pkt size=%u", PktSize);
        return EFI_COMPROMISED_DATA;
      }
      if (Avail >= ADSP_SMD_PREFIX + PktSize) {
        UINT16 Field;
        UINT32 HdrLen;
        UINT32 RspToken;
        UINT32 Opcode;

        for (UINT32 J = 0; J < PktSize; J++) {
          Rsp[J] = MmioRead8 ((UINTN)J6P_SMEM_BASE + Ch->RxOff + ((Tail + ADSP_SMD_PREFIX + J) & Mask));
        }
        MemoryFence ();
        MmioWrite32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff + 12U, (Tail + ADSP_SMD_PREFIX + PktSize) & Mask);
        MemoryFence ();
        MmioWrite8 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 9U, 1U);
        AdspRingBell ();

        Field    = ReadLe16 (Rsp + 0);
        HdrLen   = ((Field >> 4) & 0xFU) * 4U;
        RspToken = ReadLe32 (Rsp + 12);
        Opcode   = ReadLe32 (Rsp + 16);

        AdspLog ("RX APR pkt sz=%u hdr=%u src=%u/%u dst=%u/%u tok=%u op=0x%05x",
                 PktSize, HdrLen, Rsp[4], Rsp[5], Rsp[8], Rsp[9], RspToken, Opcode);

        if (HdrLen >= 20U && HdrLen <= PktSize - 4U &&
            ReadLe16 (Rsp + 2) == PktSize &&
            Rsp[4] == APR_SVC_CORE && Rsp[5] == APR_DOM_ADSP &&
            Rsp[8] == APR_SVC_CORE && Rsp[9] == APR_DOM_APPS &&
            RspToken == Token && Opcode == AVCS_GET_STATE_RSP)
        {
          UINT32 State = ReadLe32 (Rsp + HdrLen);
          UINT32 Ready = (State != 0U) ? 1U : 0U;
          AdspLog ("SUCCESS! AVCS_GET_STATE_RSP opcode=0x%05x token=%u state=0x%x ready=%u",
                   Opcode, RspToken, State, Ready);
          return Ready ? EFI_SUCCESS : EFI_NOT_READY;
        }
        continue;
      }
    }
    MicroSecondDelay (1000);
  }

  AdspLog ("ERR timeout waiting for AVCS_GET_STATE_RSP (1500 ms)");
  return EFI_TIMEOUT;
}

STATIC
VOID
ClearAdspHandoff (VOID)
{
  ZeroMem ((VOID *)(UINTN)J6P_ADSP_HANDOFF_ADDR, J6P_ADSP_HANDOFF_BYTES);
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)J6P_ADSP_HANDOFF_ADDR, J6P_ADSP_HANDOFF_BYTES);
  MemoryFence ();
}

STATIC
BOOLEAN
AdspSmdCloseClean (
  IN OUT ADSP_SMD_CHAN *Ch
  )
{
  UINTN  Poll;
  UINT32 LocSt;
  UINT32 RemSt;
  UINT32 LH;
  UINT32 LT;
  UINT32 RH;
  UINT32 RT;

  AdspSmdSetState (Ch, 0U);
  for (Poll = 0; Poll < 1000U; Poll++) {
    RemSt = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff);
    if (RemSt != 2U) {
      break;
    }
    MicroSecondDelay (1000);
  }
  // If remote transitioned to CLOSING (4), give it up to 200 ms to settle to OPENING (1) / CLOSED (0)
  if (RemSt == 4U) {
    for (UINTN Extra = 0; Extra < 200U; Extra++) {
      MicroSecondDelay (1000);
      Poll++;
      RemSt = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff);
      if (RemSt != 4U) {
        break;
      }
    }
  }

  LocSt = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff);
  RemSt = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff);
  LH    = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 16U);
  LT    = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->LocalOff + 12U);
  RH    = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff + 16U);
  RT    = MmioRead32 ((UINTN)J6P_SMEM_BASE + Ch->RemoteOff + 12U);
  Ch->Owned = FALSE;

  AdspLog ("SMD apr_audio_svc closed (%u ms): locSt=%u remSt=%u lH=%u lT=%u rH=%u rT=%u",
           (UINT32)Poll, LocSt, RemSt, LH, LT, RH, RT);
  return (LocSt == 0U && (RemSt == 0U || RemSt == 1U || RemSt == 4U));
}

// ---------------------------------------------------------------------------
// Main non-fatal Phase 5B-1 (probe) / Phase 5B-2a (live handoff) runner
// ---------------------------------------------------------------------------
STATIC
VOID
RunAdsp (
  IN EFI_FILE_PROTOCOL         *EspRoot,
  IN BOOLEAN                    LiveMode,
  IN CONST J6P_WCNSS_DONE_INFO *DoneInfo
  )
{
  EFI_FILE_PROTOCOL   *MdtFile      = NULL;
  UINT64               MdtSize64    = 0;
  UINTN                MdtSize      = 0;
  UINTN                MetaPages    = 0;
  EFI_PHYSICAL_ADDRESS MetaPhys     = 0xFFFFFFFFULL;
  UINT8               *Mdt          = NULL;
  UINT32               PhOff        = 0;
  UINT16               PhNum        = 0;
  UINT32               Entry        = 0;
  UINT32               MinPa        = 0xFFFFFFFFU;
  UINT32               MaxPa        = 0U;
  UINT32               SavedClkVote = 0U;
  BOOLEAN              ClkChanged   = FALSE;
  BOOLEAN              NeedPasStop  = FALSE;
  BOOLEAN              StoppedOk    = TRUE;
  BOOLEAN              LiveSuccess  = FALSE;
  SMEM_ITEM           *SmemItems    = NULL;
  ADSP_SMD_CHAN        AprChan;
  EFI_STATUS           Status;

  ZeroMem (&AprChan, sizeof (AprChan));
  mStartTicks = GetPerformanceCounter ();
  mLogLen     = 0U;
  mLogBuf[0]  = '\0';

  AdspLog ("=== J6pAdspDxe %a Start ===", LiveMode ? "Phase 5B-2a Live Handoff" : "Phase 5B-1 Smoke Probe");
  AdspLog ("Mode=%a RpmReady=%u S4Voted=%u S4Status=0x%x",
           LiveMode ? "LIVE" : "PROBE",
           (DoneInfo != NULL && DoneInfo->RpmReady) ? 1U : 0U,
           (DoneInfo != NULL && DoneInfo->S4RailVoted) ? 1U : 0U,
           (DoneInfo != NULL) ? DoneInfo->S4Status : 0xFFFFFFFFU);
  AdspLog ("WCNSS handoff @0x%08x magic=0x%08x rev=%u stg=%u val=0x%08x",
           J6P_WCNSS_REPORT_ADDR,
           MmioRead32 ((UINTN)J6P_WCNSS_REPORT_ADDR + 0U),
           MmioRead32 ((UINTN)J6P_WCNSS_REPORT_ADDR + 4U),
           MmioRead32 ((UINTN)J6P_WCNSS_REPORT_ADDR + 12U),
           MmioRead32 ((UINTN)J6P_WCNSS_REPORT_ADDR + 16U));

  if (LiveMode && (DoneInfo == NULL || !DoneInfo->RpmReady || !DoneInfo->S4RailVoted)) {
    AdspLog ("ERR Live mode aborted: RPM/smpa4 (2.05V) rail not ready (RpmReady=%u S4Voted=%u S4Status=0x%x)",
             (DoneInfo != NULL && DoneInfo->RpmReady) ? 1U : 0U,
             (DoneInfo != NULL && DoneInfo->S4RailVoted) ? 1U : 0U,
             (DoneInfo != NULL) ? DoneInfo->S4Status : 0xFFFFFFFFU);
    ClearAdspHandoff ();
    AdspLog ("=== J6pAdspDxe Live Handoff Aborted (non-fatal) ===");
    FlushProbeLog (EspRoot);
    return;
  }

  // 1. Ensure GCC crypto clocks are ON for TZ PIL auth
  {
    UINT32 Cfg  = MmioRead32 (J6P_GCC_CRYPTO_CFG);
    UINT32 Cbcr = MmioRead32 (J6P_GCC_CRYPTO_CBCR);
    UINT32 Axi  = MmioRead32 (J6P_GCC_CRYPTO_AXI);
    UINT32 Ahb  = MmioRead32 (J6P_GCC_CRYPTO_AHB);
    SavedClkVote = MmioRead32 (J6P_GCC_CLOCK_VOTE);
    AdspLog ("GCC crypto pre: CFG=0x%08x CBCR=0x%08x AXI=0x%08x AHB=0x%08x VOTE=0x%08x",
             Cfg, Cbcr, Axi, Ahb, SavedClkVote);
    MmioOr32 (J6P_GCC_CLOCK_VOTE, J6P_GCC_CRYPTO_MASK);
    ClkChanged = TRUE;
    UINTN Poll;
    for (Poll = 0; Poll < 1000U; Poll++) {
      Cbcr = MmioRead32 (J6P_GCC_CRYPTO_CBCR);
      Axi  = MmioRead32 (J6P_GCC_CRYPTO_AXI);
      Ahb  = MmioRead32 (J6P_GCC_CRYPTO_AHB);
      if (((Cbcr | Axi | Ahb) & BIT31) == 0U) {
        break;
      }
      MicroSecondDelay (5);
    }
    if (Poll == 1000U) {
      AdspLog ("ERR GCC crypto clock enable timeout");
      goto Cleanup;
    }
    AdspLog ("GCC crypto ON (%u polls)", (UINT32)Poll);
  }

  // 2. Probe SMC64 vs SMC32
  if (ScmIsAvailable (J6P_PAS_INIT_BASE, J6P_SCM_SMC64_BIT)) {
    mSmc64Bit = J6P_SCM_SMC64_BIT;
    AdspLog ("Selected SMC64 (0x40000000)");
  } else if (ScmIsAvailable (J6P_PAS_INIT_BASE, 0U)) {
    mSmc64Bit = 0U;
    AdspLog ("Selected SMC32 (0x00000000)");
  } else {
    AdspLog ("ERR PAS_INIT unavailable via SMC64 and SMC32");
    goto Cleanup;
  }

  if (!ScmIsAvailable (J6P_PAS_MEM_BASE, mSmc64Bit) ||
      !ScmIsAvailable (J6P_PAS_START_BASE, mSmc64Bit) ||
      !ScmIsAvailable (J6P_PAS_STOP_BASE, mSmc64Bit))
  {
    AdspLog ("ERR one or more PAS calls unavailable");
    goto Cleanup;
  }

  // 3. Load & validate adsp.mdt
  Status = EspRoot->Open (EspRoot, &MdtFile, J6P_ADSP_MDT_PATH, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status) || MdtFile == NULL) {
    AdspLog ("ERR open %s failed: %r", J6P_ADSP_MDT_PATH, Status);
    goto Cleanup;
  }
  Status = GetOpenFileSize (MdtFile, &MdtSize64);
  if (EFI_ERROR (Status) || MdtSize64 < 52 || MdtSize64 > J6P_ADSP_MAX_MDT) {
    AdspLog ("ERR invalid adsp.mdt size=%llu (%r)", MdtSize64, Status);
    MdtFile->Close (MdtFile);
    goto Cleanup;
  }

  MdtSize   = (UINTN)MdtSize64;
  MetaPages = EFI_SIZE_TO_PAGES (MdtSize);
  Status    = gBS->AllocatePages (AllocateMaxAddress, EfiBootServicesData, MetaPages, &MetaPhys);
  if (EFI_ERROR (Status)) {
    AdspLog ("ERR AllocatePages(mdt) failed: %r", Status);
    MdtFile->Close (MdtFile);
    MetaPages = 0U;
    goto Cleanup;
  }

  Mdt = (UINT8 *)(UINTN)MetaPhys;
  ZeroMem (Mdt, EFI_PAGES_TO_SIZE (MetaPages));
  {
    UINTN ReadLen = MdtSize;
    Status = MdtFile->Read (MdtFile, &ReadLen, Mdt);
    MdtFile->Close (MdtFile);
    if (EFI_ERROR (Status) || ReadLen != MdtSize) {
      AdspLog ("ERR read adsp.mdt failed: %r (%u/%u)", Status, (UINT32)ReadLen, (UINT32)MdtSize);
      goto Cleanup;
    }
  }

  if (ReadLe32 (Mdt) != 0x464C457FU || Mdt[4] != 1U || Mdt[5] != 1U || Mdt[6] != 1U ||
      ReadLe16 (Mdt + 18) != 0xA4U || ReadLe16 (Mdt + 40) != 52U || ReadLe16 (Mdt + 42) != 32U)
  {
    AdspLog ("ERR adsp.mdt is not valid ELF32 Hexagon (mach=0x%x)", ReadLe16 (Mdt + 18));
    goto Cleanup;
  }

  Entry = ReadLe32 (Mdt + 24);
  PhOff = ReadLe32 (Mdt + 28);
  PhNum = ReadLe16 (Mdt + 44);
  if (PhNum == 0U || PhNum > J6P_ADSP_MAX_SEGS || PhOff < 52U || PhOff > MdtSize ||
      (UINTN)PhNum * 32U > MdtSize - PhOff)
  {
    AdspLog ("ERR invalid ELF phdr table off=%u num=%u", PhOff, PhNum);
    goto Cleanup;
  }
  AdspLog ("adsp.mdt loaded: %u B @0x%08x entry=0x%08x phnum=%u",
           (UINT32)MdtSize, (UINT32)MetaPhys, Entry, PhNum);

  // Pass 1: discover loadable relocatable bounds
  for (UINT32 I = 0; I < PhNum; I++) {
    CONST UINT8 *H     = Mdt + PhOff + I * 32U;
    UINT32       PType = ReadLe32 (H);
    UINT32       PAddr = ReadLe32 (H + 12);
    UINT32       FileS = ReadLe32 (H + 16);
    UINT32       MemS  = ReadLe32 (H + 20);
    UINT32       Flags = ReadLe32 (H + 24);
    UINT32       QType = (Flags >> 24) & 7U;

    if (PType != 1U || QType == 2U || (FileS == 0U && MemS == 0U)) {
      continue;
    }
    if (MemS == 0U || FileS > MemS || MemS > 0xFFFFFFFFU - PAddr) {
      AdspLog ("ERR bad ELF seg[%02u] pa=0x%08x fs=0x%x ms=0x%x", I, PAddr, FileS, MemS);
      goto Cleanup;
    }
    if (PAddr < MinPa) {
      MinPa = PAddr;
    }
    if (PAddr + MemS > MaxPa) {
      MaxPa = PAddr + MemS;
    }
  }

  if (MinPa != J6P_ADSP_EXP_MIN_PA || MaxPa <= MinPa || (UINT64)(MaxPa - MinPa) > J6P_ADSP_FW_SIZE) {
    AdspLog ("ERR unexpected ELF span: min=0x%08x max=0x%08x span=0x%x (exp min=0x%08x maxSpan=0x%lx)",
             MinPa, MaxPa, (MaxPa > MinPa) ? (MaxPa - MinPa) : 0U, J6P_ADSP_EXP_MIN_PA, J6P_ADSP_FW_SIZE);
    goto Cleanup;
  }
  AdspLog ("ELF bounds OK: min=0x%08x max=0x%08x span=0x%x -> dest=0x%08lx..0x%08lx",
           MinPa, MaxPa, MaxPa - MinPa, J6P_ADSP_FW_BASE, J6P_ADSP_FW_BASE + (MaxPa - MinPa));

  // 4. PAS_INIT_IMAGE -> PAS_MEM_SETUP -> ZeroMem + Load segments -> PAS_AUTH_AND_RESET
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)MetaPhys, EFI_PAGES_TO_SIZE (MetaPages));
  MemoryFence ();

  if (!ScmPasCall (J6P_PAS_INIT_BASE, 0x82U, J6P_ADSP_PAS_ID, (UINT32)MetaPhys, 0U, "PAS_INIT_IMAGE(1)")) {
    goto Cleanup;
  }
  NeedPasStop = TRUE;
  if (!ScmPasCall (J6P_PAS_MEM_BASE, 3U, J6P_ADSP_PAS_ID, (UINT32)J6P_ADSP_FW_BASE, (UINT32)J6P_ADSP_FW_SIZE, "PAS_MEM_SETUP(1)")) {
    goto Cleanup;
  }

  // Zero entire 24 MiB (handles BSS ph[06] & ph[16] cleanly)
  ZeroMem ((VOID *)(UINTN)J6P_ADSP_FW_BASE, (UINTN)J6P_ADSP_FW_SIZE);

  // Pass 2: load every PT_LOAD non-hash segment with strict bounds check
  {
    UINT32 LoadedCount = 0U;
    UINT32 TotalBytes  = 0U;
    for (UINT32 I = 0; I < PhNum; I++) {
      CONST UINT8 *H     = Mdt + PhOff + I * 32U;
      UINT32       PType = ReadLe32 (H);
      UINT32       PAddr = ReadLe32 (H + 12);
      UINT32       FileS = ReadLe32 (H + 16);
      UINT32       MemS  = ReadLe32 (H + 20);
      UINT32       Flags = ReadLe32 (H + 24);
      UINT32       QType = (Flags >> 24) & 7U;
      UINT64       Dest;
      CHAR16       SegPath[64];

      if (PType != 1U || QType == 2U || (FileS == 0U && MemS == 0U)) {
        continue;
      }
      if (PAddr < MinPa || FileS > MemS || (UINT64)MemS > J6P_ADSP_FW_SIZE) {
        AdspLog ("ERR bounds violation seg[%02u] pa=0x%08x fs=0x%x ms=0x%x", I, PAddr, FileS, MemS);
        goto Cleanup;
      }
      Dest = J6P_ADSP_FW_BASE + (UINT64)(PAddr - MinPa);
      if (Dest < J6P_ADSP_FW_BASE || (Dest + (UINT64)MemS) > J6P_ADSP_FW_END) {
        AdspLog ("ERR dest OOB seg[%02u] dest=0x%lx ms=0x%x limit=0x%lx", I, Dest, MemS, J6P_ADSP_FW_END);
        goto Cleanup;
      }

      if (FileS == 0U) {
        AdspLog ("ph[%02u] BSS zeroed pa=0x%08x -> dest=0x%08lx memsz=0x%x", I, PAddr, Dest, MemS);
        continue;
      }

      UnicodeSPrint (SegPath, sizeof (SegPath), J6P_ADSP_SEG_FMT, I);
      Status = ReadExactEspFile (EspRoot, SegPath, FileS, (VOID *)(UINTN)Dest);
      if (EFI_ERROR (Status)) {
        AdspLog ("ERR load %s -> 0x%08lx failed: %r", SegPath, Dest, Status);
        goto Cleanup;
      }
      AdspLog ("ph[%02u] loaded %u B pa=0x%08x -> dest=0x%08lx (ms=0x%x)", I, FileS, PAddr, Dest, MemS);
      LoadedCount++;
      TotalBytes += FileS;
    }
    AdspLog ("Loaded %u segments (%u B total) into 0x%08lx", LoadedCount, TotalBytes, J6P_ADSP_FW_BASE);
  }

  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)J6P_ADSP_FW_BASE, (UINTN)J6P_ADSP_FW_SIZE);
  MemoryFence ();

  if (!ScmPasCall (J6P_PAS_START_BASE, 1U, J6P_ADSP_PAS_ID, 0U, 0U, "PAS_AUTH_AND_RESET(1)")) {
    goto Cleanup;
  }
  AdspLog ("AUTH_AND_RESET(1) OK! Polling SMEM 0x%08x for apr_audio_svc...", J6P_SMEM_BASE);

  // 5. Discover SMD "apr_audio_svc" (up to 3000 ms)
  SmemItems = AllocatePool (sizeof (SMEM_ITEM) * 512U);
  if (SmemItems == NULL) {
    AdspLog ("ERR AllocatePool(SmemItems) failed");
    goto Cleanup;
  }

  Status = EFI_NOT_FOUND;
  for (UINTN Poll = 0; Poll < 3000U; Poll++) {
    Status = FindAprAudioSvc (SmemItems, &AprChan);
    if (Status == EFI_SUCCESS) {
      UINT32 RemState = MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.RemoteOff);
      if (RemState == 1U || RemState == 2U || RemState == 4U) {
        break;
      }
    } else if (Status != EFI_NOT_FOUND && Status != EFI_COMPROMISED_DATA) {
      break;
    }
    MicroSecondDelay (1000);
  }

  if (EFI_ERROR (Status)) {
    AdspLog ("ERR apr_audio_svc not found within 3000 ms: %r", Status);
    goto Cleanup;
  }

  {
    UINT32 LocSt = MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.LocalOff);
    UINT32 RemSt = MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.RemoteOff);
    AdspLog ("apr_audio_svc found: cid=%u type=0x%x locOff=0x%x remOff=0x%x fifo=%u locSt=%u remSt=%u",
             AprChan.Cid, AprChan.Type, AprChan.LocalOff, AprChan.RemoteOff, AprChan.FifoSize, LocSt, RemSt);

    if (LocSt != 0U || (RemSt != 1U && RemSt != 2U && RemSt != 4U)) {
      AdspLog ("ERR unexpected SMD initial state loc=%u rem=%u", LocSt, RemSt);
      goto Cleanup;
    }
  }

  // 6. SMD open handshake (OPENING -> wait remote OPENED -> OPENED)
  AprChan.Owned = TRUE;
  MmioWrite32 ((UINTN)J6P_SMEM_BASE + AprChan.LocalOff + 16U, 0U);
  MmioWrite32 ((UINTN)J6P_SMEM_BASE + AprChan.RemoteOff + 12U, 0U);
  MmioWrite8 ((UINTN)J6P_SMEM_BASE + AprChan.LocalOff + 11U, 0U);
  AdspSmdSetState (&AprChan, 1U);

  {
    UINTN Poll;
    for (Poll = 0; Poll < 2000U; Poll++) {
      UINT32 RemSt = MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.RemoteOff);
      if (RemSt == 2U) {
        break;
      }
      MicroSecondDelay (1000);
    }
    if (Poll == 2000U) {
      AdspLog ("ERR SMD handshake timeout waiting remote OPENED (rem=%u)",
               MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.RemoteOff));
      goto Cleanup;
    }
    AdspSmdSetState (&AprChan, 2U);
    AdspLog ("SMD apr_audio_svc OPENED (%u ms, lH=%u lT=%u rH=%u rT=%u)",
             (UINT32)Poll,
             MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.LocalOff + 16U),
             MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.LocalOff + 12U),
             MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.RemoteOff + 16U),
             MmioRead32 ((UINTN)J6P_SMEM_BASE + AprChan.RemoteOff + 12U));
  }

  // 7. Query APR AVCS_GET_STATE (0x1290C) -> AVCS_GET_STATE_RSP (0x1290D)
  Status = AdspQueryAvcsState (&AprChan);
  AdspLog ("AVCS query result: %r", Status);

  if (LiveMode && !EFI_ERROR (Status)) {
    BOOLEAN SmdClean;
    UINT32  Flags;
    volatile J6P_ADSP_HANDOFF *Ho;

    SmdClean = AdspSmdCloseClean (&AprChan);

    // Zero & flush 16 KB PCM DMA + trace region (0xA9542000..0xA9545FFF)
    ZeroMem ((VOID *)(UINTN)J6P_ADSP_PCM_ADDR, J6P_ADSP_PCM_BYTES + J6P_ADSP_TRACE_BYTES);
    WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)J6P_ADSP_PCM_ADDR, J6P_ADSP_PCM_BYTES + J6P_ADSP_TRACE_BYTES);
    MemoryFence ();

    Flags = J6P_ADSP_FLAG_AVCS_RDY | J6P_ADSP_FLAG_S4_VOTED;
    if (SmdClean) {
      Flags |= J6P_ADSP_FLAG_SMD_CLEAN;
    }

    Ho = (volatile J6P_ADSP_HANDOFF *)(UINTN)J6P_ADSP_HANDOFF_ADDR;
    ZeroMem ((VOID *)Ho, J6P_ADSP_HANDOFF_BYTES);
    Ho->Revision      = J6P_ADSP_REV;
    Ho->State         = J6P_ADSP_STATE_LIVE;
    Ho->Flags         = Flags;
    Ho->AprCid        = AprChan.Cid;
    Ho->LocalOff      = AprChan.LocalOff;
    Ho->RemoteOff     = AprChan.RemoteOff;
    Ho->TxOff         = AprChan.TxOff;
    Ho->RxOff         = AprChan.RxOff;
    Ho->FifoSize      = AprChan.FifoSize;
    Ho->PcmPhysAddr   = (UINT32)J6P_ADSP_PCM_ADDR;
    Ho->PcmBytes      = J6P_ADSP_PCM_BYTES;
    Ho->TracePhysAddr = (UINT32)J6P_ADSP_TRACE_ADDR;
    Ho->TraceBytes    = J6P_ADSP_TRACE_BYTES;
    Ho->AdspBase      = (UINT32)J6P_ADSP_FW_BASE;
    Ho->AdspSize      = (UINT32)J6P_ADSP_FW_SIZE;
    MemoryFence ();
    Ho->Magic         = J6P_ADSP_MAGIC;
    WriteBackInvalidateDataCacheRange ((VOID *)Ho, J6P_ADSP_HANDOFF_BYTES);
    MemoryFence ();

    LiveSuccess = TRUE;
    AdspLog ("HANDOFF LIVE @0x%08x (cid=%u loc=0x%x rem=0x%x flags=0x%x pcm=0x%x)",
             (UINT32)J6P_ADSP_HANDOFF_ADDR,
             AprChan.Cid,
             AprChan.LocalOff,
             AprChan.RemoteOff,
             Flags,
             (UINT32)J6P_ADSP_PCM_ADDR);
  }

Cleanup:
  if (SmemItems != NULL) {
    FreePool (SmemItems);
  }
  if (!LiveSuccess) {
    ClearAdspHandoff ();
    if (AprChan.Owned) {
      AdspSmdCloseClean (&AprChan);
    }
    if (NeedPasStop) {
      StoppedOk = ScmPasCall (J6P_PAS_STOP_BASE, 1U, J6P_ADSP_PAS_ID, 0U, 0U, "PAS_SHUTDOWN(1)");
    }
  }
  if (ClkChanged) {
    MmioAnd32 (J6P_GCC_CLOCK_VOTE, ~(J6P_GCC_CRYPTO_MASK & ~SavedClkVote));
  }
  if (MetaPages > 0U && (LiveSuccess || StoppedOk)) {
    gBS->FreePages (MetaPhys, MetaPages);
  }
  AdspLog ("=== J6pAdspDxe %a Finished (non-fatal) ===",
           LiveSuccess ? "Live Handoff" : (LiveMode ? "Live Handoff FAILED" : "Smoke Probe"));
  FlushProbeLog (EspRoot);
}

STATIC
VOID
TryRunAdspOnce (VOID)
{
  EFI_FILE_PROTOCOL   *EspRoot  = NULL;
  J6P_WCNSS_DONE_INFO *DoneInfo = NULL;

  if (mAdspAttempted) {
    return;
  }
  // Ensure J6pWcnssDxe has completed first
  if (EFI_ERROR (gBS->LocateProtocol ((EFI_GUID *)&mJ6pWcnssDoneProtocolGuid, NULL, (VOID **)&DoneInfo))) {
    return;
  }
  if (DoneInfo == NULL || DoneInfo->Magic != J6P_WCNSS_DONE_MAGIC) {
    return;
  }
  if (EFI_ERROR (OpenTargetEspRoot (&EspRoot)) || EspRoot == NULL) {
    return;
  }

  mAdspAttempted = TRUE;
  // Always wipe 0xA9541000 BEFORE flag check to prevent warm-reboot ghost device
  ClearAdspHandoff ();

  if (EspFileExists (EspRoot, J6P_ADSP_LIVE_FLAG_PATH)) {
    DEBUG ((EFI_D_ERROR, "[J6P-ADSP] adsp_live.flag detected - starting live handoff\n"));
    RunAdsp (EspRoot, TRUE, DoneInfo);
  } else if (EspFileExists (EspRoot, J6P_ADSP_FLAG_PATH)) {
    DEBUG ((EFI_D_ERROR, "[J6P-ADSP] adsp_probe.flag detected - starting probe\n"));
    RunAdsp (EspRoot, FALSE, DoneInfo);
  } else {
    DEBUG ((EFI_D_ERROR, "[J6P-ADSP] no adsp flag present - skipping cleanly\n"));
  }
  EspRoot->Close (EspRoot);
}

STATIC
VOID
EFIAPI
OnWcnssDone (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  TryRunAdspOnce ();
}

EFI_STATUS
EFIAPI
J6pAdspDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_EVENT WcnssEvent = NULL;
  EFI_EVENT RtbEvent   = NULL;

  DEBUG ((EFI_D_ERROR, "[J6P-ADSP] J6pAdspDxeEntry registered\n"));

  if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnWcnssDone, NULL, &WcnssEvent))) {
    gBS->RegisterProtocolNotify ((EFI_GUID *)&mJ6pWcnssDoneProtocolGuid, WcnssEvent, &mWcnssDoneReg);
  }
  gBS->CreateEventEx (
         EVT_NOTIFY_SIGNAL,
         TPL_CALLBACK,
         OnWcnssDone,
         NULL,
         &gEfiEventReadyToBootGuid,
         &RtbEvent
         );

  TryRunAdspOnce ();
  return EFI_SUCCESS;
}
