#include <Uefi.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/MemoryMapHelperLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Protocol/DevicePath.h>
#include <Protocol/SdMmcPassThru.h>

//
// MSM8917 SPMI v2 & PM8937 L8 (eMMC VCC 2.9V, SID=1 Periph=0x47 => PPID=0x147)
//
#define SPMI_CORE_BASE              0x0200F000
#define SPMI_CHNL_TABLE(i)          (SPMI_CORE_BASE + 0x800 + 4 * (i))
#define SPMI_CHNLS_BASE             0x02400000
#define SPMI_OBSRVR_BASE            0x02C00000
#define SPMI_V2_CHNL_STRIDE         0x8000
#define SPMI_REG_CMD                0x00
#define SPMI_REG_STATUS             0x08
#define SPMI_REG_WDATA0             0x10
#define SPMI_REG_RDATA0             0x18
#define SPMI_CMD_EXT_WRITEL         0x00
#define SPMI_CMD_EXT_READL          0x01
#define PM8937_L5_PPID              0x144
#define PM8937_L8_PPID              0x147
#define PM8937_L10_PPID             0x149
#define TLMM_SDC1_HDRV_PULL_CTL     0x0110A000

//
// MSM8917 GCC SDCC1 Clock Registers (GCC_BASE = 0x01800000)
//
#define GCC_BASE                    0x01800000
#define GCC_SDCC1_APPS_CMD_RCGR     (GCC_BASE + 0x42004)
#define GCC_SDCC1_APPS_CFG_RCGR     (GCC_BASE + 0x42008)
#define GCC_SDCC1_APPS_M            (GCC_BASE + 0x4200C)
#define GCC_SDCC1_APPS_N            (GCC_BASE + 0x42010)
#define GCC_SDCC1_APPS_D            (GCC_BASE + 0x42014)
#define GCC_SDCC1_APPS_CBCR         (GCC_BASE + 0x42018)
#define GCC_SDCC1_AHB_CBCR          (GCC_BASE + 0x4201C)

//
// Qualcomm SDCC Core Vendor Registers (core_mem = 0x07824000)
//
#define MCI_POWER                   0x000
#define MCI_POWER_SW_RST            BIT7
#define MCI_HC_MODE                 0x078
#define MCI_HC_MODE_EN              BIT0
#define MCI_HC_FF_CLK_SW_RST_DIS    BIT13
#define CORE_PWRCTL_STATUS          0x0DC
#define CORE_PWRCTL_MASK            0x0E0
#define CORE_PWRCTL_CLEAR           0x0E4
#define CORE_PWRCTL_CTL             0x0E8
#define CORE_PWRCTL_BUS_OFF         BIT0
#define CORE_PWRCTL_BUS_ON          BIT1
#define CORE_PWRCTL_IO_LOW          BIT2
#define CORE_PWRCTL_IO_HIGH         BIT3
#define CORE_PWRCTL_BUS_SUCCESS     BIT0
#define CORE_PWRCTL_IO_SUCCESS      BIT2
#define SDHCI_REG_VENDOR_SPEC       0x10C
#define CORE_VENDOR_SPEC_POR_VAL    0x00000A9C
#define SDHCI_VENDOR_IO_PAD_SW_EN   BIT15
#define SDHCI_VENDOR_IO_PAD_SW_1P8V BIT16
#define SDHCI_HC2_1P8V_SIG_EN       BIT3
#define SDHCI_SW_RST_ALL            BIT0

//
// Standard SDHCI Registers (hc_mem = core_mem + 0x900)
//
#define SDHCI_REG_BLOCK_SIZE        0x04
#define SDHCI_REG_BLOCK_COUNT       0x06
#define SDHCI_REG_ARGUMENT          0x08
#define SDHCI_REG_TRANSFER_MODE     0x0C
#define SDHCI_REG_COMMAND           0x0E
#define SDHCI_REG_RESPONSE0         0x10
#define SDHCI_REG_RESPONSE1         0x14
#define SDHCI_REG_RESPONSE2         0x18
#define SDHCI_REG_RESPONSE3         0x1C
#define SDHCI_REG_BUFFER_DATA_PORT  0x20
#define SDHCI_REG_PRESENT_STATE     0x24
#define SDHCI_REG_HOST_CONTROL      0x28
#define SDHCI_REG_POWER_CONTROL     0x29
#define SDHCI_REG_CLOCK_CONTROL     0x2C
#define SDHCI_REG_TIMEOUT_CONTROL   0x2E
#define SDHCI_REG_SOFTWARE_RESET    0x2F
#define SDHCI_REG_INT_STATUS        0x30
#define SDHCI_REG_ERR_INT_STATUS    0x32
#define SDHCI_REG_INT_STATUS_EN     0x34
#define SDHCI_REG_ERR_INT_STATUS_EN 0x36
#define SDHCI_REG_INT_SIGNAL_EN     0x38
#define SDHCI_REG_HOST_CONTROL2     0x3E

//
// Present State Bits
//
#define SDHCI_CMD_INHIBIT           BIT0
#define SDHCI_DAT_INHIBIT           BIT1

//
// Transfer Mode Bits
//
#define SDHCI_TM_BLK_CNT_EN         BIT1
#define SDHCI_TM_DATA_DIR_READ      BIT4
#define SDHCI_TM_MULTI_BLK_SEL      BIT5

//
// Command Bits
//
#define SDHCI_CMD_RESP_NONE         0x00
#define SDHCI_CMD_RESP_136          0x01
#define SDHCI_CMD_RESP_48           0x02
#define SDHCI_CMD_RESP_48_BUSY      0x03
#define SDHCI_CMD_CRC_CHK_EN        BIT3
#define SDHCI_CMD_INDEX_CHK_EN      BIT4
#define SDHCI_CMD_DATA_PRESENT      BIT5

//
// Host Control Bits
//
#define SDHCI_HC_4BIT_WIDTH         BIT1
#define SDHCI_HC_HS_EN              BIT2
#define SDHCI_HC_8BIT_WIDTH         BIT5

//
// Clock Control Bits
//
#define SDHCI_CC_INT_CLK_EN         BIT0
#define SDHCI_CC_INT_CLK_STABLE     BIT1
#define SDHCI_CC_SD_CLK_EN          BIT2

//
// Software Reset Bits
//
#define SDHCI_SW_RST_CMD            BIT1
#define SDHCI_SW_RST_DAT            BIT2

//
// Interrupt Status Bits
//
#define SDHCI_INT_CMD_COMPLETE      BIT0
#define SDHCI_INT_XFER_COMPLETE     BIT1
#define SDHCI_INT_BUF_WR_READY      BIT4
#define SDHCI_INT_BUF_RD_READY      BIT5
#define SDHCI_INT_ERROR             BIT15

#define QCOM_SDHCI_SIGNATURE        SIGNATURE_32 ('Q', 'S', 'D', 'H')

typedef struct {
  UINT32                        Signature;
  EFI_HANDLE                    ControllerHandle;
  EFI_SD_MMC_PASS_THRU_PROTOCOL PassThru;
  UINTN                         CoreBase;
  UINTN                         HcBase;
  UINT16                        LastErrSts;
  UINT8                         ActivePartition;
  BOOLEAN                       GptChecked;
  BOOLEAN                       GptActive;
  UINT64                        BackupEntryLba;
  UINT64                        BackupHdrLba;
  UINT8                         PatchedPrimary[33 * 512];
  UINT8                         PatchedBackup[33 * 512];
} QCOM_SDHCI_PRIVATE;

#define QCOM_SDHCI_FROM_THIS(a) CR (a, QCOM_SDHCI_PRIVATE, PassThru, QCOM_SDHCI_SIGNATURE)

typedef struct {
  VENDOR_DEVICE_PATH Mmc;
  EFI_DEVICE_PATH    End;
} QCOM_SDHCI_DEVICE_PATH;

STATIC QCOM_SDHCI_DEVICE_PATH mQcomSdhciDevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      {
        (UINT8)(sizeof (VENDOR_DEVICE_PATH)),
        (UINT8)((sizeof (VENDOR_DEVICE_PATH)) >> 8)
      }
    },
    { 0x8924A110, 0x7824, 0x4900, { 0x89, 0x17, 0x52, 0x49, 0x56, 0x41, 0x00, 0x01 } }
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    {
      sizeof (EFI_DEVICE_PATH_PROTOCOL),
      0
    }
  }
};

STATIC EMMC_DEVICE_PATH mEmmcDevicePathTemplate = {
  {
    MESSAGING_DEVICE_PATH,
    MSG_EMMC_DP,
    {
      (UINT8)(sizeof (EMMC_DEVICE_PATH)),
      (UINT8)((sizeof (EMMC_DEVICE_PATH)) >> 8)
    }
  },
  0
};

STATIC
VOID
SdhciResetCmdDat (
  IN UINTN HcBase
  )
{
  MmioWrite8 (HcBase + SDHCI_REG_SOFTWARE_RESET, SDHCI_SW_RST_CMD | SDHCI_SW_RST_DAT);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead8 (HcBase + SDHCI_REG_SOFTWARE_RESET) & (SDHCI_SW_RST_CMD | SDHCI_SW_RST_DAT)) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
EFI_STATUS
SdhciWaitInhibit (
  IN UINTN   HcBase,
  IN BOOLEAN NeedDat
  )
{
  UINT32 Mask = SDHCI_CMD_INHIBIT | (NeedDat ? SDHCI_DAT_INHIBIT : 0);
  for (UINTN i = 0; i < 500000; i++) {
    if ((MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE) & Mask) == 0) {
      return EFI_SUCCESS;
    }
    MicroSecondDelay (1);
  }
  return EFI_TIMEOUT;
}

STATIC
EFI_STATUS
SdhciTransferPio (
  IN     UINTN   HcBase,
  IN     BOOLEAN IsRead,
  IN OUT VOID    *Buffer,
  IN     UINT16  BlockSize,
  IN     UINT16  BlockCount
  )
{
  UINT32 *Buf32    = (UINT32 *)Buffer;
  UINT32  Words    = BlockSize / 4;
  UINT16  ReadyBit = IsRead ? SDHCI_INT_BUF_RD_READY : SDHCI_INT_BUF_WR_READY;

  for (UINT16 Blk = 0; Blk < BlockCount; Blk++) {
    BOOLEAN Ready = FALSE;
    for (UINTN Retry = 0; Retry < 1000000; Retry++) {
      UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
      if (IntSts & SDHCI_INT_ERROR) {
        MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
        MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);
        SdhciResetCmdDat (HcBase);
        return EFI_DEVICE_ERROR;
      }
      if (IntSts & ReadyBit) {
        MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, ReadyBit);
        Ready = TRUE;
        break;
      }
      MicroSecondDelay (1);
    }

    if (!Ready) {
      SdhciResetCmdDat (HcBase);
      return EFI_TIMEOUT;
    }

    for (UINT32 w = 0; w < Words; w++) {
      if (IsRead) {
        *Buf32++ = MmioRead32 (HcBase + SDHCI_REG_BUFFER_DATA_PORT);
      } else {
        MmioWrite32 (HcBase + SDHCI_REG_BUFFER_DATA_PORT, *Buf32++);
      }
    }
  }

  for (UINTN Retry = 0; Retry < 1000000; Retry++) {
    UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
    if (IntSts & SDHCI_INT_ERROR) {
      MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);
      SdhciResetCmdDat (HcBase);
      return EFI_DEVICE_ERROR;
    }
    if (IntSts & SDHCI_INT_XFER_COMPLETE) {
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, SDHCI_INT_XFER_COMPLETE);
      return EFI_SUCCESS;
    }
    MicroSecondDelay (1);
  }

  SdhciResetCmdDat (HcBase);
  return EFI_TIMEOUT;
}

//
// Galaxy J6+ (SM-J610F) Stock GPT RAM Overlay
// Samsung ABOOT locks Primary GPT (LBA 0..33) with eMMC Power-On Write Protect,
// so we expose stock p50 (cache, 300 MiB) as EFI System Partition (ESP) and
// stock p53 (userdata, 24.51 GiB) as Microsoft Basic Data purely in RAM.
//
#define J6P_GPT_PRI_HDR_LBA         1ULL
#define J6P_GPT_PRI_END_LBA         33ULL
#define J6P_GPT_BAK_ENT_LBA_DEFAULT 61071327ULL
#define J6P_GPT_BAK_HDR_LBA_DEFAULT 61071359ULL
#define J6P_GPT_P50_START           8814592ULL
#define J6P_GPT_P50_END             9428991ULL
#define J6P_GPT_P53_START           9674752ULL
#define J6P_GPT_P53_END_MIN         61071319ULL

STATIC CONST UINT8 mJ6pStockDiskGuid[16] = {
  0x32, 0x1B, 0x10, 0x98, 0xE2, 0xBB, 0xF2, 0x4B,
  0xA0, 0x6E, 0x2B, 0xB3, 0x3D, 0x00, 0x0C, 0x20
};
STATIC CONST UINT8 mEspTypeGuid[16] = {
  0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
  0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B
};
STATIC CONST UINT8 mWinTypeGuid[16] = {
  0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44,
  0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7
};

STATIC
UINT32
J6pCrc32 (
  IN CONST VOID *Buf,
  IN UINTN       Len
  )
{
  CONST UINT8 *Bytes = (CONST UINT8 *)Buf;
  UINT32       Crc   = 0xFFFFFFFFU;
  for (UINTN i = 0; i < Len; i++) {
    Crc ^= Bytes[i];
    for (UINTN b = 0; b < 8; b++) {
      if (Crc & 1U) {
        Crc = (Crc >> 1) ^ 0xEDB88320U;
      } else {
        Crc >>= 1;
      }
    }
  }
  return ~Crc;
}

STATIC
VOID
J6pWriteLe32 (
  OUT UINT8  *Dst,
  IN  UINT32  Val
  )
{
  Dst[0] = (UINT8)(Val & 0xFFU);
  Dst[1] = (UINT8)((Val >> 8) & 0xFFU);
  Dst[2] = (UINT8)((Val >> 16) & 0xFFU);
  Dst[3] = (UINT8)((Val >> 24) & 0xFFU);
}

STATIC
VOID
J6pWriteLe64 (
  OUT UINT8  *Dst,
  IN  UINT64  Val
  )
{
  J6pWriteLe32 (Dst, (UINT32)(Val & 0xFFFFFFFFULL));
  J6pWriteLe32 (Dst + 4, (UINT32)(Val >> 32));
}

STATIC
UINT32
J6pReadLe32 (
  IN CONST UINT8 *Src
  )
{
  return (UINT32)Src[0] |
         ((UINT32)Src[1] << 8) |
         ((UINT32)Src[2] << 16) |
         ((UINT32)Src[3] << 24);
}

STATIC
UINT64
J6pReadLe64 (
  IN CONST UINT8 *Src
  )
{
  return (UINT64)J6pReadLe32 (Src) | ((UINT64)J6pReadLe32 (Src + 4) << 32);
}

EFI_STATUS
EFIAPI
QcomSdhciPassThru (
  IN     EFI_SD_MMC_PASS_THRU_PROTOCOL       *This,
  IN     UINT8                                Slot,
  IN OUT EFI_SD_MMC_PASS_THRU_COMMAND_PACKET *Packet,
  IN     EFI_EVENT                            Event OPTIONAL
  );

STATIC
VOID
J6pInitGptOverlay (
  IN QCOM_SDHCI_PRIVATE *Private
  )
{
  EFI_SD_MMC_COMMAND_BLOCK            CmdBlk;
  EFI_SD_MMC_STATUS_BLOCK             StsBlk;
  EFI_SD_MMC_PASS_THRU_COMMAND_PACKET Pkt;
  EFI_STATUS                          Status;

  // Mark checked immediately to prevent any recursive reentry from CMD17 below.
  Private->GptChecked = TRUE;
  Private->GptActive  = FALSE;

  for (UINT32 Sec = 0; Sec < 33; Sec++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Pkt, sizeof (Pkt));
    CmdBlk.CommandIndex    = 17; // READ_SINGLE_BLOCK
    CmdBlk.CommandArgument = 1U + Sec;
    CmdBlk.CommandType     = SdMmcCommandTypeAdtc;
    CmdBlk.ResponseType    = SdMmcResponseTypeR1;
    Pkt.SdMmcCmdBlk        = &CmdBlk;
    Pkt.SdMmcStatusBlk     = &StsBlk;
    Pkt.InDataBuffer       = Private->PatchedPrimary + (Sec * 512U);
    Pkt.InTransferLength   = 512U;
    Status = QcomSdhciPassThru (&Private->PassThru, 0, &Pkt, NULL);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "[J6P] GPT overlay read LBA %u failed: %r\n", 1U + Sec, Status));
      return;
    }
  }

  UINT8 *PriHdr = Private->PatchedPrimary;
  UINT8 *PriEnt = Private->PatchedPrimary + 512U;
  if (AsciiStrnCmp ((CONST CHAR8 *)PriHdr, "EFI PART", 8) != 0) {
    DEBUG ((EFI_D_ERROR, "[J6P] GPT overlay: bad EFI PART signature\n"));
    return;
  }

  UINT32 HdrSize    = J6pReadLe32 (PriHdr + 12);
  UINT64 BakHdrLba  = J6pReadLe64 (PriHdr + 32);
  UINT32 NumEntries = J6pReadLe32 (PriHdr + 80);
  UINT32 EntrySize  = J6pReadLe32 (PriHdr + 84);
  if (HdrSize != 92 || NumEntries != 128 || EntrySize != 128 || BakHdrLba < 34) {
    DEBUG ((EFI_D_ERROR, "[J6P] GPT overlay: unexpected layout hs=%u ne=%u es=%u bak=%lu\n",
            HdrSize, NumEntries, EntrySize, BakHdrLba));
    return;
  }

  if (CompareMem (PriHdr + 56, mJ6pStockDiskGuid, 16) != 0) {
    DEBUG ((EFI_D_WARN, "[J6P] GPT overlay: DiskGUID mismatch, skipping patch\n"));
    return;
  }

  UINT8  *P50      = PriEnt + (49U * 128U);
  UINT8  *P53      = PriEnt + (52U * 128U);
  UINT64  P50Start = J6pReadLe64 (P50 + 32);
  UINT64  P50End   = J6pReadLe64 (P50 + 40);
  UINT64  P53Start = J6pReadLe64 (P53 + 32);
  UINT64  P53End   = J6pReadLe64 (P53 + 40);
  if (P50Start != J6P_GPT_P50_START || P50End != J6P_GPT_P50_END ||
      P53Start != J6P_GPT_P53_START || P53End < J6P_GPT_P53_END_MIN ||
      P53End >= (BakHdrLba - 32ULL)) {
    DEBUG ((
      EFI_D_ERROR,
      "[J6P] GPT overlay: p50/p53 LBA mismatch (p50=%lu..%lu p53=%lu..%lu bak=%lu), skipping patch\n",
      P50Start,
      P50End,
      P53Start,
      P53End,
      BakHdrLba
      ));
    return;
  }

  // Patch Type GUIDs: p50 (cache) -> ESP, p53 (userdata) -> Microsoft Basic Data
  CopyMem (P50, mEspTypeGuid, 16);
  CopyMem (P53, mWinTypeGuid, 16);

  // Hide stock Basic Data partitions p18 (pad) and p45 (apnhlos) from Windows drive letters (bit 63)
  UINT8 *P18 = PriEnt + (17U * 128U);
  UINT8 *P45 = PriEnt + (44U * 128U);
  J6pWriteLe64 (P18 + 48, J6pReadLe64 (P18 + 48) | BIT63);
  J6pWriteLe64 (P45 + 48, J6pReadLe64 (P45 + 48) | BIT63);

  // Recompute PartitionEntryArrayCRC32 and Primary HeaderCRC32
  UINT32 EntCrc = J6pCrc32 (PriEnt, 128U * 128U);
  J6pWriteLe32 (PriHdr + 88, EntCrc);
  J6pWriteLe32 (PriHdr + 16, 0);
  UINT32 PriHdrCrc = J6pCrc32 (PriHdr, HdrSize);
  J6pWriteLe32 (PriHdr + 16, PriHdrCrc);

  // Build matching Backup GPT (entries at BackupHdrLba-32, header at BackupHdrLba)
  UINT64 BakEntLba = BakHdrLba - 32ULL;
  CopyMem (Private->PatchedBackup, PriEnt, 128U * 128U);
  UINT8 *BakHdr = Private->PatchedBackup + (32U * 512U);
  CopyMem (BakHdr, PriHdr, 512U);
  J6pWriteLe64 (BakHdr + 24, BakHdrLba);   // MyLBA
  J6pWriteLe64 (BakHdr + 32, 1ULL);        // AlternateLBA
  J6pWriteLe64 (BakHdr + 72, BakEntLba);   // PartitionEntryLBA
  J6pWriteLe32 (BakHdr + 88, EntCrc);      // PartitionEntryArrayCRC32
  J6pWriteLe32 (BakHdr + 16, 0);
  UINT32 BakHdrCrc = J6pCrc32 (BakHdr, HdrSize);
  J6pWriteLe32 (BakHdr + 16, BakHdrCrc);

  Private->BackupEntryLba = BakEntLba;
  Private->BackupHdrLba   = BakHdrLba;
  Private->GptActive      = TRUE;

  DEBUG ((
    EFI_D_WARN,
    "[J6P] GPT RAM overlay active: p50=ESP p53=WIN (%lu..%lu bak=%lu) entCrc=0x%08x priCrc=0x%08x bakCrc=0x%08x\n",
    P53Start,
    P53End,
    BakHdrLba,
    EntCrc,
    PriHdrCrc,
    BakHdrCrc
    ));
}

EFI_STATUS
EFIAPI
QcomSdhciPassThru (
  IN     EFI_SD_MMC_PASS_THRU_PROTOCOL       *This,
  IN     UINT8                                Slot,
  IN OUT EFI_SD_MMC_PASS_THRU_COMMAND_PACKET *Packet,
  IN     EFI_EVENT                            Event OPTIONAL
  )
{
  QCOM_SDHCI_PRIVATE *Private;
  UINTN               HcBase;
  UINT16              CmdIndex;
  UINT32              CmdArg;
  UINT16              CmdReg;
  UINT16              XferMode;
  UINT32              TransferLen;
  BOOLEAN             IsRead;
  BOOLEAN             HasData;
  UINT16              BlockSize;
  UINT16              BlockCount;
  EFI_STATUS          Status;

  if (This == NULL || Packet == NULL || Slot != 0) {
    return EFI_INVALID_PARAMETER;
  }

  if (Packet->SdMmcCmdBlk == NULL || Packet->SdMmcStatusBlk == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if ((Packet->OutDataBuffer == NULL && Packet->OutTransferLength != 0) ||
      (Packet->InDataBuffer  == NULL && Packet->InTransferLength  != 0)) {
    return EFI_INVALID_PARAMETER;
  }

  Private     = QCOM_SDHCI_FROM_THIS (This);
  HcBase      = Private->HcBase;
  CmdIndex    = Packet->SdMmcCmdBlk->CommandIndex;
  CmdArg      = Packet->SdMmcCmdBlk->CommandArgument;
  IsRead      = (Packet->InTransferLength > 0);
  TransferLen = IsRead ? Packet->InTransferLength : Packet->OutTransferLength;
  HasData     = (TransferLen > 0);

  // Reset host bus width on CMD0 (keep GCC/LK clock intact on sdhci-msm)
  if (CmdIndex == 0) {
    UINT8 Hc = MmioRead8 (HcBase + SDHCI_REG_HOST_CONTROL);
    Hc &= ~(SDHCI_HC_4BIT_WIDTH | SDHCI_HC_8BIT_WIDTH | SDHCI_HC_HS_EN);
    MmioWrite8 (HcBase + SDHCI_REG_HOST_CONTROL, Hc);
  }

  // Block writes to Primary/Backup GPT on User Data Area (eMMC WP + overlay protection)
  if (!IsRead && HasData && Private->ActivePartition == 0 && (CmdIndex == 24 || CmdIndex == 25)) {
    UINT64 WriteBlocks = (TransferLen + 511U) / 512U;
    UINT64 WriteStart  = (UINT64)CmdArg;
    UINT64 WriteEnd    = WriteStart + WriteBlocks;
    UINT64 BakStart    = Private->GptActive ? Private->BackupEntryLba : J6P_GPT_BAK_ENT_LBA_DEFAULT;
    UINT64 BakEnd      = (Private->GptActive ? Private->BackupHdrLba : J6P_GPT_BAK_HDR_LBA_DEFAULT) + 1ULL;
    if ((WriteStart <= J6P_GPT_PRI_END_LBA) || (WriteStart < BakEnd && WriteEnd > BakStart)) {
      Packet->TransactionStatus = EFI_WRITE_PROTECTED;
      return EFI_WRITE_PROTECTED;
    }
  }

  Status = SdhciWaitInhibit (HcBase, HasData || (Packet->SdMmcCmdBlk->ResponseType == SdMmcResponseTypeR1b));
  if (EFI_ERROR (Status)) {
    Packet->TransactionStatus = Status;
    return Status;
  }

  // Clear pending interrupts
  MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
  MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);

  XferMode = 0;
  if (HasData) {
    if (TransferLen <= 512) {
      BlockSize  = (UINT16)TransferLen;
      BlockCount = 1;
    } else {
      BlockSize  = 512;
      BlockCount = (UINT16)(TransferLen / 512);
    }

    MmioWrite16 (HcBase + SDHCI_REG_BLOCK_SIZE, BlockSize);
    MmioWrite16 (HcBase + SDHCI_REG_BLOCK_COUNT, BlockCount);

    if (IsRead) {
      XferMode |= SDHCI_TM_DATA_DIR_READ;
    }
    if (BlockCount > 1) {
      XferMode |= SDHCI_TM_BLK_CNT_EN | SDHCI_TM_MULTI_BLK_SEL;
    }
  } else {
    BlockSize  = 0;
    BlockCount = 0;
  }

  MmioWrite16 (HcBase + SDHCI_REG_TRANSFER_MODE, XferMode);
  MmioWrite32 (HcBase + SDHCI_REG_ARGUMENT, CmdArg);

  CmdReg = (CmdIndex << 8);
  if (HasData) {
    CmdReg |= SDHCI_CMD_DATA_PRESENT;
  }

  if (Packet->SdMmcCmdBlk->CommandType == SdMmcCommandTypeBc) {
    CmdReg |= SDHCI_CMD_RESP_NONE;
  } else {
    switch (Packet->SdMmcCmdBlk->ResponseType) {
      case SdMmcResponseTypeR2:
        CmdReg |= SDHCI_CMD_RESP_136 | SDHCI_CMD_CRC_CHK_EN;
        break;
      case SdMmcResponseTypeR3:
      case SdMmcResponseTypeR4:
        CmdReg |= SDHCI_CMD_RESP_48;
        break;
      case SdMmcResponseTypeR1b:
      case SdMmcResponseTypeR5b:
        CmdReg |= SDHCI_CMD_RESP_48_BUSY | SDHCI_CMD_CRC_CHK_EN | SDHCI_CMD_INDEX_CHK_EN;
        break;
      default:
        CmdReg |= SDHCI_CMD_RESP_48 | SDHCI_CMD_CRC_CHK_EN | SDHCI_CMD_INDEX_CHK_EN;
        break;
    }
  }

  MmioWrite16 (HcBase + SDHCI_REG_COMMAND, CmdReg);

  // Wait for Command Complete (50 ms max)
  BOOLEAN CmdDone = FALSE;
  for (UINTN Retry = 0; Retry < 50000; Retry++) {
    UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
    if (IntSts & SDHCI_INT_ERROR) {
      Private->LastErrSts = MmioRead16 (HcBase + SDHCI_REG_ERR_INT_STATUS);
      MmioWrite16 (HcBase + SDHCI_REG_ERR_INT_STATUS, 0xFFFF);
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, 0xFFFF);
      SdhciResetCmdDat (HcBase);
      Packet->TransactionStatus = EFI_DEVICE_ERROR;
      return EFI_DEVICE_ERROR;
    }
    if (IntSts & SDHCI_INT_CMD_COMPLETE) {
      MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, SDHCI_INT_CMD_COMPLETE);
      CmdDone = TRUE;
      break;
    }
    MicroSecondDelay (1);
  }

  if (!CmdDone) {
    DEBUG ((
      EFI_D_ERROR,
      "QcomSdhci: CMD%d timeout Prs=0x%x Int=0x%x Err=0x%x\n",
      CmdIndex,
      MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE),
      MmioRead16 (HcBase + SDHCI_REG_INT_STATUS),
      MmioRead16 (HcBase + SDHCI_REG_ERR_INT_STATUS)
      ));
    SdhciResetCmdDat (HcBase);
    Packet->TransactionStatus = EFI_TIMEOUT;
    return EFI_TIMEOUT;
  }

  // Read Response
  ZeroMem (Packet->SdMmcStatusBlk, sizeof (EFI_SD_MMC_STATUS_BLOCK));
  if (Packet->SdMmcCmdBlk->CommandType != SdMmcCommandTypeBc) {
    Packet->SdMmcStatusBlk->Resp0 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE0);
    if (Packet->SdMmcCmdBlk->ResponseType == SdMmcResponseTypeR2) {
      Packet->SdMmcStatusBlk->Resp1 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE1);
      Packet->SdMmcStatusBlk->Resp2 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE2);
      Packet->SdMmcStatusBlk->Resp3 = MmioRead32 (HcBase + SDHCI_REG_RESPONSE3);
    }
  }

  // Wait busy if R1b
  if (Packet->SdMmcCmdBlk->ResponseType == SdMmcResponseTypeR1b && !HasData) {
    for (UINTN Retry = 0; Retry < 1000000; Retry++) {
      UINT16 IntSts = MmioRead16 (HcBase + SDHCI_REG_INT_STATUS);
      if (IntSts & SDHCI_INT_XFER_COMPLETE) {
        MmioWrite16 (HcBase + SDHCI_REG_INT_STATUS, SDHCI_INT_XFER_COMPLETE);
        break;
      }
      if ((MmioRead32 (HcBase + SDHCI_REG_PRESENT_STATE) & SDHCI_DAT_INHIBIT) == 0) {
        break;
      }
      MicroSecondDelay (1);
    }
  }

  // Data Transfer (PIO)
  if (HasData) {
    VOID *Buf = IsRead ? Packet->InDataBuffer : Packet->OutDataBuffer;
    Status    = SdhciTransferPio (HcBase, IsRead, Buf, BlockSize, BlockCount);
    if (EFI_ERROR (Status)) {
      Packet->TransactionStatus = Status;
      return Status;
    }

    // Apply cached 33-sector Primary/Backup GPT RAM overlay on UDA reads.
    // Handles split LBA 1 / LBA 2..33 / LBA 0..33 / Backup GPT reads with matching CRCs.
    if (IsRead && Private->ActivePartition == 0 && BlockSize == 512 &&
        (CmdIndex == 17 || CmdIndex == 18)) {
      UINT64 ReadStart = (UINT64)CmdArg;
      UINT64 ReadEnd   = ReadStart + (UINT64)BlockCount;
      UINT64 BakStart  = Private->GptActive ? Private->BackupEntryLba : J6P_GPT_BAK_ENT_LBA_DEFAULT;
      UINT64 BakEnd    = (Private->GptActive ? Private->BackupHdrLba : J6P_GPT_BAK_HDR_LBA_DEFAULT) + 1ULL;
      BOOLEAN HitPri   = (ReadStart <= J6P_GPT_PRI_END_LBA && ReadEnd > J6P_GPT_PRI_HDR_LBA);
      BOOLEAN HitBak   = (ReadStart < BakEnd && ReadEnd > BakStart);

      if ((HitPri || HitBak) && !Private->GptChecked) {
        J6pInitGptOverlay (Private);
      }
      if (Private->GptActive && (HitPri || HitBak)) {
        UINT8 *OutBytes = (UINT8 *)Buf;
        for (UINT64 i = 0; i < (UINT64)BlockCount; i++) {
          UINT64 Lba = ReadStart + i;
          if (Lba >= J6P_GPT_PRI_HDR_LBA && Lba <= J6P_GPT_PRI_END_LBA) {
            CopyMem (OutBytes + (i * 512U), Private->PatchedPrimary + ((Lba - J6P_GPT_PRI_HDR_LBA) * 512U), 512U);
          } else if (Lba >= Private->BackupEntryLba && Lba <= Private->BackupHdrLba) {
            CopyMem (OutBytes + (i * 512U), Private->PatchedBackup + ((Lba - Private->BackupEntryLba) * 512U), 512U);
          }
        }
      }
    }
  }

  // Track eMMC CMD6 to update host bus width, speed & active partition
  if (CmdIndex == 6) {
    UINT8 Access = (CmdArg >> 24) & 0x3;
    UINT8 Index  = (CmdArg >> 16) & 0xFF;
    UINT8 Value  = (CmdArg >> 8)  & 0xFF;
    if (Access == 3 && Index == 179) { // EXT_CSD_PART_CONFIG
      Private->ActivePartition = Value & 0x7;
    } else if (Access == 3 && Index == 183) { // EXT_CSD_BUS_WIDTH
      UINT8 Hc = MmioRead8 (HcBase + SDHCI_REG_HOST_CONTROL);
      Hc &= ~(SDHCI_HC_4BIT_WIDTH | SDHCI_HC_8BIT_WIDTH);
      if (Value == 2 || Value == 6) {
        Hc |= SDHCI_HC_8BIT_WIDTH;
      } else if (Value == 1 || Value == 5) {
        Hc |= SDHCI_HC_4BIT_WIDTH;
      }
      MmioWrite8 (HcBase + SDHCI_REG_HOST_CONTROL, Hc);
    } else if (Access == 3 && Index == 185) { // EXT_CSD_HS_TIMING
      UINT8 Hc = MmioRead8 (HcBase + SDHCI_REG_HOST_CONTROL);
      if (Value >= 1) {
        Hc |= SDHCI_HC_HS_EN;
      } else {
        Hc &= ~SDHCI_HC_HS_EN;
      }
      MmioWrite8 (HcBase + SDHCI_REG_HOST_CONTROL, Hc);
    }
  }

  Packet->TransactionStatus = EFI_SUCCESS;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
QcomSdhciGetNextSlot (
  IN     EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN OUT UINT8                         *Slot
  )
{
  if (This == NULL || Slot == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (*Slot == 0xFF) {
    *Slot = 0;
    return EFI_SUCCESS;
  }

  return EFI_NOT_FOUND;
}

EFI_STATUS
EFIAPI
QcomSdhciBuildDevicePath (
  IN     EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN     UINT8                          Slot,
  IN OUT EFI_DEVICE_PATH_PROTOCOL     **DevicePath
  )
{
  EMMC_DEVICE_PATH *EmmcNode;

  if (This == NULL || DevicePath == NULL || Slot != 0) {
    return EFI_INVALID_PARAMETER;
  }

  EmmcNode = AllocateCopyPool (sizeof (EMMC_DEVICE_PATH), &mEmmcDevicePathTemplate);
  if (EmmcNode == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  *DevicePath = (EFI_DEVICE_PATH_PROTOCOL *)EmmcNode;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
QcomSdhciGetSlotNumber (
  IN  EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN  EFI_DEVICE_PATH_PROTOCOL      *DevicePath,
  OUT UINT8                         *Slot
  )
{
  if (This == NULL || DevicePath == NULL || Slot == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (DevicePath->Type != MESSAGING_DEVICE_PATH ||
      DevicePath->SubType != MSG_EMMC_DP ||
      DevicePathNodeLength (DevicePath) != sizeof (EMMC_DEVICE_PATH)) {
    return EFI_UNSUPPORTED;
  }

  *Slot = 0;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
QcomSdhciResetDevice (
  IN EFI_SD_MMC_PASS_THRU_PROTOCOL *This,
  IN UINT8                          Slot
  )
{
  return EFI_UNSUPPORTED;
}

STATIC
EFI_STATUS
QcomSdhciIdentifyEmmc (
  IN QCOM_SDHCI_PRIVATE *Private
  )
{
  EFI_STATUS                           Status;
  EFI_SD_MMC_COMMAND_BLOCK             CmdBlk;
  EFI_SD_MMC_STATUS_BLOCK              StsBlk;
  EFI_SD_MMC_PASS_THRU_COMMAND_PACKET  Packet;

  // 0. Wake eMMC from LK Sleep state (mmc_put_card_to_sleep uses CMD5 with RCA=2)
  //    In Sleep state, eMMC ignores CMD0/CMD1 until CMD5 awake (BIT15=0) is sent!
  UINT32 WakeRcas[] = { 2, 1 };
  for (UINTN i = 0; i < 2; i++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 5;
    CmdBlk.CommandArgument = (WakeRcas[i] << 16); // BIT15=0 => AWAKE
    CmdBlk.CommandType     = SdMmcCommandTypeAc;
    CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    MicroSecondDelay (2000);
  }

  // 1. CMD0: GO_IDLE_STATE (reset card to Idle state)
  ZeroMem (&CmdBlk, sizeof (CmdBlk));
  ZeroMem (&StsBlk, sizeof (StsBlk));
  ZeroMem (&Packet, sizeof (Packet));
  CmdBlk.CommandIndex    = 0;
  CmdBlk.CommandArgument = 0;
  CmdBlk.CommandType     = SdMmcCommandTypeBc;
  Packet.SdMmcCmdBlk     = &CmdBlk;
  Packet.SdMmcStatusBlk  = &StsBlk;
  Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD0 failed: %r\n", Status));
    return Status;
  }
  MicroSecondDelay (2000);

  // 2. CMD1: SEND_OP_COND (poll until BIT31 ready, max 100 retries)
  BOOLEAN Ready = FALSE;
  UINT32  LastOcr = 0;
  EFI_STATUS LastCmd1Sts = EFI_SUCCESS;
  for (UINTN Retry = 0; Retry < 100; Retry++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 1;
    CmdBlk.CommandArgument = 0x40FF8080;
    CmdBlk.CommandType     = SdMmcCommandTypeBcr;
    CmdBlk.ResponseType    = SdMmcResponseTypeR3;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    LastCmd1Sts = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    LastOcr = StsBlk.Resp0;
    if (!EFI_ERROR (LastCmd1Sts) && (StsBlk.Resp0 & BIT31)) {
      Ready = TRUE;
      break;
    }
    MicroSecondDelay (5000);
  }
  if (!Ready) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD1 fail sts=%r ocr=0x%08x err=0x%04x\n", LastCmd1Sts, LastOcr, Private->LastErrSts));
    return EFI_TIMEOUT;
  }
  DEBUG ((EFI_D_WARN, "QcomSdhci: CMD1 OK ocr=0x%08x\n", LastOcr));
  MicroSecondDelay (5000);

  // 3. CMD2: ALL_SEND_CID (retry up to 3 times)
  Status = EFI_DEVICE_ERROR;
  for (UINTN Retry = 0; Retry < 3; Retry++) {
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 2;
    CmdBlk.CommandArgument = 0;
    CmdBlk.CommandType     = SdMmcCommandTypeBcr;
    CmdBlk.ResponseType    = SdMmcResponseTypeR2;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    if (!EFI_ERROR (Status)) {
      break;
    }
    MicroSecondDelay (5000);
  }
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD2 failed: %r err=0x%04x\n", Status, Private->LastErrSts));
    return Status;
  }

  // 4. CMD3: SET_RELATIVE_ADDR (RCA = Slot + 1 = 1, leaves card in Standby for EmmcDxe)
  ZeroMem (&CmdBlk, sizeof (CmdBlk));
  ZeroMem (&StsBlk, sizeof (StsBlk));
  ZeroMem (&Packet, sizeof (Packet));
  CmdBlk.CommandIndex    = 3;
  CmdBlk.CommandArgument = (1 << 16);
  CmdBlk.CommandType     = SdMmcCommandTypeAc;
  CmdBlk.ResponseType    = SdMmcResponseTypeR1;
  Packet.SdMmcCmdBlk     = &CmdBlk;
  Packet.SdMmcStatusBlk  = &StsBlk;
  Status = QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: CMD3 failed: %r\n", Status));
    return Status;
  }

  DEBUG ((EFI_D_WARN, "QcomSdhci: eMMC identified (RCA=1)\n"));
  return EFI_SUCCESS;
}

STATIC
VOID
SdhciMsmSetAppsClockXo (
  IN UINT32 CfgRcgr
  )
{
  // Clear M/N/D for bypass/divider mode on XO (19.2 MHz, source 0)
  MmioWrite32 (GCC_SDCC1_APPS_M, 0);
  MmioWrite32 (GCC_SDCC1_APPS_N, 0);
  MmioWrite32 (GCC_SDCC1_APPS_D, 0);
  MmioWrite32 (GCC_SDCC1_APPS_CFG_RCGR, CfgRcgr);
  MmioOr32 (GCC_SDCC1_APPS_CMD_RCGR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC1_APPS_CMD_RCGR) & BIT0) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
VOID
SdhciMsmSetAppsClock400k (VOID)
{
  // Official gcc-msm8916/8917 F(400000, P_XO, 12, 1, 4): 19.2 MHz / 12 * (1/4) = 400 kHz
  MmioWrite32 (GCC_SDCC1_APPS_M, 0x00000001);
  MmioWrite32 (GCC_SDCC1_APPS_N, 0x000000FC); // ~(4 - 1) & 0xFF
  MmioWrite32 (GCC_SDCC1_APPS_D, 0x000000FB); // ~4 & 0xFF
  MmioWrite32 (GCC_SDCC1_APPS_CFG_RCGR, (2 << 12) | 0x17);
  MmioOr32 (GCC_SDCC1_APPS_CMD_RCGR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC1_APPS_CMD_RCGR) & BIT0) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
VOID
SpmiEnsureLdoOn (
  IN CONST CHAR8 *Name,
  IN UINT32       TargetPpid
  )
{
  INT32 LdoCh = -1;
  for (UINT32 Ch = 0; Ch < 256; Ch++) {
    UINT32 Ppid = (MmioRead32 (SPMI_CHNL_TABLE (Ch)) >> 8) & 0xFFF;
    if (Ppid == TargetPpid) {
      LdoCh = (INT32)Ch;
      break;
    }
  }

  UINT8  EnCtl  = 0;
  UINT8  Sts1   = 0;
  UINT32 WrSts  = 0;
  if (LdoCh >= 0) {
    UINTN ObsBase = SPMI_OBSRVR_BASE + SPMI_V2_CHNL_STRIDE * (UINT32)LdoCh;
    MmioWrite32 (ObsBase + SPMI_REG_CMD, (SPMI_CMD_EXT_READL << 27) | (0x46 << 4));
    for (UINTN i = 0; i < 1000; i++) {
      if (MmioRead32 (ObsBase + SPMI_REG_STATUS) & BIT0) {
        EnCtl = (UINT8)(MmioRead32 (ObsBase + SPMI_REG_RDATA0) & 0xFF);
        break;
      }
      MicroSecondDelay (1);
    }

    MmioWrite32 (ObsBase + SPMI_REG_CMD, (SPMI_CMD_EXT_READL << 27) | (0x08 << 4));
    for (UINTN i = 0; i < 1000; i++) {
      if (MmioRead32 (ObsBase + SPMI_REG_STATUS) & BIT0) {
        Sts1 = (UINT8)(MmioRead32 (ObsBase + SPMI_REG_RDATA0) & 0xFF);
        break;
      }
      MicroSecondDelay (1);
    }

    // If LDO is OFF, attempt enabling via SPMI Chnls
    if ((EnCtl & BIT7) == 0) {
      UINTN ChBase = SPMI_CHNLS_BASE + SPMI_V2_CHNL_STRIDE * (UINT32)LdoCh;
      MmioWrite32 (ChBase + SPMI_REG_WDATA0, 0x80);
      MmioWrite32 (ChBase + SPMI_REG_CMD, (SPMI_CMD_EXT_WRITEL << 27) | (0x46 << 4));
      for (UINTN i = 0; i < 1000; i++) {
        WrSts = MmioRead32 (ChBase + SPMI_REG_STATUS);
        if (WrSts & BIT0) {
          break;
        }
        MicroSecondDelay (1);
      }
      MicroSecondDelay (5000);
    }
  }

  DEBUG ((EFI_D_WARN, "QcomSdhci: %a(0x%x) Ch=%d En=0x%02x Sts=0x%02x WrSts=0x%02x\n",
    Name, TargetPpid, LdoCh, EnCtl, Sts1, WrSts));
}


STATIC
VOID
SdhciMsmEnsureLdo8On (VOID)
{
  SpmiEnsureLdoOn ("L8",  PM8937_L8_PPID);
  // NOTE: riva-only RpmSmdEnableLdo10() and Bq25601EnableOtg5v() removed for J6+!
  // On J6+, BLSP2_QUP1 (0x07AF5000) clocks are gated off and touching it causes NOC reboot.

  // Ensure SDC1 TLMM pads have active drive/pull (CLK=16mA no-pull, CMD/DATA=10mA pull-up)
  MmioWrite32 (TLMM_SDC1_HDRV_PULL_CTL, 0x00016DB6);
}

STATIC
VOID
SdhciMsmEnableClocks (VOID)
{
  // Enable AHB clock
  MmioOr32 (GCC_SDCC1_AHB_CBCR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC1_AHB_CBCR) & BIT31) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }

  // Configure APPS clock to 400 kHz (required for eMMC open-drain CMD1)
  SdhciMsmSetAppsClock400k ();

  // Enable APPS clock
  MmioOr32 (GCC_SDCC1_APPS_CBCR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_SDCC1_APPS_CBCR) & BIT31) == 0) {
      break;
    }
    MicroSecondDelay (1);
  }
}

STATIC
VOID
SdhciMsmAckPwrIrq (
  IN UINTN CoreBase
  )
{
  for (UINTN Retry = 0; Retry < 1000; Retry++) {
    UINT32 PwrSts = MmioRead32 (CoreBase + CORE_PWRCTL_STATUS);
    if (PwrSts != 0) {
      MmioWrite32 (CoreBase + CORE_PWRCTL_CLEAR, PwrSts);
      UINT32 Ack = 0;
      if (PwrSts & (CORE_PWRCTL_BUS_OFF | CORE_PWRCTL_BUS_ON)) {
        Ack |= CORE_PWRCTL_BUS_SUCCESS;
      }
      if (PwrSts & (CORE_PWRCTL_IO_LOW | CORE_PWRCTL_IO_HIGH)) {
        Ack |= CORE_PWRCTL_IO_SUCCESS;
      }
      if (Ack != 0) {
        MmioWrite32 (CoreBase + CORE_PWRCTL_CTL, Ack);
      }
      return;
    }
    MicroSecondDelay (10);
  }
}

EFI_STATUS
EFIAPI
QcomSdhciEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_STATUS                   Status;
  EFI_MEMORY_REGION_DESCRIPTOR Sdhci1Region;
  QCOM_SDHCI_PRIVATE          *Private;

  Status = LocateMemoryRegionByName ("SDHCI1", &Sdhci1Region);
  if (EFI_ERROR (Status) || Sdhci1Region.Address == 0) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: Failed to locate SDHCI1 region!\n"));
    return EFI_NOT_FOUND;
  }

  Private = AllocateZeroPool (sizeof (QCOM_SDHCI_PRIVATE));
  if (Private == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Private->Signature                   = QCOM_SDHCI_SIGNATURE;
  Private->CoreBase                    = (UINTN)Sdhci1Region.Address;
  Private->HcBase                      = Private->CoreBase + 0x900;
  Private->PassThru.IoAlign            = sizeof (UINT32);
  Private->PassThru.PassThru           = QcomSdhciPassThru;
  Private->PassThru.GetNextSlot        = QcomSdhciGetNextSlot;
  Private->PassThru.BuildDevicePath    = QcomSdhciBuildDevicePath;
  Private->PassThru.GetSlotNumber      = QcomSdhciGetSlotNumber;
  Private->PassThru.ResetDevice        = QcomSdhciResetDevice;

  // Ensure PM8937 L8 (eMMC 2.9V VCC) and SDC1 TLMM pads are active
  SdhciMsmEnsureLdo8On ();

  // Enable GCC SDCC1 AHB + APPS clocks (LK disables them in platform_uninit)
  SdhciMsmEnableClocks ();

  // 1. Reset Qualcomm SDCC Core (MCI_POWER_SW_RST)
  MmioOr32 (Private->CoreBase + MCI_POWER, MCI_POWER_SW_RST);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (Private->CoreBase + MCI_POWER) & MCI_POWER_SW_RST) == 0) {
      break;
    }
    MicroSecondDelay (10);
  }

  // 2. Enable Qualcomm SDHCI Mode (HC_MODE_EN | FF_CLK_SW_RST_DIS)
  MmioWrite32 (Private->CoreBase + MCI_HC_MODE, MCI_HC_MODE_EN | MCI_HC_FF_CLK_SW_RST_DIS);

  // 3. SDHCI SW_RST_ALL
  MmioWrite8 (Private->HcBase + SDHCI_REG_SOFTWARE_RESET, SDHCI_SW_RST_ALL);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead8 (Private->HcBase + SDHCI_REG_SOFTWARE_RESET) & SDHCI_SW_RST_ALL) == 0) {
      break;
    }
    MicroSecondDelay (10);
  }
  SdhciMsmAckPwrIrq (Private->CoreBase);

  // 4. Reset VENDOR_SPEC to POR value (0xA9C clears LK HS400/DLL select-in bits!) + 1.8V IO pad
  MmioWrite32 (Private->HcBase + SDHCI_REG_VENDOR_SPEC, CORE_VENDOR_SPEC_POR_VAL | SDHCI_VENDOR_IO_PAD_SW_EN | SDHCI_VENDOR_IO_PAD_SW_1P8V);

  // Enable SD Bus Power + 1.8V Signaling
  MmioWrite8 (Private->HcBase + SDHCI_REG_POWER_CONTROL, 0x0B); // 1.8V + Bus Power ON
  SdhciMsmAckPwrIrq (Private->CoreBase);
  MmioOr16 (Private->HcBase + SDHCI_REG_HOST_CONTROL2, SDHCI_HC2_1P8V_SIG_EN);
  SdhciMsmAckPwrIrq (Private->CoreBase);
  MicroSecondDelay (2000);

  // 5. Enable Internal Clock & SD Clock
  MmioWrite16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL, SDHCI_CC_INT_CLK_EN);
  for (UINTN i = 0; i < 10000; i++) {
    if (MmioRead16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL) & SDHCI_CC_INT_CLK_STABLE) {
      break;
    }
    MicroSecondDelay (1);
  }
  MmioWrite16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL, SDHCI_CC_INT_CLK_EN | SDHCI_CC_SD_CLK_EN);

  // 6. Enable status bits (polling mode: Signal Enable = 0)
  MmioWrite16 (Private->HcBase + SDHCI_REG_INT_STATUS_EN, 0xFFFF);
  MmioWrite16 (Private->HcBase + SDHCI_REG_ERR_INT_STATUS_EN, 0xFFFF);
  MmioWrite16 (Private->HcBase + SDHCI_REG_INT_SIGNAL_EN, 0x0000);
  MmioWrite8  (Private->HcBase + SDHCI_REG_TIMEOUT_CONTROL, 0x0E);

  DEBUG ((
    EFI_D_WARN,
    "QcomSdhci: Pwr=0x%02x Clk=0x%04x Prs=0x%08x PwrSts=0x%x\n",
    MmioRead8 (Private->HcBase + SDHCI_REG_POWER_CONTROL),
    MmioRead16 (Private->HcBase + SDHCI_REG_CLOCK_CONTROL),
    MmioRead32 (Private->HcBase + SDHCI_REG_PRESENT_STATE),
    MmioRead32 (Private->CoreBase + CORE_PWRCTL_STATUS)
    ));

  // Identify eMMC (CMD0 -> CMD1 -> CMD2 -> CMD3 RCA=1) so EmmcDxe can bind
  Status = QcomSdhciIdentifyEmmc (Private);
  if (EFI_ERROR (Status)) {
    DEBUG ((
      EFI_D_ERROR,
      "QcomSdhci: id fail (%r) Prs=0x%x Int=0x%x Err=0x%x\n",
      Status,
      MmioRead32 (Private->HcBase + SDHCI_REG_PRESENT_STATE),
      MmioRead16 (Private->HcBase + SDHCI_REG_INT_STATUS),
      MmioRead16 (Private->HcBase + SDHCI_REG_ERR_INT_STATUS)
      ));
#ifndef MDEPKG_NDEBUG
    MicroSecondDelay (4000000);
#endif
    FreePool (Private);
    return Status;
  }

  // Raise APPS clock to 19.2 MHz (XO bypass) first, then switch eMMC to 8-bit High Speed (50 MHz)
  SdhciMsmSetAppsClockXo (0x00000000);
  {
    EFI_SD_MMC_COMMAND_BLOCK            CmdBlk;
    EFI_SD_MMC_STATUS_BLOCK             StsBlk;
    EFI_SD_MMC_PASS_THRU_COMMAND_PACKET Packet;

    // CMD7: SELECT_CARD (RCA=1) -> Transfer state
    ZeroMem (&CmdBlk, sizeof (CmdBlk));
    ZeroMem (&StsBlk, sizeof (StsBlk));
    ZeroMem (&Packet, sizeof (Packet));
    CmdBlk.CommandIndex    = 7;
    CmdBlk.CommandArgument = (1 << 16);
    CmdBlk.CommandType     = SdMmcCommandTypeAc;
    CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
    Packet.SdMmcCmdBlk     = &CmdBlk;
    Packet.SdMmcStatusBlk  = &StsBlk;
    if (!EFI_ERROR (QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL))) {
      // CMD6: SWITCH EXT_CSD[183] BUS_WIDTH = 2 (8-bit SDR)
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 6;
      CmdBlk.CommandArgument = 0x03B70200;
      CmdBlk.CommandType     = SdMmcCommandTypeAc;
      CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      if (!EFI_ERROR (QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL))) {
        MmioOr8 (Private->HcBase + SDHCI_REG_HOST_CONTROL, BIT5); // 8-bit bus width
      }

      // CMD6: SWITCH EXT_CSD[185] HS_TIMING = 1 (High Speed)
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 6;
      CmdBlk.CommandArgument = 0x03B90100;
      CmdBlk.CommandType     = SdMmcCommandTypeAc;
      CmdBlk.ResponseType    = SdMmcResponseTypeR1b;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      if (!EFI_ERROR (QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL))) {
        MmioOr8 (Private->HcBase + SDHCI_REG_HOST_CONTROL, BIT2); // High Speed enable
        SdhciMsmSetAppsClockXo (0x0000011F);                      // GPLL0 / 16 = 50 MHz
      }

      // CMD7: DESELECT_CARD (RCA=0) -> Standby state for EmmcDxe
      ZeroMem (&CmdBlk, sizeof (CmdBlk));
      ZeroMem (&StsBlk, sizeof (StsBlk));
      ZeroMem (&Packet, sizeof (Packet));
      CmdBlk.CommandIndex    = 7;
      CmdBlk.CommandArgument = 0;
      CmdBlk.CommandType     = SdMmcCommandTypeBc;
      Packet.SdMmcCmdBlk     = &CmdBlk;
      Packet.SdMmcStatusBlk  = &StsBlk;
      QcomSdhciPassThru (&Private->PassThru, 0, &Packet, NULL);
    }
    DEBUG ((EFI_D_ERROR, "QcomSdhci: Ready HC1=0x%02x\n", MmioRead8 (Private->HcBase + SDHCI_REG_HOST_CONTROL)));
  }
#ifndef MDEPKG_NDEBUG
  MicroSecondDelay (2000000);
#endif

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &Private->ControllerHandle,
                  &gEfiDevicePathProtocolGuid,
                  &mQcomSdhciDevicePath,
                  &gEfiSdMmcPassThruProtocolGuid,
                  &Private->PassThru,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "QcomSdhci: InstallMultipleProtocolInterfaces failed: %r\n", Status));
    FreePool (Private);
  }

  return Status;
}
