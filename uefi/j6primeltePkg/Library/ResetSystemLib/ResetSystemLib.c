/** @file
  Runtime-safe ResetSystemLib for Samsung Galaxy J6+ (SM-J610F / MSM8917 + PM8937).
  Uses PM8937 PON (PPID 0x008) + MPM2_PS_HOLD (0x004AB000) with explicit
  EFI_MEMORY_RUNTIME mapping and EfiConvertPointer() translation.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>

#include <Guid/EventGroup.h>
#include <Library/BaseLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/ResetSystemLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>

#define PS_HOLD             0x004AB000U
#define SPMI_BASE           0x02000000U
#define SPMI_CHANNEL_MAP    0xF800U
#define PON_ENABLE          0x80U
#define PON_TYPE            0x5AU
#define PON_CONTROL         0x5BU
#define PS_HOLD_SHUTDOWN    0x04U
#define PS_HOLD_HARD_RESET  0x07U

#define APCS_WDT_BASE       0x0B017000U
#define WDT_RST             0x04U
#define WDT_EN              0x08U
#define WDT_BARK            0x10U
#define WDT_BITE            0x14U

#define PSCI_SYSTEM_OFF     0x84000008U
#define PSCI_SYSTEM_RESET   0x84000009U

#ifdef J6P_SHUTDOWN_DIAG_BARS
#define FB_DIAG_BASE        0xA9000000U
#define FB_DIAG_WIDTH       720U
#define FB_DIAG_ROWS        32U
#define FB_DIAG_BYTES       0x00020000U
#endif

#define J6P_RST_DIAG_ADDR   0xA954F000U
#define J6P_RST_DIAG_MAGIC  0x5453524AU // "JRST"

typedef struct {
  UINT32 Magic;
  UINT32 Ready;
  UINT64 FbPhys;
  UINT64 FbMapStatus;
  UINT64 WdtMapStatus;
  UINT64 PsHoldStatus;
  UINT64 PonReadStatus;
  UINT64 PonWriteStatus;
} J6P_RST_DIAG;

STATIC VOID             *mPsHold          = NULL;
STATIC VOID             *mPonRead         = NULL;
STATIC VOID             *mPonWrite        = NULL;
STATIC VOID             *mApcsWdt         = NULL;
STATIC BOOLEAN           mReady           = FALSE;
#ifdef J6P_SHUTDOWN_DIAG_BARS
STATIC VOID             *mFbDiag          = NULL;
STATIC EFI_RESET_SYSTEM  mOrigResetSystem = NULL;
STATIC EFI_SET_TIME      mOrigSetTime     = NULL;
STATIC BOOLEAN           mHooksInstalled  = FALSE;

STATIC
VOID
DrawDiagBarRows (
  IN UINT32 RowStart,
  IN UINT32 RowCount,
  IN UINT32 Quadrant,
  IN UINT32 ColorBgrx
  )
{
  if (mFbDiag == NULL || Quadrant >= 4U || RowStart >= FB_DIAG_ROWS || RowCount == 0U) {
    return;
  }

  UINT32 RowEnd = RowStart + RowCount;
  if (RowEnd > FB_DIAG_ROWS) {
    RowEnd = FB_DIAG_ROWS;
  }

  volatile UINT32 *Fb = (volatile UINT32 *)mFbDiag;
  UINT32 XStart = Quadrant * (FB_DIAG_WIDTH / 4U);
  UINT32 XEnd   = XStart + (FB_DIAG_WIDTH / 4U);

  for (UINT32 Y = RowStart; Y < RowEnd; ++Y) {
    volatile UINT32 *Row = Fb + (UINTN)Y * FB_DIAG_WIDTH;
    for (UINT32 X = XStart; X < XEnd; ++X) {
      Row[X] = ColorBgrx;
    }
    UINTN StartAddr = ((UINTN)(Row + XStart)) & ~(UINTN)63U;
    UINTN EndAddr   = (UINTN)(Row + XEnd);
    for (UINTN Line = StartAddr; Line < EndAddr; Line += 64U) {
      __asm__ __volatile__ ("dc cvac, %0" :: "r" (Line) : "memory");
    }
  }
  __asm__ __volatile__ ("dsb sy\n\tisb" ::: "memory");
}

STATIC
VOID
DrawDiagBar (
  IN UINT32 Quadrant,
  IN UINT32 ColorBgrx
  )
{
  DrawDiagBarRows (0U, FB_DIAG_ROWS, Quadrant, ColorBgrx);
}

STATIC
EFI_STATUS
EFIAPI
J6pDiagSetTime (
  IN EFI_TIME *Time
  )
{
  if (EfiAtRuntime ()) {
    // Diagnostic Row 0..15 Q2: CYAN = runtime gRT->SetTime() entered
    DrawDiagBarRows (0U, 16U, 2U, 0x0000FFFFU);
  }
  if (mOrigSetTime != NULL) {
    return mOrigSetTime (Time);
  }
  return EFI_UNSUPPORTED;
}

STATIC
VOID
EFIAPI
J6pDiagResetSystem (
  IN EFI_RESET_TYPE ResetType,
  IN EFI_STATUS     ResetStatus,
  IN UINTN          DataSize,
  IN VOID          *ResetData OPTIONAL
  )
{
  // Diagnostic Row 0..15 Q3: WHITE = runtime gRT->ResetSystem() entered
  DrawDiagBarRows (0U, 16U, 3U, 0x00FFFFFFU);
  if (mOrigResetSystem != NULL) {
    mOrigResetSystem (ResetType, ResetStatus, DataSize, ResetData);
  }
  ResetSystem (ResetType, ResetStatus, DataSize, ResetData);
}

STATIC
VOID
EFIAPI
HookRuntimeServices (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  (VOID)Event;
  (VOID)Context;

  if (mHooksInstalled || gRT == NULL || gBS == NULL) {
    return;
  }

  mOrigResetSystem = gRT->ResetSystem;
  mOrigSetTime     = gRT->SetTime;
  gRT->ResetSystem = J6pDiagResetSystem;
  gRT->SetTime     = J6pDiagSetTime;
  gRT->Hdr.CRC32   = 0;
  gBS->CalculateCrc32 (gRT, gRT->Hdr.HeaderSize, &gRT->Hdr.CRC32);
  mHooksInstalled  = TRUE;
}
#endif

STATIC
VOID
RuntimeSpinUs (
  IN UINT32 MicroSeconds
  )
{
  if (MicroSeconds > 500000U) {
    MicroSeconds = 500000U;
  }

  MemoryFence ();
  for (volatile UINT32 Us = 0; Us < MicroSeconds; ++Us) {
    for (volatile UINT32 Iter = 0; Iter < 64U; ++Iter) {
      __asm__ __volatile__ ("yield" ::: "memory");
    }
  }
  MemoryFence ();
}

STATIC
VOID
InvokePsciSmc (
  IN UINT32 FunctionId
  )
{
  register UINT64 x0 __asm__ ("x0") = FunctionId;
  register UINT64 x1 __asm__ ("x1") = 0;
  register UINT64 x2 __asm__ ("x2") = 0;
  register UINT64 x3 __asm__ ("x3") = 0;

  __asm__ __volatile__ (
    "dsb sy\n\t"
    "smc #0\n\t"
    "isb"
    : "+r" (x0), "+r" (x1), "+r" (x2), "+r" (x3)
    :
    : "memory"
    );
}

STATIC
EFI_STATUS
MapRuntimeRegion (
  IN UINTN   Address,
  IN UINTN   Length,
  IN BOOLEAN AllowSystemMemory
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR Descriptor;
  EFI_STATUS                      Status;
  UINT64                          CacheAttr;

  Status = gDS->GetMemorySpaceDescriptor (Address, &Descriptor);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Descriptor.GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
    if (AllowSystemMemory) {
      return EFI_UNSUPPORTED;
    }
    Status = gDS->AddMemorySpace (
                    EfiGcdMemoryTypeMemoryMappedIo,
                    Address,
                    Length,
                    EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }
  } else if (Descriptor.GcdMemoryType == EfiGcdMemoryTypeMemoryMappedIo) {
    /* ok */
  } else if (AllowSystemMemory &&
             (Descriptor.GcdMemoryType == EfiGcdMemoryTypeSystemMemory ||
              Descriptor.GcdMemoryType == EfiGcdMemoryTypeReserved)) {
    /* Display Reserved FB */
  } else {
    return EFI_UNSUPPORTED;
  }

  Status = gDS->GetMemorySpaceDescriptor (Address, &Descriptor);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (!(Descriptor.Capabilities & EFI_MEMORY_RUNTIME)) {
    Status = gDS->SetMemorySpaceCapabilities (
                    Address,
                    Length,
                    Descriptor.Capabilities | EFI_MEMORY_RUNTIME
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  if (AllowSystemMemory &&
      (Descriptor.GcdMemoryType == EfiGcdMemoryTypeSystemMemory ||
       Descriptor.GcdMemoryType == EfiGcdMemoryTypeReserved)) {
    CacheAttr = (Descriptor.Attributes & (EFI_MEMORY_UC | EFI_MEMORY_WC |
                                          EFI_MEMORY_WT | EFI_MEMORY_WB));
    if (CacheAttr == 0) {
      CacheAttr = EFI_MEMORY_WT;
    }
    return gDS->SetMemorySpaceAttributes (
                  Address,
                  Length,
                  (Descriptor.Attributes & ~(EFI_MEMORY_UC | EFI_MEMORY_WC |
                                             EFI_MEMORY_WT | EFI_MEMORY_WB |
                                             EFI_MEMORY_UCE)) |
                  CacheAttr | EFI_MEMORY_RUNTIME
                  );
  }

  return gDS->SetMemorySpaceAttributes (
                Address,
                Length,
                (Descriptor.Attributes & ~(EFI_MEMORY_UC | EFI_MEMORY_WC |
                                           EFI_MEMORY_WT | EFI_MEMORY_WB |
                                           EFI_MEMORY_UCE)) |
                EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                );
}

STATIC
EFI_STATUS
MapRuntimePage (
  IN UINTN Address
  )
{
  return MapRuntimeRegion (Address, EFI_PAGE_SIZE, FALSE);
}

STATIC
VOID
EFIAPI
ConvertResetRegisters (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  EFI_STATUS HoldStatus;
  EFI_STATUS ReadStatus;
  EFI_STATUS WriteStatus;

  (VOID)Event;
  (VOID)Context;

  HoldStatus  = EfiConvertPointer (0, &mPsHold);
  ReadStatus  = EfiConvertPointer (0, &mPonRead);
  WriteStatus = EfiConvertPointer (0, &mPonWrite);
  if (mApcsWdt != NULL && EFI_ERROR (EfiConvertPointer (0, &mApcsWdt))) {
    mApcsWdt = NULL;
  }
#ifdef J6P_SHUTDOWN_DIAG_BARS
  if (mFbDiag != NULL && EFI_ERROR (EfiConvertPointer (0, &mFbDiag))) {
    mFbDiag = NULL;
  }
  if (mOrigResetSystem != NULL) {
    EfiConvertPointer (0, (VOID **)&mOrigResetSystem);
  }
  if (mOrigSetTime != NULL) {
    EfiConvertPointer (0, (VOID **)&mOrigSetTime);
  }
#endif
  mReady      = !EFI_ERROR (HoldStatus) && !EFI_ERROR (ReadStatus) && !EFI_ERROR (WriteStatus);
}

EFI_STATUS
EFIAPI
InitializeJ6pResetSystem (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_EVENT              Event;
  EFI_STATUS             Status;
  volatile J6P_RST_DIAG *Diag = (volatile J6P_RST_DIAG *)(UINTN)J6P_RST_DIAG_ADDR;

  (VOID)ImageHandle;
  (VOID)SystemTable;

  Diag->Magic          = J6P_RST_DIAG_MAGIC;
  Diag->Ready          = 0U;
  Diag->FbPhys         = 0ULL;
  Diag->FbMapStatus    = EFI_NOT_STARTED;
  Diag->WdtMapStatus   = EFI_NOT_STARTED;
  Diag->PsHoldStatus   = EFI_NOT_STARTED;
  Diag->PonReadStatus  = EFI_NOT_STARTED;
  Diag->PonWriteStatus = EFI_NOT_STARTED;
  MemoryFence ();

  if (MmioRead32 (SPMI_BASE + 0xF000U) < 0x20010000U) {
    return EFI_SUCCESS;
  }

  for (UINTN Channel = 0; Channel < 256; ++Channel) {
    if ((MmioRead32 (SPMI_BASE + SPMI_CHANNEL_MAP + Channel * 4U) & 0xFFF00U) != 0x800U) {
      continue;
    }

    UINTN      ReadPage  = SPMI_BASE + 0xC00000U + Channel * 0x8000U;
    UINTN      WritePage = SPMI_BASE + 0x400000U + Channel * 0x8000U;
    EFI_STATUS ReadSt    = MapRuntimePage (ReadPage);
    EFI_STATUS WriteSt   = MapRuntimePage (WritePage);
    EFI_STATUS HoldSt    = MapRuntimePage (PS_HOLD);

    Diag->PonReadStatus  = (UINT64)ReadSt;
    Diag->PonWriteStatus = (UINT64)WriteSt;
    Diag->PsHoldStatus   = (UINT64)HoldSt;

    if (EFI_ERROR (ReadSt) || EFI_ERROR (WriteSt) || EFI_ERROR (HoldSt)) {
      MemoryFence ();
      return EFI_SUCCESS;
    }

    mPsHold   = (VOID *)(UINTN)PS_HOLD;
    mPonRead  = (VOID *)ReadPage;
    mPonWrite = (VOID *)WritePage;

    EFI_STATUS WdtSt = MapRuntimePage (APCS_WDT_BASE);
    Diag->WdtMapStatus = (UINT64)WdtSt;
    if (!EFI_ERROR (WdtSt)) {
      mApcsWdt = (VOID *)(UINTN)APCS_WDT_BASE;
    }

#ifdef J6P_SHUTDOWN_DIAG_BARS
    EFI_STATUS FbSt = MapRuntimeRegion (FB_DIAG_BASE, FB_DIAG_BYTES, TRUE);
    Diag->FbMapStatus = (UINT64)FbSt;
    if (!EFI_ERROR (FbSt)) {
      mFbDiag      = (VOID *)(UINTN)FB_DIAG_BASE;
      Diag->FbPhys = (UINT64)(UINTN)mFbDiag;
    }
#endif

    Status = gBS->CreateEventEx (
                    EVT_NOTIFY_SIGNAL,
                    TPL_NOTIFY,
                    ConvertResetRegisters,
                    NULL,
                    &gEfiEventVirtualAddressChangeGuid,
                    &Event
                    );
#ifdef J6P_SHUTDOWN_DIAG_BARS
    {
      EFI_EVENT ReadyEvent;
      (VOID)gBS->CreateEventEx (
                   EVT_NOTIFY_SIGNAL,
                   TPL_NOTIFY,
                   HookRuntimeServices,
                   NULL,
                   &gEfiEventReadyToBootGuid,
                   &ReadyEvent
                   );
    }
#endif
    mReady      = !EFI_ERROR (Status);
    Diag->Ready = mReady ? 1U : 0U;
    MemoryFence ();
    break;
  }

  return EFI_SUCCESS;
}

STATIC
BOOLEAN
TransferPon (
  IN     UINT8   Register,
  IN OUT UINT8  *Value,
  IN     BOOLEAN Write
  )
{
  UINTN Base = (UINTN)(Write ? mPonWrite : mPonRead);

  if (Write) {
    MmioWrite32 (Base + 0x10U, *Value);
    MemoryFence ();
  }
  MmioWrite32 (Base + 0x04U, 0);
  MemoryFence ();
  MmioWrite32 (Base + 0x00U, (Write ? 0U : (1U << 27)) | (0x08U << 12) | ((UINT32)Register << 4));
  MemoryFence ();

  for (UINTN Attempt = 0; Attempt < 4096; ++Attempt) {
    UINT32 Status = MmioRead32 (Base + 0x08U);
    if (Status == 0) {
      continue;
    }
    if (Status != 1) {
      return FALSE;
    }
    if (!Write) {
      *Value = (UINT8)MmioRead32 (Base + 0x18U);
    }
    return TRUE;
  }

  return FALSE;
}

STATIC
VOID
ResetWithPon (
  IN UINT8 ResetType
  )
{
  UINT8 SavedControl = 0;
  UINT8 SavedType    = 0;
  UINT8 Control;
  UINT8 Type;

#ifdef J6P_SHUTDOWN_DIAG_BARS
  // Diagnostic Quadrant 0: Red = entered ResetSystem(); hold visibly before Tier 1
  for (UINT32 Step = 0; Step < 3U; ++Step) {
    DrawDiagBar (0U, 0x00FF0000U);
    RuntimeSpinUs (350000U);
  }
#endif

  if (!mReady || mPsHold == NULL || mPonRead == NULL || mPonWrite == NULL) {
    if (mPsHold != NULL) {
      MmioWrite32 ((UINTN)mPsHold, 0);
      MemoryFence ();
      RuntimeSpinUs (50000);
    }
#ifdef J6P_SHUTDOWN_DIAG_BARS
    // Diagnostic Quadrant 1: Yellow = Tier 1 (PS_HOLD) completed without reset
    DrawDiagBar (1U, 0x00FFFF00U);
#endif
    InvokePsciSmc (ResetType == PS_HOLD_SHUTDOWN ? PSCI_SYSTEM_OFF : PSCI_SYSTEM_RESET);
    RuntimeSpinUs (150000);
#ifdef J6P_SHUTDOWN_DIAG_BARS
    // Diagnostic Quadrant 2: Blue = Tier 2 (PSCI) completed without reset
    DrawDiagBar (2U, 0x000000FFU);
#endif
    if (ResetType != PS_HOLD_SHUTDOWN && mApcsWdt != NULL) {
#ifdef J6P_SHUTDOWN_DIAG_BARS
      // Diagnostic Quadrant 3: Green = firing Tier 3 (APCS_WDT)
      DrawDiagBar (3U, 0x0000FF00U);
#endif
      UINTN Wdt = (UINTN)mApcsWdt;
      MmioWrite32 (Wdt + WDT_EN, 0);
      MemoryFence ();
      MmioWrite32 (Wdt + WDT_BARK, 0x200U);
      MmioWrite32 (Wdt + WDT_BITE, 0x80U);
      MmioWrite32 (Wdt + WDT_RST, 1U);
      MemoryFence ();
      MmioWrite32 (Wdt + WDT_EN, 1U);
      MemoryFence ();
      RuntimeSpinUs (100000);
    }
    CpuDeadLoop ();
  }

  // Tier 1: Allow any concurrent OS SPMI polling transaction to finish cleanly,
  // then program PM8937 PON (0x85B=0 -> spin >=600us -> 0x85A=ResetType -> 0x85B=0x80)
  // and drop MPM2_PS_HOLD.
  if (EfiAtRuntime ()) {
    RuntimeSpinUs (20000);
  }

  BOOLEAN ReadOk = FALSE;
  for (UINTN Attempt = 0; Attempt < 3; ++Attempt) {
    if (TransferPon (PON_CONTROL, &SavedControl, FALSE) &&
        TransferPon (PON_TYPE, &SavedType, FALSE)) {
      ReadOk = TRUE;
      break;
    }
    RuntimeSpinUs (100);
  }

  if (ReadOk) {
    Control = SavedControl & ~PON_ENABLE;
    if (TransferPon (PON_CONTROL, &Control, TRUE)) {
      RuntimeSpinUs (600);
      Type    = (SavedType & ~0xFU) | ResetType;
      Control = SavedControl | PON_ENABLE;
      if (TransferPon (PON_TYPE, &Type, TRUE) &&
          TransferPon (PON_CONTROL, &Control, TRUE)) {
        MemoryFence ();
        RuntimeSpinUs (200);
        MmioWrite32 ((UINTN)mPsHold, 0);
        MemoryFence ();
        RuntimeSpinUs (150000);
      }

      // Restore PON configuration if the transition did not take effect.
      Control = SavedControl & ~PON_ENABLE;
      if (TransferPon (PON_CONTROL, &Control, TRUE)) {
        RuntimeSpinUs (600);
        TransferPon (PON_TYPE, &SavedType, TRUE);
        TransferPon (PON_CONTROL, &SavedControl, TRUE);
      }
    }
  } else {
    // Direct PON write fallback when read timed out
    Control = 0x00U;
    if (TransferPon (PON_CONTROL, &Control, TRUE)) {
      RuntimeSpinUs (600);
      Type    = ResetType;
      Control = PON_ENABLE;
      (VOID)TransferPon (PON_TYPE, &Type, TRUE);
      (VOID)TransferPon (PON_CONTROL, &Control, TRUE);
      MemoryFence ();
      RuntimeSpinUs (200);
      MmioWrite32 ((UINTN)mPsHold, 0);
      MemoryFence ();
      RuntimeSpinUs (150000);
    }
  }

#ifdef J6P_SHUTDOWN_DIAG_BARS
  // Diagnostic Quadrant 1: Yellow = Tier 1 (PM8937 PON + PS_HOLD) did not reset
  DrawDiagBar (1U, 0x00FFFF00U);
#endif

  // Tier 2: Direct PS_HOLD retry + ARM PSCI 1.0 SMC fallback (never return/recurse).
  MmioWrite32 ((UINTN)mPsHold, 0);
  MemoryFence ();
  RuntimeSpinUs (50000);
  InvokePsciSmc (ResetType == PS_HOLD_SHUTDOWN ? PSCI_SYSTEM_OFF : PSCI_SYSTEM_RESET);
  RuntimeSpinUs (150000);

#ifdef J6P_SHUTDOWN_DIAG_BARS
  // Diagnostic Quadrant 2: Blue = Tier 2 (PSCI) did not reset
  DrawDiagBar (2U, 0x000000FFU);
#endif

  // Tier 3: Hardware APCS Watchdog immediate bite fallback (Reset ONLY, never Shutdown).
  if (ResetType != PS_HOLD_SHUTDOWN && mApcsWdt != NULL) {
#ifdef J6P_SHUTDOWN_DIAG_BARS
    // Diagnostic Quadrant 3: Green = firing Tier 3 (APCS_WDT)
    DrawDiagBar (3U, 0x0000FF00U);
#endif
    UINTN Wdt = (UINTN)mApcsWdt;
    MmioWrite32 (Wdt + WDT_EN, 0);
    MemoryFence ();
    MmioWrite32 (Wdt + WDT_BARK, 0x200U);
    MmioWrite32 (Wdt + WDT_BITE, 0x80U);
    MmioWrite32 (Wdt + WDT_RST, 1U);
    MemoryFence ();
    MmioWrite32 (Wdt + WDT_EN, 1U);
    MemoryFence ();
    RuntimeSpinUs (100000);
  }

  CpuDeadLoop ();
}

VOID
EFIAPI
ResetCold (
  VOID
  )
{
  ResetWithPon (PS_HOLD_HARD_RESET);
}

VOID
EFIAPI
ResetWarm (
  VOID
  )
{
  // Map warm reset to clean cold reset to avoid Samsung RAMDUMP trap.
  ResetWithPon (PS_HOLD_HARD_RESET);
}

VOID
EFIAPI
ResetShutdown (
  VOID
  )
{
  ResetWithPon (PS_HOLD_SHUTDOWN);
}

VOID
EFIAPI
ResetPlatformSpecific (
  IN UINTN DataSize,
  IN VOID *ResetData
  )
{
  (VOID)DataSize;
  (VOID)ResetData;
  ResetCold ();
}

VOID
EFIAPI
ResetSystem (
  IN EFI_RESET_TYPE ResetType,
  IN EFI_STATUS     ResetStatus,
  IN UINTN          DataSize,
  IN VOID          *ResetData OPTIONAL
  )
{
  (VOID)ResetStatus;

  switch (ResetType) {
    case EfiResetWarm:
      ResetWarm ();
      break;

    case EfiResetCold:
      ResetCold ();
      break;

    case EfiResetShutdown:
      ResetShutdown ();
      break;

    case EfiResetPlatformSpecific:
      ResetPlatformSpecific (DataSize, ResetData);
      break;

    default:
      break;
  }
}
