#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Protocol/SimpleFileSystem.h>
#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Guid/Gpt.h>

#include <J6pRamLog.h>

#define TLMM_BASE                0x01000000U
#define TLMM_GPIO_CFG(n)         (TLMM_BASE + 0x1000U * (n))
#define TLMM_GPIO_IN_OUT(n)      (TLMM_BASE + 0x1000U * (n) + 0x04U)

#define J6P_I2C2_SDA_GPIO        6U
#define J6P_I2C2_SCL_GPIO        7U
#define J6P_TOUCH_INT_GPIO       65U
#define J6P_VOL_UP_GPIO          127U

#define SEC_TS_I2C_ADDR          0x48U
#define SEC_TS_READ_BOOT_STATUS  0x55U
#define SEC_TS_READ_DEVICE_ID    0x52U

#define J6P_LOG_FILENAME         L"\\mu_uefi.log"
#define J6P_RST_DIAG_ADDR        0xA954F000U
#define J6P_RST_DIAG_MAGIC       0x5453524AU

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

//
// MSM8917 APCS Cluster 1 CPU Clock & PLL1 (19.2 MHz XO reference)
//
#define APCS_C1_CMD_RCGR         0x0B011050U
#define APCS_C1_CFG_RCGR         0x0B011054U
#define APCS_C1_PLL_BASE         0x0B016000U
#define APCS_C1_PLL_MODE         (APCS_C1_PLL_BASE + 0x00U)
#define APCS_C1_PLL_L            (APCS_C1_PLL_BASE + 0x04U)
#define APCS_C1_PLL_M            (APCS_C1_PLL_BASE + 0x08U)
#define APCS_C1_PLL_N            (APCS_C1_PLL_BASE + 0x0CU)
#define APCS_C1_PLL_USER         (APCS_C1_PLL_BASE + 0x10U)
#define APCS_C1_PLL_CFG          (APCS_C1_PLL_BASE + 0x14U)
#define APCS_C1_PLL_STATUS       (APCS_C1_PLL_BASE + 0x1CU)
#define APCS_C1_PLL_LOCK_BIT     BIT16
#define APCS_C1_BOOT_CFG         0x401U
#define APCS_C1_FAST_CFG         0x501U

//
// SPMI v2 Observer (read-only) for PM8937 S5 (VDD_APC, PPID 0x120)
//
#define J6P_SPMI_CHNL_TABLE(i)   (0x0200F800U + 4U * (i))
#define J6P_SPMI_OBSRVR_BASE     0x02C00000U
#define J6P_SPMI_CHNL_STRIDE     0x8000U
#define J6P_SPMI_REG_CMD         0x00U
#define J6P_SPMI_REG_STATUS      0x08U
#define J6P_SPMI_REG_RDATA0      0x18U
#define J6P_PM8937_S5_PPID       0x120U

STATIC
BOOLEAN
SpmiObsReadByte (
  IN  INT32  Channel,
  IN  UINT8  RegOffset,
  OUT UINT8 *OutValue
  )
{
  if (Channel < 0 || OutValue == NULL) {
    return FALSE;
  }

  UINTN Base = J6P_SPMI_OBSRVR_BASE + J6P_SPMI_CHNL_STRIDE * (UINT32)Channel;
  MmioWrite32 (Base + 0x04U, 0U);
  MmioWrite32 (Base + J6P_SPMI_REG_CMD, (1U << 27) | ((UINT32)RegOffset << 4));

  for (UINTN i = 0; i < 1000; i++) {
    UINT32 Sts = MmioRead32 (Base + J6P_SPMI_REG_STATUS);
    if (Sts != 0) {
      if (Sts != 1U) {
        return FALSE;
      }
      *OutValue = (UINT8)(MmioRead32 (Base + J6P_SPMI_REG_RDATA0) & 0xFFU);
      return TRUE;
    }
    MicroSecondDelay (1);
  }

  return FALSE;
}

STATIC
BOOLEAN
WaitRegMask (
  IN UINTN  Addr,
  IN UINT32 Mask,
  IN UINT32 Expected,
  IN UINTN  MaxUs
  )
{
  for (UINTN i = 0; i < MaxUs; i++) {
    if ((MmioRead32 (Addr) & Mask) == Expected) {
      return TRUE;
    }
    MicroSecondDelay (1);
  }
  return FALSE;
}

STATIC
VOID
BoostCpuClusterTo1400MHz (VOID)
{
  INT32   S5Ch  = -1;
  UINT8   Ctl1  = 0;
  UINT8   Ctl2  = 0;
  UINT8   EnCtl = 0;
  BOOLEAN RdOk  = FALSE;
  UINT32  VMv   = 0;

  for (UINT32 Ch = 0; Ch < 256; Ch++) {
    UINT32 Ppid = (MmioRead32 (J6P_SPMI_CHNL_TABLE (Ch)) >> 8) & 0xFFFU;
    if (Ppid == J6P_PM8937_S5_PPID) {
      S5Ch = (INT32)Ch;
      break;
    }
  }

  if (S5Ch >= 0) {
    RdOk = SpmiObsReadByte (S5Ch, 0x40U, &Ctl1) &&
           SpmiObsReadByte (S5Ch, 0x41U, &Ctl2) &&
           SpmiObsReadByte (S5Ch, 0x46U, &EnCtl);
    if (RdOk && Ctl1 == 0U) {
      VMv = 80U + 5U * (UINT32)Ctl2;
    }
  }

  UINT32 Cmd    = MmioRead32 (APCS_C1_CMD_RCGR);
  UINT32 Cfg    = MmioRead32 (APCS_C1_CFG_RCGR);
  UINT32 Mode   = MmioRead32 (APCS_C1_PLL_MODE);
  UINT32 LVal   = MmioRead32 (APCS_C1_PLL_L);
  UINT32 MVal   = MmioRead32 (APCS_C1_PLL_M);
  UINT32 NVal   = MmioRead32 (APCS_C1_PLL_N);
  UINT32 User   = MmioRead32 (APCS_C1_PLL_USER);
  UINT32 PllCfg = MmioRead32 (APCS_C1_PLL_CFG);
  UINT32 PllSts = MmioRead32 (APCS_C1_PLL_STATUS);

  DEBUG ((
    EFI_D_WARN,
    "[J6P] CPU pre: CMD=0x%08x CFG=0x%08x PLL(MODE=0x%x L=%u M=%u N=%u USER=0x%08x CFG=0x%08x STS=0x%08x) | S5 Ch=%d Rd=%u Ctl1=0x%02x Ctl2=0x%02x En=0x%02x V=%umV\n",
    Cmd,
    Cfg,
    Mode,
    LVal,
    MVal,
    NVal,
    User,
    PllCfg,
    PllSts,
    S5Ch,
    RdOk ? 1U : 0U,
    Ctl1,
    Ctl2,
    EnCtl,
    VMv
    ));

  if (Cfg == APCS_C1_FAST_CFG && (PllSts & APCS_C1_PLL_LOCK_BIT) != 0) {
    DEBUG ((EFI_D_WARN, "[J6P] CPU already running on APCS_PLL1 (L=%u, ~%u MHz)\n", LVal, (192U * LVal) / 10U));
    return;
  }

  UINT32 TargetL = 0;
  if (VMv >= 1180U) {
    TargetL = 73U; // 1401.6 MHz
  } else if (VMv >= 1130U) {
    TargetL = 65U; // 1248.0 MHz
  } else if (VMv >= 1080U) {
    TargetL = 57U; // 1094.4 MHz
  } else {
    DEBUG ((EFI_D_WARN, "[J6P] CPU boost skipped: S5 voltage %umV below safe threshold (1080mV)\n", VMv));
    return;
  }

  if (Cfg != APCS_C1_BOOT_CFG || Mode != 0U || (PllSts & APCS_C1_PLL_LOCK_BIT) != 0 || MVal != 0U || NVal != 1U) {
    DEBUG ((
      EFI_D_WARN,
      "[J6P] CPU boost skipped: unexpected initial RCG/PLL state (CFG=0x%x MODE=0x%x STS=0x%x M=%u N=%u)\n",
      Cfg,
      Mode,
      PllSts,
      MVal,
      NVal
      ));
    return;
  }

  // Bring up APCS_PLL1 cleanly at TargetL
  MmioWrite32 (APCS_C1_PLL_L, TargetL);
  MmioWrite32 (APCS_C1_PLL_MODE, 2U);
  MicroSecondDelay (10);
  MmioWrite32 (APCS_C1_PLL_MODE, 6U);

  if (!WaitRegMask (APCS_C1_PLL_STATUS, APCS_C1_PLL_LOCK_BIT, APCS_C1_PLL_LOCK_BIT, 500)) {
    MmioWrite32 (APCS_C1_PLL_MODE, 0U);
    DEBUG ((EFI_D_ERROR, "[J6P] CPU boost FAILED: APCS_PLL1 lock timeout (L=%u, STS=0x%08x)\n",
            TargetL, MmioRead32 (APCS_C1_PLL_STATUS)));
    return;
  }

  MmioWrite32 (APCS_C1_PLL_MODE, 7U);
  MicroSecondDelay (5);

  if (!WaitRegMask (APCS_C1_CMD_RCGR, BIT0, 0U, 500)) {
    DEBUG ((EFI_D_ERROR, "[J6P] CPU boost FAILED: CMD_RCGR busy before switch\n"));
    return;
  }

  MmioWrite32 (APCS_C1_CFG_RCGR, APCS_C1_FAST_CFG);
  MmioOr32 (APCS_C1_CMD_RCGR, BIT0);
  if (!WaitRegMask (APCS_C1_CMD_RCGR, BIT0, 0U, 500)) {
    DEBUG ((EFI_D_ERROR, "[J6P] CPU boost WARN: CMD_RCGR update poll timed out\n"));
  }

  UINT32 FinalCmd  = MmioRead32 (APCS_C1_CMD_RCGR);
  UINT32 FinalCfg  = MmioRead32 (APCS_C1_CFG_RCGR);
  UINT32 FinalMode = MmioRead32 (APCS_C1_PLL_MODE);
  UINT32 FinalL    = MmioRead32 (APCS_C1_PLL_L);
  UINT32 FinalSts  = MmioRead32 (APCS_C1_PLL_STATUS);
  DEBUG ((
    EFI_D_WARN,
    "[J6P] CPU post: CMD=0x%08x CFG=0x%08x PLL_MODE=0x%x L=%u STS=0x%08x (~%u MHz)\n",
    FinalCmd,
    FinalCfg,
    FinalMode,
    FinalL,
    FinalSts,
    (192U * FinalL) / 10U
    ));
}

// Open-drain bit-bang helpers (input = released high via external pull-up, output low = driven 0)
STATIC
VOID
BbSdaHigh (VOID)
{
  MmioWrite32 (TLMM_GPIO_CFG (J6P_I2C2_SDA_GPIO), 0x00000003U); // GPIO func 0, input, pull-up
}

STATIC
VOID
BbSdaLow (VOID)
{
  MmioWrite32 (TLMM_GPIO_IN_OUT (J6P_I2C2_SDA_GPIO), 0U);
  MmioWrite32 (TLMM_GPIO_CFG (J6P_I2C2_SDA_GPIO), 0x00000200U); // GPIO func 0, output enable
}

STATIC
BOOLEAN
BbSdaRead (VOID)
{
  return (MmioRead32 (TLMM_GPIO_IN_OUT (J6P_I2C2_SDA_GPIO)) & BIT0) != 0;
}

STATIC
VOID
BbSclHigh (VOID)
{
  MmioWrite32 (TLMM_GPIO_CFG (J6P_I2C2_SCL_GPIO), 0x00000003U);
}

STATIC
VOID
BbSclLow (VOID)
{
  MmioWrite32 (TLMM_GPIO_IN_OUT (J6P_I2C2_SCL_GPIO), 0U);
  MmioWrite32 (TLMM_GPIO_CFG (J6P_I2C2_SCL_GPIO), 0x00000200U);
}

STATIC
VOID
BbDelay (VOID)
{
  MicroSecondDelay (5);
}

STATIC
VOID
BbStart (VOID)
{
  BbSdaHigh ();
  BbSclHigh ();
  BbDelay ();
  BbSdaLow ();
  BbDelay ();
  BbSclLow ();
  BbDelay ();
}

STATIC
VOID
BbStop (VOID)
{
  BbSdaLow ();
  BbDelay ();
  BbSclHigh ();
  BbDelay ();
  BbSdaHigh ();
  BbDelay ();
}

STATIC
BOOLEAN
BbWriteByte (IN UINT8 Byte)
{
  for (INTN Bit = 7; Bit >= 0; Bit--) {
    if ((Byte >> Bit) & 1U) {
      BbSdaHigh ();
    } else {
      BbSdaLow ();
    }
    BbDelay ();
    BbSclHigh ();
    BbDelay ();
    BbSclLow ();
    BbDelay ();
  }

  BbSdaHigh ();
  BbDelay ();
  BbSclHigh ();
  BbDelay ();
  BOOLEAN Ack = !BbSdaRead ();
  BbSclLow ();
  BbDelay ();
  return Ack;
}

STATIC
UINT8
BbReadByte (IN BOOLEAN SendAck)
{
  UINT8 Val = 0;

  BbSdaHigh ();
  for (INTN Bit = 7; Bit >= 0; Bit--) {
    BbDelay ();
    BbSclHigh ();
    BbDelay ();
    if (BbSdaRead ()) {
      Val |= (UINT8)(1U << Bit);
    }
    BbSclLow ();
  }

  if (SendAck) {
    BbSdaLow ();
  } else {
    BbSdaHigh ();
  }
  BbDelay ();
  BbSclHigh ();
  BbDelay ();
  BbSclLow ();
  BbDelay ();
  BbSdaHigh ();
  return Val;
}

STATIC
BOOLEAN
SecTsReadReg (
  IN  UINT8  Reg,
  OUT UINT8 *Buf,
  IN  UINTN  Len)
{
  BbStart ();
  if (!BbWriteByte ((UINT8)(SEC_TS_I2C_ADDR << 1))) {
    BbStop ();
    return FALSE;
  }
  if (!BbWriteByte (Reg)) {
    BbStop ();
    return FALSE;
  }

  BbStart ();
  if (!BbWriteByte ((UINT8)((SEC_TS_I2C_ADDR << 1) | 1U))) {
    BbStop ();
    return FALSE;
  }

  for (UINTN i = 0; i < Len; i++) {
    Buf[i] = BbReadByte (i + 1 < Len);
  }
  BbStop ();
  return TRUE;
}

STATIC
VOID
ProbeSecTsAndGpios (VOID)
{
  UINT32 SavedSdaCfg = MmioRead32 (TLMM_GPIO_CFG (J6P_I2C2_SDA_GPIO));
  UINT32 SavedSdaVal = MmioRead32 (TLMM_GPIO_IN_OUT (J6P_I2C2_SDA_GPIO));
  UINT32 SavedSclCfg = MmioRead32 (TLMM_GPIO_CFG (J6P_I2C2_SCL_GPIO));
  UINT32 SavedSclVal = MmioRead32 (TLMM_GPIO_IN_OUT (J6P_I2C2_SCL_GPIO));
  UINT32 IntSts      = MmioRead32 (TLMM_GPIO_IN_OUT (J6P_TOUCH_INT_GPIO));
  UINT32 VolUpSts    = MmioRead32 (TLMM_GPIO_IN_OUT (J6P_VOL_UP_GPIO));

  DEBUG ((
    EFI_D_WARN,
    "[J6P] GPIO6(SDA) cfg=0x%x val=0x%x | GPIO7(SCL) cfg=0x%x val=0x%x | GPIO65(INT)=%u | GPIO127(Vol+)=%u\n",
    SavedSdaCfg,
    SavedSdaVal & BIT0,
    SavedSclCfg,
    SavedSclVal & BIT0,
    IntSts & BIT0,
    VolUpSts & BIT0
    ));

  UINT8 BootSts = 0;
  UINT8 DevId[3] = {0, 0, 0};

  BOOLEAN AckBoot = SecTsReadReg (SEC_TS_READ_BOOT_STATUS, &BootSts, 1);
  BOOLEAN AckId   = SecTsReadReg (SEC_TS_READ_DEVICE_ID, DevId, sizeof (DevId));

  // Restore original TLMM state immediately
  MmioWrite32 (TLMM_GPIO_IN_OUT (J6P_I2C2_SDA_GPIO), SavedSdaVal);
  MmioWrite32 (TLMM_GPIO_CFG (J6P_I2C2_SDA_GPIO),    SavedSdaCfg);
  MmioWrite32 (TLMM_GPIO_IN_OUT (J6P_I2C2_SCL_GPIO), SavedSclVal);
  MmioWrite32 (TLMM_GPIO_CFG (J6P_I2C2_SCL_GPIO),    SavedSclCfg);

  DEBUG ((
    EFI_D_WARN,
    "[J6P] sec_ts(0x48) probe: BootSts=%a(0x%02x) DevId=%a(%02x %02x %02x)\n",
    AckBoot ? "ACK" : "NACK",
    BootSts,
    AckId ? "ACK" : "NACK",
    DevId[0],
    DevId[1],
    DevId[2]
    ));
}

STATIC BOOLEAN mFirstFlushDone = FALSE;

STATIC
EFI_STATUS
OpenTargetEspRoot (OUT EFI_FILE_PROTOCOL **OutRoot)
{
  EFI_STATUS  Status;
  UINTN       HandleCount = 0;
  EFI_HANDLE *Handles     = NULL;

  Status = gBS->LocateHandleBuffer (
                  ByProtocol,
                  &gEfiSimpleFileSystemProtocolGuid,
                  NULL,
                  &HandleCount,
                  &Handles
                  );
  if (EFI_ERROR (Status) || HandleCount == 0) {
    return EFI_NOT_FOUND;
  }

  for (UINTN i = 0; i < HandleCount; i++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs    = NULL;
    EFI_FILE_PROTOCOL               *Root  = NULL;
    VOID                            *Dummy = NULL;

    // Strictly target the GPT EFI System Partition (p50) only.
    // Never fall back to modem (p44) or apnhlos (p45) FAT partitions.
    if (EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiPartTypeSystemPartGuid, &Dummy))) {
      continue;
    }
    if (EFI_ERROR (gBS->HandleProtocol (Handles[i], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) || Fs == NULL) {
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
VOID
FlushRamLogToEsp (VOID)
{
  J6P_RAM_LOG_HEADER *Log  = (J6P_RAM_LOG_HEADER *)(UINTN)J6P_LOG_BUFFER_BASE;
  EFI_FILE_PROTOCOL  *Root = NULL;
  EFI_FILE_PROTOCOL  *File = NULL;
  EFI_STATUS          Status;

  if (Log->Magic != J6P_LOG_MAGIC || Log->Capacity == 0) {
    return;
  }

  Status = OpenTargetEspRoot (&Root);
  if (EFI_ERROR (Status) || Root == NULL) {
    return;
  }

  if (!mFirstFlushDone) {
    // Delete previous boot log if present, then recreate cleanly
    if (!EFI_ERROR (Root->Open (Root, &File, J6P_LOG_FILENAME, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {
      File->Delete (File);
      File = NULL;
    }

    Status = Root->Open (
                     Root,
                     &File,
                     J6P_LOG_FILENAME,
                     EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                     0
                     );
    if (!EFI_ERROR (Status) && File != NULL) {
      UINT32 EndPos = Log->WritePos;
      if (Log->Wrapped) {
        UINTN TailLen = Log->Capacity - EndPos;
        if (TailLen > 0) {
          File->Write (File, &TailLen, &Log->Data[EndPos]);
        }
        UINTN HeadLen = EndPos;
        if (HeadLen > 0) {
          File->Write (File, &HeadLen, &Log->Data[0]);
        }
      } else {
        UINTN Len = EndPos;
        if (Len > 0) {
          File->Write (File, &Len, &Log->Data[0]);
        }
      }
      Log->FlushedPos = EndPos;
      File->Flush (File);
      File->Close (File);
      mFirstFlushDone = TRUE;
    }
  } else {
    UINT32 StartPos = Log->FlushedPos;
    UINT32 EndPos   = Log->WritePos;
    if (StartPos != EndPos) {
      Status = Root->Open (
                       Root,
                       &File,
                       J6P_LOG_FILENAME,
                       EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                       0
                       );
      if (!EFI_ERROR (Status) && File != NULL) {
        File->SetPosition (File, 0xFFFFFFFFFFFFFFFFULL);
        if (EndPos > StartPos) {
          UINTN Len = EndPos - StartPos;
          File->Write (File, &Len, &Log->Data[StartPos]);
        } else {
          UINTN TailLen = Log->Capacity - StartPos;
          if (TailLen > 0) {
            File->Write (File, &TailLen, &Log->Data[StartPos]);
          }
          UINTN HeadLen = EndPos;
          if (HeadLen > 0) {
            File->Write (File, &HeadLen, &Log->Data[0]);
          }
        }
        Log->FlushedPos = EndPos;
        File->Flush (File);
        File->Close (File);
      }
    }
  }

  Root->Close (Root);
}

STATIC
VOID
EFIAPI
OnFsProtocolReady (
  IN EFI_EVENT Event,
  IN VOID     *Context)
{
  FlushRamLogToEsp ();
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT Event,
  IN VOID     *Context)
{
  volatile J6P_RST_DIAG *Rst = (volatile J6P_RST_DIAG *)(UINTN)J6P_RST_DIAG_ADDR;
  DEBUG ((
    EFI_D_WARN,
    "[J6P-RST] magic=0x%08x ready=%u fb=0x%lx fbSt=0x%lx wdtSt=0x%lx holdSt=0x%lx ponRSt=0x%lx ponWSt=0x%lx\n",
    Rst->Magic,
    Rst->Ready,
    Rst->FbPhys,
    Rst->FbMapStatus,
    Rst->WdtMapStatus,
    Rst->PsHoldStatus,
    Rst->PonReadStatus,
    Rst->PonWriteStatus
    ));
  DEBUG ((EFI_D_WARN, "[J6P] ReadyToBoot reached - flushing final RAM log to \\mu_uefi.log\n"));
  FlushRamLogToEsp ();
}

EFI_STATUS
EFIAPI
EfiLogFlushDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable)
{
  J6P_RAM_LOG_HEADER *Log = (J6P_RAM_LOG_HEADER *)(UINTN)J6P_LOG_BUFFER_BASE;
  EFI_EVENT           FsEvent   = NULL;
  EFI_EVENT           RtbEvent  = NULL;
  VOID               *FsReg     = NULL;

  DEBUG ((EFI_D_WARN, "\n[J6P] EfiLogFlushDxe started (Samsung Galaxy J6+ SM-J610F / j6primelte) v249-rstdiag\n"));

  // Safely bring MSM8917 A53 cluster up to 1.40 GHz (1401.6 MHz) when S5 voltage permits
  BoostCpuClusterTo1400MHz ();
  if (Log->Magic == J6P_LOG_MAGIC) {
    DEBUG ((
      EFI_D_WARN,
      "[J6P] MDP5 switch: matched=%u pipe=%u oldAddr=0x%08x oldSize=0x%08x oldStride=%u oldFmt=0x%08x oldUnpack=0x%08x -> newAddr=0x%08x newStride=%u\n",
      Log->MdpMatched,
      Log->MdpPipeIdx,
      Log->MdpOldSrcAddr,
      Log->MdpOldSrcSize,
      Log->MdpOldStride,
      Log->MdpOldFormat,
      Log->MdpOldUnpack,
      Log->MdpNewSrcAddr,
      Log->MdpNewStride
      ));
  }

  // Safe read-only sec_ts (I2C2 GPIO6/7, addr 0x48) + GPIO probe
  ProbeSecTsAndGpios ();

  // Register immediate flush when FAT32 ESP appears
  if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnFsProtocolReady, NULL, &FsEvent))) {
    gBS->RegisterProtocolNotify (&gEfiSimpleFileSystemProtocolGuid, FsEvent, &FsReg);
  }

  // Register final flush before OS loader starts
  gBS->CreateEventEx (
         EVT_NOTIFY_SIGNAL,
         TPL_CALLBACK,
         OnReadyToBoot,
         NULL,
         &gEfiEventReadyToBootGuid,
         &RtbEvent
         );

  // Attempt an immediate flush in case FatDxe already mounted ESP
  FlushRamLogToEsp ();

  if (!mFirstFlushDone) {
    DEBUG ((EFI_D_WARN, "[J6P] No FAT32 ESP mounted yet - pausing 5s for screen readout...\n"));
    gBS->Stall (5000000);
  }

  return EFI_SUCCESS;
}
