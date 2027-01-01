/*
 * J6pWcnssDxe.c - Non-fatal AArch64 WCNSS Pronto PIL Handoff (Chặng B1)
 * Target: Samsung Galaxy J6+ (SM-J610F / j6primelte / MSM8917 Rev06)
 *
 * Strictly loads stock J6+ firmware blobs from ESP (\EFI\j6p_fw\wcnss\wcnss.*)
 * (NEVER touches apnhlos p45 or modem p44), validates ELF32 segments against
 * WCNSS FW Region (0x8DA00000..0x8E0FFFFF), opens RPM-SMD (0x86300000),
 * votes Rev06 DTB rails, probes IRIS/XO, executes AArch64 TZ SMC (SMC64/SMC32)
 * PAS_ID=6 auth-and-reset, and verifies SMD WCNSS_CTRL WCNSS_VERSION_REQ.
 *
 * 100% NON-FATAL: any failure logs exact stage/status and rolls back cleanly
 * so Phase A Windows 11 always boots normally. Never calls ResetSystem/CpuDeadLoop.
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

// ---------------------------------------------------------------------------
// Hardware constants verified against J6+ Rev06 DTB (j6primelte_rev06.dts)
// ---------------------------------------------------------------------------
#define J6P_WCNSS_FW_BASE       0x8DA00000U
#define J6P_WCNSS_FW_SIZE       0x00700000U
#define J6P_WCNSS_PAS_ID        6U
#define J6P_WCNSS_MAX_MDT       65536U
#define J6P_WCNSS_MAX_SEGS      64U

#define J6P_SMEM_BASE           0x86300000U
#define J6P_SMEM_SIZE           0x00100000U
#define J6P_RPM_AUX_BASE        0x00060000U
#define J6P_RPM_AUX_SIZE        0x00008000U
#define J6P_APCS_IPC_DOORBELL   0x0B011008U
#define J6P_IPC_RPM_BIT         0x00000001U
#define J6P_IPC_WCNSS_BIT       0x00020000U

#define J6P_TLMM_BASE           0x01000000U
#define J6P_PRONTO_PHY_BASE     0x0A21B000U
#define J6P_PRONTO_PMU          (J6P_PRONTO_PHY_BASE + 0x1004U)
#define J6P_PRONTO_SPARE        (J6P_PRONTO_PHY_BASE + 0x1088U)
#define J6P_PRONTO_IRIS         (J6P_PRONTO_PHY_BASE + 0x1134U)

#define J6P_GCC_CRYPTO_CFG      0x01816008U
#define J6P_GCC_CRYPTO_CBCR     0x0181601CU
#define J6P_GCC_CRYPTO_AXI      0x01816020U
#define J6P_GCC_CRYPTO_AHB      0x01816024U
#define J6P_GCC_CLOCK_VOTE      0x01845004U
#define J6P_GCC_CRYPTO_MASK     0x00000007U

// TrustZone SCM / PAS base function IDs (SIP=2, SVC=2/6)
#define J6P_SCM_ATOMIC_BIT      0x80000000U
#define J6P_SCM_SMC64_BIT       0x40000000U
#define J6P_SCM_QUERY_BASE      0x02000601U
#define J6P_PAS_INIT_BASE       0x02000201U
#define J6P_PAS_MEM_BASE        0x02000202U
#define J6P_PAS_START_BASE      0x02000205U
#define J6P_PAS_STOP_BASE       0x02000206U
#define J6P_SCM_INTERRUPTED     1U
#define J6P_SCM_BUSY            0xFFFFFFF4U // (UINT32)(-12)

// RPM wire resource types and keys (ASCII little-endian)
#define RPM_TYPE_LDOA           0x616F646CU // "ldoa"
#define RPM_TYPE_SMPA           0x61706D73U // "smpa"
#define RPM_TYPE_CLK0           0x306B6C63U // "clk0"
#define RPM_TYPE_CLKA           0x616B6C63U // "clka"
#define RPM_KEY_ENAB            0x62616E45U // "Enab"
#define RPM_KEY_SWEN            0x6E657773U // "swen"
#define RPM_KEY_UV              0x00007675U // "uv\0\0"
#define RPM_KEY_MA              0x0000616DU // "ma\0\0"
#define RPM_KEY_VLVL            0x6C766C76U // "vlvl"

// WCNSS SMD constants
#define WCNSS_SMD_HALF          20U
#define WCNSS_SMD_TAIL          12U
#define WCNSS_SMD_HEAD          16U
#define WCNSS_SMD_PREFIX        20U
#define WCNSS_SMD_RESERVE       4U
#define WCNSS_SMD_MAX_PKT       4096U

// RPM SMD constants
#define RPM_SMD_HALF            44U
#define RPM_SMD_TAIL            36U
#define RPM_SMD_HEAD            40U

// Firmware paths strictly on GPT ESP (p50)
#define J6P_WCNSS_MDT_PATH      L"\\EFI\\j6p_fw\\wcnss\\wcnss.mdt"
#define J6P_WCNSS_SEG_FMT       L"\\EFI\\j6p_fw\\wcnss\\wcnss.b%02u"
#define J6P_WCNSS_LIVE_FLAG     L"\\EFI\\j6p_fw\\wcnss\\live_handoff.flag"
#define J6P_WCNSS_NV_PATH       L"\\EFI\\j6p_fw\\wcnss\\WCNSS_qcom_wlan_nv.bin"
#define J6P_WCNSS_MAC_CFG_PATH  L"\\EFI\\j6p_fw\\wcnss\\WCNSS_mac_cfg.bin"
#define J6P_ADSP_LIVE_FLAG      L"\\EFI\\j6p_fw\\adsp\\adsp_live.flag"

// Revision-7 Live Handoff report page (carved in MemoryMapLib.c & ACPI DSDT)
#define J6P_WCNSS_REPORT_ADDR   0xA9540000U
#define J6P_WCNSS_REPORT_BYTES  4096U
#define J6P_REPORT_MAGIC        0x33574E4AU // "JNW3"
#define J6P_REPORT_REV          7U
#define J6P_LIVE_STAGE          56U
#define J6P_LIVE_VALUE          0x4556494CU // "LIVE"
#define J6P_STOCK_NV_SIZE       29816U
#define J6P_NV_FRAGMENT_SIZE    3072U
#define J6P_NV_REQUEST          0x01000002U
#define J6P_NV_RESPONSE         0x01000003U
#define J6P_CBC_COMPLETE        0x0100000CU
#define J6P_NV_WAIT_FOR_CBC     2U
#define J6P_MAC_CFG_SIZE        2108U
#define J6P_EXPECTED_VERSION    0x02010501U

// ---------------------------------------------------------------------------
// SDCC2 (MicroSD cold-plug, 2.95V High Speed) hardware constants
// Verified against j6primelte_rev06.dts, MemoryMapLib.c, sdhci-msm.c,
// gcc-msm8916.c, and pinctrl-msm8916/msm8937.
// ---------------------------------------------------------------------------
#define J6P_SPMI_CORE_BASE              0x0200F000U
#define J6P_SPMI_CHNL_TABLE(i)          (J6P_SPMI_CORE_BASE + 0x800U + 4U * (i))
#define J6P_SPMI_OBSRVR_BASE            0x02C00000U
#define J6P_SPMI_V2_CHNL_STRIDE         0x8000U
#define J6P_SPMI_REG_CMD                0x00U
#define J6P_SPMI_REG_STATUS             0x08U
#define J6P_SPMI_REG_RDATA0             0x18U
#define J6P_SPMI_CMD_EXT_READL          0x01U
#define J6P_PM8917_L11_PPID             0x14AU // pm8917_l11 (vdd 2.95V)
#define J6P_PM8917_L12_PPID             0x14BU // pm8917_l12 (vdd-io 2.95V)

#define J6P_TLMM_GPIO_CFG(n)            (J6P_TLMM_BASE + 0x1000U * (n))
#define J6P_TLMM_GPIO_IN_OUT(n)         (J6P_TLMM_BASE + 0x1000U * (n) + 0x04U)
#define J6P_SDCC2_CD_GPIO               67U    // 0x43, active-low
#define J6P_TLMM_SDC2_HDRV_PULL_CTL     (J6P_TLMM_BASE + 0x00109000U)
#define J6P_TLMM_SDC2_HDRV_PULL_VAL     0x00001F5BU // clk:12mA/NP, cmd:8mA/PU, data:8mA/PU

#define J6P_GCC_BASE                    0x01800000U
#define J6P_GCC_SDCC2_APPS_CMD_RCGR     (J6P_GCC_BASE + 0x43004U)
#define J6P_GCC_SDCC2_APPS_CFG_RCGR     (J6P_GCC_BASE + 0x43008U)
#define J6P_GCC_SDCC2_APPS_M            (J6P_GCC_BASE + 0x4300CU)
#define J6P_GCC_SDCC2_APPS_N            (J6P_GCC_BASE + 0x43010U)
#define J6P_GCC_SDCC2_APPS_D            (J6P_GCC_BASE + 0x43014U)
#define J6P_GCC_SDCC2_APPS_CBCR         (J6P_GCC_BASE + 0x43018U)
#define J6P_GCC_SDCC2_AHB_CBCR          (J6P_GCC_BASE + 0x4301CU)

#define J6P_SDCC2_CORE_BASE             0x07864000U
#define J6P_SDCC2_HC_BASE               0x07864900U
#define J6P_MCI_POWER                   0x000U
#define J6P_MCI_POWER_SW_RST            BIT7
#define J6P_MCI_HC_MODE                 0x078U
#define J6P_MCI_HC_MODE_EN              BIT0
#define J6P_MCI_HC_FF_CLK_SW_RST_DIS    BIT13
#define J6P_CORE_PWRCTL_STATUS          0x0DCU
#define J6P_CORE_PWRCTL_CLEAR           0x0E4U
#define J6P_CORE_PWRCTL_CTL             0x0E8U
#define J6P_CORE_PWRCTL_BUS_OFF         BIT0
#define J6P_CORE_PWRCTL_BUS_ON          BIT1
#define J6P_CORE_PWRCTL_IO_LOW          BIT2
#define J6P_CORE_PWRCTL_IO_HIGH         BIT3
#define J6P_CORE_PWRCTL_BUS_SUCCESS     BIT0
#define J6P_CORE_PWRCTL_IO_SUCCESS      BIT2

#define J6P_SDHCI_PRESENT_STATE         0x024U
#define J6P_SDHCI_POWER_CONTROL         0x029U
#define J6P_SDHCI_TIMEOUT_CONTROL       0x02EU
#define J6P_SDHCI_SOFTWARE_RESET        0x02FU
#define J6P_SDHCI_INT_STATUS_EN         0x034U
#define J6P_SDHCI_ERR_INT_STATUS_EN     0x036U
#define J6P_SDHCI_INT_SIGNAL_EN         0x038U
#define J6P_SDHCI_HOST_CONTROL2         0x03EU
#define J6P_SDHCI_CAPABILITIES          0x040U
#define J6P_SDHCI_CAPABILITIES_1        0x044U
#define J6P_SDHCI_VENDOR_SPEC           0x10CU
#define J6P_SDHCI_VENDOR_SPEC_CAPS0     0x11CU
#define J6P_SDHCI_VENDOR_SPEC_CAPS1     0x120U
#define J6P_CORE_VENDOR_SPEC_POR_VAL    0x00000A9CU
#define J6P_VENDOR_IO_PAD_SW_EN         BIT15
#define J6P_VENDOR_IO_PAD_SW_1P8V       BIT16
#define J6P_CORE_8_BIT_SUPPORT          BIT18
#define J6P_CORE_3_0V_SUPPORT           BIT25
#define J6P_CORE_1_8V_SUPPORT           BIT26
#define J6P_SDHCI_CAP0_SLOT_TYPE_MASK   (BIT30 | BIT31)
#define J6P_SDHCI_CAP0_SLOT_EMBEDDED    BIT30
#define J6P_SDHCI_CAP0_BASE_CLK_MASK    0x0000FF00U
#define J6P_SDHCI_CAP0_BASE_CLK_50MHZ   (50U << 8)
#define J6P_SDHCI_CAP1_SDR50            BIT0
#define J6P_SDHCI_CAP1_SDR104           BIT1
#define J6P_SDHCI_CAP1_DDR50            BIT2
#define J6P_SDHCI_HC2_1P8V_SIG_EN       BIT3
#define J6P_SDHCI_SW_RST_ALL            BIT0

// ---------------------------------------------------------------------------
// USB0 (ChipIdea EHCI @ 0x078DB000) & S2MU005 (0x3D, GPIO 18/19) constants
// ---------------------------------------------------------------------------
#define J6P_PM8917_L2_PPID              0x141U // hsusb_vdd_dig 1.2V
#define J6P_PM8917_L7_PPID              0x146U // HSUSB_1p8 1.8V
#define J6P_PM8917_L13_PPID             0x14CU // HSUSB_3p3 3.075V

#define J6P_GCC_USB_HS_BCR              (J6P_GCC_BASE + 0x41000U)
#define J6P_GCC_USB_HS_SYSTEM_CBCR      (J6P_GCC_BASE + 0x41004U)
#define J6P_GCC_USB_HS_AHB_CBCR         (J6P_GCC_BASE + 0x41008U)
#define J6P_GCC_USB_HS_SYSTEM_CMD_RCGR  (J6P_GCC_BASE + 0x41010U)
#define J6P_GCC_USB_HS_SYSTEM_CFG_RCGR  (J6P_GCC_BASE + 0x41014U)
#define J6P_GCC_USB2A_PHY_SLEEP_CBCR    (J6P_GCC_BASE + 0x4102CU)
#define J6P_GCC_USB_HS_PHY_CFG_AHB_CBCR (J6P_GCC_BASE + 0x41030U)
#define J6P_GCC_USB2_HS_PHY_ONLY_BCR    (J6P_GCC_BASE + 0x41034U)
#define J6P_GCC_QUSB2_PHY_BCR           (J6P_GCC_BASE + 0x4103CU)
#define J6P_USB_PHY_CSR_COMMON0         0x0006C078U // SIDDQ = BIT2

#define J6P_USB_BASE                    0x078DB000U
#define J6P_S2MU005_SDA_GPIO            18U
#define J6P_S2MU005_SCL_GPIO            19U
#define J6P_S2MU005_ADDR7               0x3DU

// Read-only Phase 4A probe: S2MU005-FG (0x3B, i2c@11) & LM3632A (0x11, i2c@22)
#define J6P_FG_SDA_GPIO                 0U
#define J6P_FG_SCL_GPIO                 1U
#define J6P_FG_ADDR7                    0x3BU
#define J6P_BL_SDA_GPIO                 20U
#define J6P_BL_SCL_GPIO                 21U
#define J6P_BL_ADDR7                    0x11U

// ---------------------------------------------------------------------------
// Data types
// ---------------------------------------------------------------------------
typedef struct {
  UINT32 Index;
  UINT32 Address;
  UINT32 FileSz;
  UINT32 MemSz;
} J6P_ELF_SEG;

typedef struct {
  UINT32      Base;
  UINT32      Size;
  UINT32      Entry;
  UINT32      Count;
  J6P_ELF_SEG Seg[J6P_WCNSS_MAX_SEGS];
} J6P_ELF_PLAN;

typedef struct {
  UINTN   Send;
  UINTN   Recv;
  UINTN   Tx;
  UINTN   Rx;
  UINT32  FifoSize;
  BOOLEAN Packet;
  BOOLEAN Open;
  BOOLEAN Faulted;
  UINT32  ReqId;
} J6P_RPM_CTX;

typedef struct {
  UINT32  Magic;          // 0x454E4F44 ("DONE")
  UINT32  Version;        // 1
  BOOLEAN RpmReady;       // TRUE if Shared XO + S2/L5 are active
  BOOLEAN S4RailVoted;    // TRUE ONLY if RPM-SMD ACK'd smpa4 (2.05V, 470mA)
  UINT32  S4Status;       // EFI_STATUS truncated to UINT32
} J6P_WCNSS_DONE_INFO;

STATIC J6P_WCNSS_DONE_INFO mWcnssDoneInfo = {
  0x454E4F44U,
  1U,
  FALSE,
  FALSE,
  0U
};

typedef struct {
  UINT32  Local;
  UINT32  Remote;
  UINT32  Tx;
  UINT32  Rx;
  UINT32  FifoSize;
  BOOLEAN Owned;
} J6P_WCNSS_CHAN;

typedef struct {
  UINT32 SavedPins[5];
  UINT32 PinsChanged;
  UINT32 IrisId;
  UINT32 XoMhzX10;
} J6P_POWER_STATE;

// ---------------------------------------------------------------------------
// Module state
// ---------------------------------------------------------------------------
STATIC BOOLEAN     mWcnssAttempted = FALSE;
STATIC BOOLEAN     mSdcc2Done      = FALSE;
STATIC BOOLEAN     mUsbDone        = FALSE;
STATIC UINT32      mSmc64Bit       = 0U;
STATIC J6P_RPM_CTX mRpm;

// ---------------------------------------------------------------------------
// Safe helpers
// ---------------------------------------------------------------------------
STATIC
UINT32
ReadLe16 (
  IN CONST UINT8 *P
  )
{
  return (UINT32)P[0] | ((UINT32)P[1] << 8);
}

STATIC
UINT32
ReadLe32 (
  IN CONST UINT8 *P
  )
{
  return ReadLe16 (P) | (ReadLe16 (P + 2) << 16);
}

STATIC
BOOLEAN
RangeOk (
  IN UINT32 Offset,
  IN UINT32 Size,
  IN UINT32 Limit
  )
{
  return (Offset <= Limit) && (Size <= Limit - Offset);
}

STATIC
UINT32
SmemR32 (
  IN UINT32 Off
  )
{
  return MmioRead32 ((UINTN)J6P_SMEM_BASE + Off);
}

STATIC
UINT16
SmemR16 (
  IN UINT32 Off
  )
{
  return MmioRead16 ((UINTN)J6P_SMEM_BASE + Off);
}

STATIC
UINT8
SmemR8 (
  IN UINT32 Off
  )
{
  return MmioRead8 ((UINTN)J6P_SMEM_BASE + Off);
}

STATIC
VOID
SmemW32 (
  IN UINT32 Off,
  IN UINT32 Val
  )
{
  MmioWrite32 ((UINTN)J6P_SMEM_BASE + Off, Val);
}

STATIC
VOID
SmemW8 (
  IN UINT32 Off,
  IN UINT8  Val
  )
{
  MmioWrite8 ((UINTN)J6P_SMEM_BASE + Off, Val);
}

STATIC
UINT32
AdvWrap (
  IN UINT32 Pos,
  IN UINT32 Delta,
  IN UINT32 Cap
  )
{
  Pos += Delta;
  return (Pos >= Cap) ? (Pos - Cap) : Pos;
}

// ---------------------------------------------------------------------------
// ESP file helpers (strictly targets GPT EFI System Partition p50)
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
BOOLEAN
EspFileExists (
  IN EFI_FILE_PROTOCOL *Root,
  IN CONST CHAR16      *Path
  )
{
  EFI_FILE_PROTOCOL *File = NULL;
  EFI_STATUS         Status;

  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status) || File == NULL) {
    return FALSE;
  }
  File->Close (File);
  return TRUE;
}

STATIC
EFI_STATUS
ReadExactEspFileToBuffer (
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
    DEBUG ((
      EFI_D_WARN,
      "[J6P-WCNSS] Size mismatch on %s: got=%llu expected=%u\n",
      Path,
      FileSize,
      (UINT32)ExpectedSize
      ));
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
// Stage 1: ELF32 MDT parser (relocatable or fixed inside 0x8DA00000..0x8E0FFFFF)
// ---------------------------------------------------------------------------
STATIC
INTN
PlanWcnssElf (
  IN  CONST UINT8  *Mdt,
  IN  UINTN         MdtSize,
  OUT J6P_ELF_PLAN *Plan
  )
{
  UINT32 Entry;
  UINT32 PhOff;
  UINT32 PhNum;
  UINT32 MinPa  = 0xFFFFFFFFU;
  UINT32 MaxPa  = 0;
  UINT32 Mode   = 2;
  UINT32 Loaded = 0;
  UINT32 Base;
  BOOLEAN EntryOk = FALSE;

  ZeroMem (Plan, sizeof (*Plan));
  if (Mdt == NULL || MdtSize < 52 || MdtSize > J6P_WCNSS_MAX_MDT) {
    return -1;
  }
  if (ReadLe32 (Mdt) != 0x464C457FU || Mdt[4] != 1 || Mdt[5] != 1 || Mdt[6] != 1 ||
      ReadLe16 (Mdt + 40) != 52 || ReadLe16 (Mdt + 42) != 32)
  {
    return -2;
  }

  Entry = ReadLe32 (Mdt + 24);
  PhOff = ReadLe32 (Mdt + 28);
  PhNum = ReadLe16 (Mdt + 44);
  if (PhNum == 0 || PhNum > J6P_WCNSS_MAX_SEGS || PhOff < 52 || PhOff > MdtSize ||
      (UINTN)PhNum * 32U > MdtSize - PhOff)
  {
    return -3;
  }

  for (UINT32 I = 0; I < PhNum; I++) {
    CONST UINT8 *H     = Mdt + PhOff + I * 32U;
    UINT32       PType = ReadLe32 (H);
    UINT32       PAddr = ReadLe32 (H + 12);
    UINT32       FileS = ReadLe32 (H + 16);
    UINT32       MemS  = ReadLe32 (H + 20);
    UINT32       Flags = ReadLe32 (H + 24);
    UINT32       Align = ReadLe32 (H + 28);
    UINT32       QType = (Flags >> 24) & 7U;
    UINT32       Reloc = (Flags >> 27) & 1U;

    if (PType != 1 || QType == 2 || (FileS == 0 && MemS == 0)) {
      continue;
    }
    if (MemS == 0 || FileS > MemS || MemS > 0xFFFFFFFFU - PAddr ||
        (Align != 0 && (Align & (Align - 1U)) != 0))
    {
      return -4;
    }
    if (Mode != 2 && Mode != Reloc) {
      return -5;
    }
    Mode = Reloc;
    if (PAddr < MinPa) {
      MinPa = PAddr;
    }
    if (PAddr + MemS > MaxPa) {
      MaxPa = PAddr + MemS;
    }
    if (Entry >= PAddr && Entry < PAddr + MemS) {
      EntryOk = TRUE;
    }

    Plan->Seg[Loaded].Index   = I;
    Plan->Seg[Loaded].Address = PAddr;
    Plan->Seg[Loaded].FileSz  = FileS;
    Plan->Seg[Loaded].MemSz   = MemS;
    Loaded++;
  }

  if (Loaded == 0 || !EntryOk || MaxPa <= MinPa || (MinPa & 4095U) != 0) {
    return -6;
  }

  Base = (Mode != 0) ? J6P_WCNSS_FW_BASE : MinPa;
  if (Base < J6P_WCNSS_FW_BASE || Base >= J6P_WCNSS_FW_BASE + J6P_WCNSS_FW_SIZE ||
      MaxPa - MinPa > J6P_WCNSS_FW_BASE + J6P_WCNSS_FW_SIZE - Base)
  {
    return -7;
  }

  Plan->Base  = Base;
  Plan->Size  = (MaxPa - MinPa + 4095U) & ~4095U;
  Plan->Entry = Base + Entry - MinPa;
  if (Plan->Size == 0 || Plan->Size > J6P_WCNSS_FW_BASE + J6P_WCNSS_FW_SIZE - Base) {
    return -8;
  }

  for (UINT32 I = 0; I < Loaded; I++) {
    J6P_ELF_SEG *S     = &Plan->Seg[I];
    UINT32       Align = ReadLe32 (Mdt + PhOff + S->Index * 32U + 28);
    UINT32       Dest  = Base + S->Address - MinPa;

    if (Align != 0 && (((Dest ^ S->Address) & (Align - 1U)) != 0)) {
      return -9;
    }
    S->Address = Dest;

    for (UINT32 J = 0; J < I; J++) {
      J6P_ELF_SEG *T = &Plan->Seg[J];
      if (Dest < T->Address + T->MemSz && T->Address < Dest + S->MemSz) {
        return -10;
      }
    }
  }

  Plan->Count = Loaded;
  return 0;
}

// ---------------------------------------------------------------------------
// Shared SMEM partition / item discovery (supports TOC & legacy global heap)
// ---------------------------------------------------------------------------
STATIC
BOOLEAN
HostsMatch (
  IN UINT32  Off,
  IN UINT16  PeerPid
  )
{
  UINT16 A0 = SmemR16 (Off);
  UINT16 A1 = SmemR16 (Off + 2);
  return (A0 == 0 && A1 == PeerPid) || (A0 == PeerPid && A1 == 0);
}

STATIC
EFI_STATUS
FindSmemPartition (
  IN  UINT16  PeerPid,
  OUT UINT32 *OutOff,
  OUT UINT32 *OutSize
  )
{
  UINT32 TocOff = J6P_SMEM_SIZE - 4096U;
  UINT32 N;

  *OutOff  = 0;
  *OutSize = 0;

  if (SmemR32 (TocOff) != 0x434F5424U) { // "$TOC"
    return EFI_SUCCESS;                  // legacy global heap
  }
  if (SmemR32 (TocOff + 4) != 1U) {
    return EFI_UNSUPPORTED;
  }

  N = SmemR32 (TocOff + 8);
  if (N > (4096U - 32U) / 48U) {
    return EFI_COMPROMISED_DATA;
  }

  for (UINT32 I = 0; I < N; I++) {
    UINT32 E = TocOff + 32U + I * 48U;
    UINT32 POff;
    UINT32 PSize;

    if (!HostsMatch (E + 12U, PeerPid)) {
      continue;
    }
    POff  = SmemR32 (E);
    PSize = SmemR32 (E + 4U);
    if (*OutSize != 0 || POff < 0x2000U || (POff & 7U) != 0 ||
        !RangeOk (POff, PSize, TocOff) || PSize < 32U)
    {
      return EFI_COMPROMISED_DATA;
    }
    if (SmemR32 (POff) != 0x54525024U || !HostsMatch (POff + 4U, PeerPid) ||
        SmemR32 (POff + 8U) != PSize)
    {
      return EFI_COMPROMISED_DATA;
    }
    *OutOff  = POff;
    *OutSize = PSize;
  }

  return EFI_SUCCESS;
}

STATIC
BOOLEAN
LookupSmemItem (
  IN  UINT32  PartOff,
  IN  UINT32  PartSize,
  IN  UINT32  Id,
  IN  BOOLEAN AllowAux,
  OUT UINTN  *OutAddr,
  OUT UINT32 *OutOff,
  OUT UINT32 *OutSize
  )
{
  *OutAddr = 0;
  *OutOff  = 0;
  *OutSize = 0;

  if (PartSize != 0) {
    UINT32 FreeOff = SmemR32 (PartOff + 12U);
    if (FreeOff < 32U || FreeOff > PartSize) {
      return FALSE;
    }
    for (UINT32 A = 32U; A < FreeOff; ) {
      UINT32 E;
      UINT32 Len;
      UINT32 DPad;
      UINT32 Pad;

      if ((A & 3U) != 0 || !RangeOk (A, 16U, FreeOff)) {
        return FALSE;
      }
      E = PartOff + A;
      if (SmemR16 (E) != 0xA5A5U) {
        return FALSE;
      }
      Len  = SmemR32 (E + 4U);
      DPad = SmemR16 (E + 8U);
      Pad  = SmemR16 (E + 10U);
      if (Len == 0 || DPad > Len || !RangeOk (A + 16U, Pad, FreeOff) ||
          !RangeOk (A + 16U + Pad, Len, FreeOff))
      {
        return FALSE;
      }
      if (SmemR16 (E + 2U) == Id) {
        UINT32 PayLen = Len - DPad;
        if (PayLen == 0) {
          return FALSE;
        }
        *OutOff  = E + 16U + Pad;
        *OutAddr = (UINTN)J6P_SMEM_BASE + *OutOff;
        *OutSize = PayLen;
        return TRUE;
      }
      A += 16U + Pad + Len;
    }
    return FALSE;
  }

  // Legacy global heap (0xC0 == 1)
  if (Id >= 512U || SmemR32 (0xC0U) != 1U) {
    return FALSE;
  }
  {
    UINT32 E    = 0xD0U + Id * 16U;
    UINT32 Off;
    UINT32 Len;
    UINT32 Base;

    if (SmemR32 (E) != 1U) {
      return FALSE;
    }
    MemoryFence ();
    Off  = SmemR32 (E + 4U);
    Len  = SmemR32 (E + 8U);
    Base = SmemR32 (E + 12U) & ~3U;
    if (Base == 0 || Base == J6P_SMEM_BASE) {
      if (!RangeOk (Off, Len, J6P_SMEM_SIZE)) {
        return FALSE;
      }
      *OutOff  = Off;
      *OutAddr = (UINTN)J6P_SMEM_BASE + Off;
    } else if (AllowAux && Base == J6P_RPM_AUX_BASE) {
      if (!RangeOk (Off, Len, J6P_RPM_AUX_SIZE)) {
        return FALSE;
      }
      *OutOff  = Off;
      *OutAddr = (UINTN)J6P_RPM_AUX_BASE + Off;
    } else {
      return FALSE;
    }
    MemoryFence ();
    if (SmemR32 (E) != 1U || SmemR32 (E + 4U) != Off || SmemR32 (E + 8U) != Len) {
      return FALSE;
    }
    *OutSize = Len;
    return TRUE;
  }
}

STATIC
BOOLEAN
SmemNameEq (
  IN UINT32       Off,
  IN CONST CHAR8 *Name
  )
{
  for (UINTN I = 0; I < 20; I++) {
    UINT8 Expected = (UINT8)Name[I];
    if (SmemR8 (Off + (UINT32)I) != Expected) {
      return FALSE;
    }
    if (Expected == 0) {
      return TRUE;
    }
  }
  return FALSE;
}

STATIC
BOOLEAN
PhysNameEq (
  IN UINTN        Addr,
  IN CONST CHAR8 *Name
  )
{
  for (UINTN I = 0; I < 20; I++) {
    UINT8 Expected = (UINT8)Name[I];
    if (MmioRead8 (Addr + I) != Expected) {
      return FALSE;
    }
    if (Expected == 0) {
      return TRUE;
    }
  }
  return FALSE;
}

// ---------------------------------------------------------------------------
// Stage 2: RPM-SMD client (APPS<->RPM edge, peer PID 6, channel "rpm_requests")
// ---------------------------------------------------------------------------
STATIC
VOID
RpmRingBell (VOID)
{
  MemoryFence ();
  MmioWrite32 (J6P_APCS_IPC_DOORBELL, J6P_IPC_RPM_BIT);
  MemoryFence ();
}

STATIC
BOOLEAN
RpmIndicesOk (
  IN  UINTN   HalfAddr,
  OUT UINT32 *Head,
  OUT UINT32 *Tail
  )
{
  *Head = MmioRead32 (HalfAddr + RPM_SMD_HEAD);
  *Tail = MmioRead32 (HalfAddr + RPM_SMD_TAIL);
  MemoryFence ();
  return (*Head < mRpm.FifoSize && *Tail < mRpm.FifoSize && ((*Head | *Tail) & 3U) == 0);
}

STATIC
VOID
RpmSetState (
  IN UINT32 State
  )
{
  UINT32 Up = (State == 2U) ? 1U : 0U;
  MmioWrite32 (mRpm.Send + 4U, Up);
  MmioWrite32 (mRpm.Send + 8U, Up);
  MmioWrite32 (mRpm.Send + 12U, Up);
  MmioWrite32 (mRpm.Send, State);
  MmioWrite32 (mRpm.Send + 28U, 1U);
  RpmRingBell ();
}

STATIC
BOOLEAN
RpmFindInSpace (
  IN  UINT32  PartOff,
  IN  UINT32  PartSize,
  OUT BOOLEAN *OutError,
  OUT EFI_STATUS *OutStatus
  )
{
  STATIC CONST UINT32 Tables[2]  = { 13U, 266U };
  STATIC CONST UINT32 Headers[2] = { 14U, 138U };
  STATIC CONST UINT32 Fifos[2]   = { 338U, 202U };

  *OutError  = FALSE;
  *OutStatus = EFI_NOT_FOUND;

  for (UINTN T = 0; T < 2; T++) {
    UINTN  TAddr = 0;
    UINT32 TOff  = 0;
    UINT32 TSize = 0;

    if (!LookupSmemItem (PartOff, PartSize, Tables[T], TRUE, &TAddr, &TOff, &TSize)) {
      continue;
    }
    if ((TSize % 32U) != 0 || TSize > 64U * 32U) {
      *OutError  = TRUE;
      *OutStatus = EFI_COMPROMISED_DATA;
      return FALSE;
    }

    for (UINT32 I = 0; I < TSize / 32U; I++) {
      UINTN  EAddr = TAddr + I * 32U;
      UINT32 Cid;
      UINT32 Type;
      UINTN  HAddr = 0;
      UINTN  FAddr = 0;
      UINT32 HOff  = 0;
      UINT32 HSize = 0;
      UINT32 FOff  = 0;
      UINT32 FSize = 0;

      if (!PhysNameEq (EAddr, "rpm_requests") || MmioRead32 (EAddr + 28U) == 0) {
        continue;
      }
      Cid  = MmioRead32 (EAddr + 20U);
      Type = MmioRead32 (EAddr + 24U);
      if ((Type & 0xFFU) != 15U || Cid >= 64U) {
        continue;
      }
      if (((Type >> 8) & 15U) != 1U && ((Type >> 8) & 15U) != 2U) {
        *OutError  = TRUE;
        *OutStatus = EFI_UNSUPPORTED;
        return FALSE;
      }
      if (!LookupSmemItem (PartOff, PartSize, Headers[T] + Cid, TRUE, &HAddr, &HOff, &HSize) ||
          !LookupSmemItem (PartOff, PartSize, Fifos[T] + Cid, TRUE, &FAddr, &FOff, &FSize))
      {
        *OutError  = TRUE;
        *OutStatus = EFI_NOT_FOUND;
        return FALSE;
      }
      if (HSize != RPM_SMD_HALF * 2U || FSize < 256U || FSize > 0x20000U || (FSize % 32U) != 0) {
        *OutError  = TRUE;
        *OutStatus = EFI_COMPROMISED_DATA;
        return FALSE;
      }

      mRpm.Send     = HAddr;
      mRpm.Recv     = HAddr + RPM_SMD_HALF;
      mRpm.Tx       = FAddr;
      mRpm.Rx       = FAddr + FSize / 2U;
      mRpm.FifoSize = FSize / 2U;
      mRpm.Packet   = (((Type >> 8) & 15U) == 2U);
      *OutStatus    = EFI_SUCCESS;
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
VOID
RpmDumpDiag (
  IN UINT32 PartOff,
  IN UINT32 PartSize
  )
{
  STATIC CONST UINT32 Tables[2] = { 13U, 266U };
  UINT32 TocOff = J6P_SMEM_SIZE - 4096U;
  UINT32 TocMagic = SmemR32 (TocOff);
  UINT32 TocVer   = SmemR32 (TocOff + 4U);
  UINT32 TocCount = SmemR32 (TocOff + 8U);

  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] DIAG TOC @0x%08x: magic=0x%08x ver=%u count=%u (rpmPartOff=0x%x size=0x%x)\n",
    J6P_SMEM_BASE + TocOff,
    TocMagic,
    TocVer,
    TocCount,
    PartOff,
    PartSize
    ));

  if (TocMagic == 0x434F5424U && TocVer == 1U && TocCount <= 64U) {
    for (UINT32 I = 0; I < TocCount; I++) {
      UINT32 E = TocOff + 32U + I * 48U;
      DEBUG ((
        EFI_D_WARN,
        "[J6P-WCNSS] DIAG TOC[%u]: h0=%u h1=%u off=0x%x size=0x%x\n",
        I,
        SmemR16 (E + 12U),
        SmemR16 (E + 14U),
        SmemR32 (E),
        SmemR32 (E + 4U)
        ));
    }
  }

  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] DIAG legacy @0x%08x: init=%u | item13=(%u,0x%x,0x%x,0x%x) | item266=(%u,0x%x,0x%x,0x%x)\n",
    J6P_SMEM_BASE + 0xC0U,
    SmemR32 (0xC0U),
    SmemR32 (0xD0U + 13U * 16U),
    SmemR32 (0xD0U + 13U * 16U + 4U),
    SmemR32 (0xD0U + 13U * 16U + 8U),
    SmemR32 (0xD0U + 13U * 16U + 12U),
    SmemR32 (0xD0U + 266U * 16U),
    SmemR32 (0xD0U + 266U * 16U + 4U),
    SmemR32 (0xD0U + 266U * 16U + 8U),
    SmemR32 (0xD0U + 266U * 16U + 12U)
    ));

  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] DIAG RPM_MSG_RAM @0x%08x: %08x %08x %08x %08x\n",
    J6P_RPM_AUX_BASE,
    MmioRead32 (J6P_RPM_AUX_BASE + 0x0U),
    MmioRead32 (J6P_RPM_AUX_BASE + 0x4U),
    MmioRead32 (J6P_RPM_AUX_BASE + 0x8U),
    MmioRead32 (J6P_RPM_AUX_BASE + 0xCU)
    ));

  UINT32 Printed = 0;
  for (UINTN Pass = 0; Pass < ((PartSize != 0U) ? 2U : 1U) && Printed < 16U; Pass++) {
    UINT32 POff  = (Pass == 0U) ? PartOff : 0U;
    UINT32 PSize = (Pass == 0U) ? PartSize : 0U;
    for (UINTN T = 0; T < 2 && Printed < 16U; T++) {
      UINTN  TAddr = 0;
      UINT32 TOff  = 0;
      UINT32 TSize = 0;
      if (!LookupSmemItem (POff, PSize, Tables[T], TRUE, &TAddr, &TOff, &TSize)) {
        continue;
      }
      if ((TSize % 32U) != 0 || TSize > 64U * 32U) {
        continue;
      }
      for (UINT32 I = 0; I < TSize / 32U && Printed < 16U; I++) {
        UINTN EAddr = TAddr + I * 32U;
        CHAR8 NameBuf[21];
        UINT32 Ref = MmioRead32 (EAddr + 28U);
        if (Ref == 0U) {
          continue;
        }
        for (UINTN K = 0; K < 20; K++) {
          UINT8 C = MmioRead8 (EAddr + K);
          if (C == 0) {
            NameBuf[K] = '\0';
            break;
          }
          NameBuf[K] = (C >= 0x20 && C <= 0x7E) ? (CHAR8)C : '?';
        }
        NameBuf[20] = '\0';
        DEBUG ((
          EFI_D_WARN,
          "[J6P-WCNSS] DIAG ch(pOff=0x%x tbl=%u): '%a' cid=%u type=0x%x ref=%u\n",
          POff,
          Tables[T],
          NameBuf,
          MmioRead32 (EAddr + 20U),
          MmioRead32 (EAddr + 24U),
          Ref
          ));
        Printed++;
      }
    }
  }
}

STATIC
EFI_STATUS
RpmOpen (VOID)
{
  EFI_STATUS Status;
  EFI_STATUS FindStatus = EFI_NOT_FOUND;
  UINT32     PartOff    = 0;
  UINT32     PartSize   = 0;
  UINT32     FoundOff   = 0;
  BOOLEAN    Found      = FALSE;
  BOOLEAN    FindErr    = FALSE;
  UINT32     Local;
  UINT32     Remote;
  UINT32     SH;
  UINT32     ST;
  UINT32     RH;
  UINT32     RT;

  ZeroMem (&mRpm, sizeof (mRpm));
  mRpm.ReqId = 2U;

  Status = FindSmemPartition (6U, &PartOff, &PartSize);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] RPM SMEM partition error: %r\n", Status));
    return Status;
  }

  Found    = RpmFindInSpace (PartOff, PartSize, &FindErr, &FindStatus);
  FoundOff = PartOff;
  if (!Found && !FindErr && PartSize != 0U) {
    // Also check legacy global heap (aux-mem1 RPM_MSG_RAM) when TOC partition didn't contain rpm_requests
    Found    = RpmFindInSpace (0U, 0U, &FindErr, &FindStatus);
    FoundOff = 0U;
  }
  if (!Found) {
    RpmDumpDiag (PartOff, PartSize);
    return FindErr ? FindStatus : EFI_NOT_FOUND;
  }

  if (!RpmIndicesOk (mRpm.Send, &SH, &ST) || !RpmIndicesOk (mRpm.Recv, &RH, &RT)) {
    return EFI_COMPROMISED_DATA;
  }

  Local  = MmioRead32 (mRpm.Send);
  Remote = MmioRead32 (mRpm.Recv);
  for (UINTN I = 0; (Local == 5U || Local == 6U || Remote == 5U || Remote == 6U) && I < 10000U; I++) {
    MicroSecondDelay (100);
    Local  = MmioRead32 (mRpm.Send);
    Remote = MmioRead32 (mRpm.Recv);
  }
  if (Local > 4U || Remote > 4U) {
    return EFI_NOT_READY;
  }

  // Reclaim inherited ABOOT session cleanly via close/open handshake
  if (Local != 0U || Remote == 2U || Remote == 3U) {
    UINTN I;
    RpmSetState (0U);
    for (I = 0; I < 10000U; I++) {
      Remote = MmioRead32 (mRpm.Recv);
      if (Remote == 0U || Remote == 1U || Remote == 4U) {
        break;
      }
      MicroSecondDelay (100);
    }
    if (I == 10000U) {
      return EFI_TIMEOUT;
    }
  }

  MmioWrite32 (mRpm.Send + RPM_SMD_HEAD, 0U);
  MmioWrite32 (mRpm.Recv + RPM_SMD_TAIL, 0U);
  MmioWrite32 (mRpm.Send + 32U, 0U);
  RpmSetState (1U);

  {
    UINTN I;
    for (I = 0; I < 10000U; I++) {
      if (MmioRead32 (mRpm.Recv) == 2U) {
        break;
      }
      MicroSecondDelay (100);
    }
    if (I == 10000U) {
      return EFI_TIMEOUT;
    }
  }

  RpmSetState (2U);
  if (!RpmIndicesOk (mRpm.Send, &SH, &ST) || !RpmIndicesOk (mRpm.Recv, &RH, &RT) ||
      SH != ST || RH != RT)
  {
    return EFI_NOT_READY;
  }

  mRpm.Open = TRUE;
  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] RPM-SMD opened (partOff=0x%x send=0x%x tx=0x%x pkt=%u fifo=%u)\n",
    FoundOff,
    (UINT32)mRpm.Send,
    (UINT32)mRpm.Tx,
    mRpm.Packet ? 1U : 0U,
    mRpm.FifoSize
    ));
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
RpmVote (
  IN UINT32        Type,
  IN UINT32        Id,
  IN CONST UINT32 *Keys,
  IN CONST UINT32 *Values,
  IN UINTN         Count
  )
{
  UINT32     Msg[7 + 3 * 8];
  UINT32     ReqId;
  UINT32     Bytes;
  UINT32     Head;
  UINT32     Tail;
  UINT32     FreeBytes;
  UINT32     Prefix;
  BOOLEAN    RequestError = FALSE;
  EFI_STATUS Status       = EFI_TIMEOUT;

  if (!mRpm.Open || mRpm.Faulted || Count == 0 || Count > 8) {
    return EFI_NOT_READY;
  }
  if (MmioRead32 (mRpm.Send) != 2U || (MmioRead32 (mRpm.Recv) != 2U && MmioRead32 (mRpm.Recv) != 3U)) {
    return EFI_NOT_READY;
  }

  ReqId  = mRpm.ReqId++;
  Msg[0] = 0x00716572U; // "req\0"
  Msg[1] = 20U + (UINT32)Count * 12U;
  Msg[2] = ReqId;
  Msg[3] = 0U;          // ACTIVE_SET
  Msg[4] = Type;
  Msg[5] = Id;
  Msg[6] = (UINT32)Count * 12U;
  for (UINTN I = 0; I < Count; I++) {
    Msg[7 + 3 * I] = Keys[I];
    Msg[8 + 3 * I] = 4U;
    Msg[9 + 3 * I] = Values[I];
  }

  Bytes  = 28U + (UINT32)Count * 12U;
  Prefix = mRpm.Packet ? 20U : 0U;

  if (!RpmIndicesOk (mRpm.Send, &Head, &Tail)) {
    mRpm.Faulted = TRUE;
    return EFI_COMPROMISED_DATA;
  }
  FreeBytes = (Tail + mRpm.FifoSize - Head - 4U) % mRpm.FifoSize;
  if (FreeBytes < Bytes + Prefix) {
    return EFI_NOT_READY;
  }

  if (mRpm.Packet) {
    for (UINT32 I = 0; I < 5U; I++) {
      MmioWrite32 (mRpm.Tx + Head, (I == 0) ? Bytes : 0U);
      Head = (Head + 4U) % mRpm.FifoSize;
    }
  }
  for (UINT32 I = 0; I < Bytes / 4U; I++) {
    MmioWrite32 (mRpm.Tx + Head, Msg[I]);
    Head = (Head + 4U) % mRpm.FifoSize;
  }
  MemoryFence ();
  MmioWrite32 (mRpm.Send + RPM_SMD_HEAD, Head);
  MemoryFence ();
  MmioWrite32 (mRpm.Send + 20U, 1U);
  RpmRingBell ();

  for (UINTN I = 0; I < 10000U; I++) {
    UINT32 Avail;
    UINT32 RBytes;
    UINT32 ReqLen;
    UINT32 GotId;

    if (MmioRead32 (mRpm.Send) != 2U || (MmioRead32 (mRpm.Recv) != 2U && MmioRead32 (mRpm.Recv) != 3U)) {
      Status = EFI_NOT_READY;
      break;
    }
    if (!RpmIndicesOk (mRpm.Recv, &Head, &Tail)) {
      Status = EFI_COMPROMISED_DATA;
      break;
    }
    Avail = (Head + mRpm.FifoSize - Tail) % mRpm.FifoSize;
    if (Avail >= Prefix + 8U) {
      RBytes = mRpm.Packet
        ? MmioRead32 (mRpm.Rx + (Tail % mRpm.FifoSize))
        : MmioRead32 (mRpm.Rx + ((Tail + 4U) % mRpm.FifoSize)) + 8U;
      if (RBytes < 20U || RBytes > 256U || (RBytes & 3U) != 0 ||
          RBytes + Prefix > mRpm.FifoSize - 4U)
      {
        Status = EFI_COMPROMISED_DATA;
        break;
      }
      if (Avail >= RBytes + Prefix) {
        if (MmioRead32 (mRpm.Rx + ((Tail + Prefix) % mRpm.FifoSize)) != 0x00716572U ||
            MmioRead32 (mRpm.Rx + ((Tail + Prefix + 8U) % mRpm.FifoSize)) != 0x2367736DU ||
            MmioRead32 (mRpm.Rx + ((Tail + Prefix + 12U) % mRpm.FifoSize)) != 4U)
        {
          Status = EFI_COMPROMISED_DATA;
          break;
        }
        ReqLen = MmioRead32 (mRpm.Rx + ((Tail + Prefix + 4U) % mRpm.FifoSize));
        GotId  = MmioRead32 (mRpm.Rx + ((Tail + Prefix + 16U) % mRpm.FifoSize));
        if (ReqLen != RBytes - 8U || GotId != ReqId) {
          Status = EFI_COMPROMISED_DATA;
          break;
        }
        if (ReqLen != 12U) {
          RequestError = TRUE;
          Status       = EFI_DEVICE_ERROR;
        } else {
          Status = EFI_SUCCESS;
        }
        MemoryFence ();
        MmioWrite32 (mRpm.Recv + RPM_SMD_TAIL, (Tail + RBytes + Prefix) % mRpm.FifoSize);
        MemoryFence ();
        MmioWrite32 (mRpm.Recv + 24U, 1U);
        MmioWrite32 (mRpm.Recv + 20U, 0U);
        RpmRingBell ();
        break;
      }
    }
    MicroSecondDelay (100);
  }

  if (EFI_ERROR (Status) && !RequestError) {
    mRpm.Faulted = TRUE;
  }
  return Status;
}

// ---------------------------------------------------------------------------
// Stage 4: AArch64 TrustZone SCM helper (probes SMC64 vs SMC32)
// ---------------------------------------------------------------------------
STATIC
UINT32
ScmRawCall (
  IN  UINT32  FnId,
  IN  UINT32  ArgInfo,
  IN  UINT32  A,
  IN  UINT32  B,
  IN  UINT32  C,
  OUT UINT32 *OutSecure
  )
{
  ARM_SMC_ARGS Args;
  UINT32       Ret0 = 0xFFFFFFFFU;

  *OutSecure = 0xFFFFFFFFU;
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

    Ret0       = (UINT32)Args.Arg0;
    *OutSecure = (UINT32)Args.Arg1;
    if (Ret0 != J6P_SCM_BUSY) {
      return Ret0;
    }
    if (BusyTry < 29U) {
      MicroSecondDelay (10000);
    }
  }

  return Ret0;
}

STATIC
BOOLEAN
ScmIsAvailable (
  IN UINT32 BaseFn,
  IN UINT32 Smc64Bit
  )
{
  UINT32 QueryFn = J6P_SCM_QUERY_BASE | J6P_SCM_ATOMIC_BIT | Smc64Bit;
  UINT32 Secure  = 0;
  UINT32 Ret0    = ScmRawCall (QueryFn, 1U, BaseFn, 0U, 0U, &Secure);

  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] SCM probe(%a) queryFn=0x%08x target=0x%08x -> ret0=0x%08x sec=0x%08x\n",
    Smc64Bit ? "SMC64" : "SMC32",
    QueryFn,
    BaseFn,
    Ret0,
    Secure
    ));
  return (Ret0 == 0U && Secure == 1U);
}

STATIC
BOOLEAN
ScmPasCall (
  IN  UINT32  BaseFn,
  IN  UINT32  ArgInfo,
  IN  UINT32  A,
  IN  UINT32  B,
  IN  UINT32  C,
  IN  CONST CHAR8 *Label
  )
{
  UINT32 Fn     = BaseFn | mSmc64Bit;
  UINT32 Secure = 0;
  UINT32 Ret0   = ScmRawCall (Fn, ArgInfo, A, B, C, &Secure);

  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] SCM %a (fn=0x%08x info=0x%x a=0x%x b=0x%x c=0x%x) -> ret0=0x%08x sec=0x%08x\n",
    Label,
    Fn,
    ArgInfo,
    A,
    B,
    C,
    Ret0,
    Secure
    ));
  return (Ret0 == 0U && Secure == 0U);
}

// ---------------------------------------------------------------------------
// Stage 5: Pronto rails (J6+ Rev06 DTB), TLMM GPIOs 76..80, IRIS/XO auto-detect
// ---------------------------------------------------------------------------
STATIC
BOOLEAN
ProntoClearWait (
  IN UINT32 Mask
  )
{
  for (UINTN I = 0; I < 1000U; I++) {
    if ((MmioRead32 (J6P_PRONTO_PMU) & Mask) == 0U) {
      return TRUE;
    }
    MicroSecondDelay (10);
  }
  return FALSE;
}

STATIC
BOOLEAN
ProntoIrisReset (
  IN UINT32 Reg
  )
{
  MmioWrite32 (J6P_PRONTO_PMU, Reg | BIT7);
  if (!ProntoClearWait (BIT8)) {
    return FALSE;
  }
  MmioWrite32 (J6P_PRONTO_PMU, Reg & ~BIT7);
  return TRUE;
}

STATIC
BOOLEAN
ValidIrisId (
  IN UINT32 Iris
  )
{
  switch (Iris >> 16) {
    case 0x0200U:
    case 0x0300U:
    case 0x0400U:
    case 0x5111U:
    case 0x5112U:
    case 0x9101U:
    case 0x9110U:
      return TRUE;
    default:
      return FALSE;
  }
}

STATIC
EFI_STATUS
VoteRpmLevel (
  IN UINT32 Type,
  IN UINT32 Id,
  IN UINT32 Level
  )
{
  STATIC CONST UINT32 Keys[2] = { RPM_KEY_SWEN, RPM_KEY_VLVL };
  UINT32              Vals[2];

  Vals[0] = 1U;
  Vals[1] = Level;
  return RpmVote (Type, Id, Keys, Vals, 2);
}

STATIC
EFI_STATUS
VoteRpmLdo (
  IN UINT32 Id,
  IN UINT32 Uv,
  IN UINT32 Ma
  )
{
  STATIC CONST UINT32 Keys[3] = { RPM_KEY_SWEN, RPM_KEY_UV, RPM_KEY_MA };
  UINT32              Vals[3];

  Vals[0] = 1U;
  Vals[1] = Uv;
  Vals[2] = Ma;
  return RpmVote (RPM_TYPE_LDOA, Id, Keys, Vals, 3);
}

STATIC
EFI_STATUS
VoteRpmSmp (
  IN UINT32 Id,
  IN UINT32 Uv,
  IN UINT32 Ma
  )
{
  STATIC CONST UINT32 Keys[3] = { RPM_KEY_SWEN, RPM_KEY_UV, RPM_KEY_MA };
  UINT32              Vals[3];

  Vals[0] = 1U;
  Vals[1] = Uv;
  Vals[2] = Ma;
  return RpmVote (RPM_TYPE_SMPA, Id, Keys, Vals, 3);
}

STATIC
VOID
RestoreProntoPins (
  IN OUT J6P_POWER_STATE *Ps
  )
{
  while (Ps->PinsChanged > 0U) {
    UINT32 J = --Ps->PinsChanged;
    MmioWrite32 (J6P_TLMM_BASE + (76U + J) * 0x1000U, Ps->SavedPins[J]);
  }
}

STATIC
EFI_STATUS
ProntoPowerOn (
  OUT J6P_POWER_STATE *Ps
  )
{
  EFI_STATUS Status;
  UINT32     Reg;
  UINT32     Iris = 0;
  UINT32     Mode;
  UINT32     Try;

  ZeroMem (Ps, sizeof (*Ps));

  // J6+ Rev06 DTB rails: ldoa3(mx), smpa2(cx), ldoa5(px/dig+eMMC), ldoa7(xo), ldoa19(rfa), ldoa9(pa)
  Status = VoteRpmLevel (RPM_TYPE_LDOA, 3U, 384U);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] rail ldoa3 failed: %r\n", Status));
    return Status;
  }
  Status = VoteRpmLevel (RPM_TYPE_SMPA, 2U, 384U);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] rail smpa2 failed: %r\n", Status));
    return Status;
  }
  Status = VoteRpmLdo (5U, 1800000U, 335U);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] rail ldoa5 failed: %r\n", Status));
    return Status;
  }
  Status = VoteRpmLdo (7U, 1800000U, 28U);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] rail ldoa7 failed: %r\n", Status));
    return Status;
  }
  Status = VoteRpmLdo (19U, 1300000U, 100U);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] rail ldoa19 failed: %r\n", Status));
    return Status;
  }
  Status = VoteRpmLdo (9U, 3300000U, 515U);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] rail ldoa9 failed: %r\n", Status));
    return Status;
  }
  DEBUG ((EFI_D_WARN, "[J6P-WCNSS] All 6 RPM rails voted OK (L3/S2/L5/L7/L19/L9)\n"));
  mWcnssDoneInfo.RpmReady = TRUE;

  // Configure TLMM GPIOs 76..80 (Pronto 5-wire RF interface)
  for (UINT32 J = 0; J < 5U; J++) {
    UINTN Addr = J6P_TLMM_BASE + (76U + J) * 0x1000U;
    Ps->SavedPins[J] = MmioRead32 (Addr);
    MmioWrite32 (Addr, (Ps->SavedPins[J] & ~0x1FFU) | 0x87U);
    Ps->PinsChanged = J + 1U;
    if ((MmioRead32 (Addr) & 0x1FFU) != 0x87U) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] TLMM GPIO %u readback mismatch!\n", 76U + J));
      return EFI_DEVICE_ERROR;
    }
  }

  // Pronto PHY PMU / IRIS detection
  MmioWrite32 (J6P_PRONTO_SPARE, MmioRead32 (J6P_PRONTO_SPARE) | BIT25);
  MmioWrite32 (J6P_PRONTO_PMU, 0U);
  Reg = BIT5 | BIT4;
  MmioWrite32 (J6P_PRONTO_PMU, Reg);
  if ((MmioRead32 (J6P_PRONTO_PMU) & (BIT5 | BIT4)) != Reg) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] PRONTO PMU readback mismatch (0x%08x)\n", MmioRead32 (J6P_PRONTO_PMU)));
    return EFI_DEVICE_ERROR;
  }
  if (!ProntoIrisReset (Reg)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] IRIS reset timeout (pre-ID)\n"));
    return EFI_TIMEOUT;
  }

  MmioWrite32 (J6P_PRONTO_IRIS, (MmioRead32 (J6P_PRONTO_IRIS) & 0xFFFFU) | 4U);
  for (Try = 0; Try < 5U; Try++) {
    MmioWrite32 (J6P_PRONTO_PMU, Reg | BIT9);
    if (!ProntoClearWait (BIT10)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] IRIS ID latch timeout\n"));
      return EFI_TIMEOUT;
    }
    Iris = MmioRead32 (J6P_PRONTO_IRIS);
    MmioWrite32 (J6P_PRONTO_PMU, Reg);
    if (ValidIrisId (Iris)) {
      break;
    }
    if (!ProntoIrisReset (Reg)) {
      return EFI_TIMEOUT;
    }
  }

  Ps->IrisId = Iris;
  Mode       = (Try == 5U) ? 1U : (Iris >> 30);
  if (Mode > 2U) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Unsupported IRIS XO mode=%u (iris=0x%08x)\n", Mode, Iris));
    return EFI_UNSUPPORTED;
  }

  Ps->XoMhzX10 = (Mode == 0U) ? 480U : 192U;
  if (Mode == 0U) {
    Reg |= 6U;
  }

  MmioWrite32 (J6P_PRONTO_PMU, Reg);
  if (!ProntoIrisReset (Reg)) {
    return EFI_TIMEOUT;
  }
  MmioWrite32 (J6P_PRONTO_PMU, Reg | BIT3);
  if (!ProntoClearWait (BIT6)) {
    return EFI_TIMEOUT;
  }
  MmioWrite32 (J6P_PRONTO_PMU, Reg & ~(BIT5 | BIT3));

  if (Mode != 0U) {
    STATIC CONST UINT32 ClkKey = RPM_KEY_SWEN;
    STATIC CONST UINT32 ClkVal = 1U;
    Status = RpmVote (RPM_TYPE_CLKA, 5U, &ClkKey, &ClkVal, 1);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] RF clock clka5 vote failed: %r\n", Status));
      return Status;
    }
  }

  MicroSecondDelay (20000);
  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] IRIS_ID=0x%08x (tries=%u valid=%u) XO=%u.%u MHz\n",
    Ps->IrisId,
    Try + 1U,
    (Try < 5U) ? 1U : 0U,
    Ps->XoMhzX10 / 10U,
    Ps->XoMhzX10 % 10U
    ));
  return EFI_SUCCESS;
}

// ---------------------------------------------------------------------------
// Stage 7: WCNSS SMD byte-access channel ("WCNSS_CTRL", peer PID 4, IRQ bit 17)
// ---------------------------------------------------------------------------
STATIC
VOID
WcnssRingBell (VOID)
{
  MemoryFence ();
  MmioWrite32 (J6P_APCS_IPC_DOORBELL, J6P_IPC_WCNSS_BIT);
  MemoryFence ();
}

STATIC
BOOLEAN
WcnssSmdIndicesOk (
  IN  CONST J6P_WCNSS_CHAN *Ch,
  IN  UINT32                HalfOff,
  OUT UINT32               *Head,
  OUT UINT32               *Tail
  )
{
  *Head = SmemR32 (HalfOff + WCNSS_SMD_HEAD);
  *Tail = SmemR32 (HalfOff + WCNSS_SMD_TAIL);
  MemoryFence ();
  return (*Head < Ch->FifoSize && *Tail < Ch->FifoSize);
}

STATIC
VOID
WcnssSmdSetState (
  IN CONST J6P_WCNSS_CHAN *Ch,
  IN UINT32                State
  )
{
  UINT8 Up = (State == 2U) ? 1U : 0U;
  SmemW8 (Ch->Local + 4U, Up);
  SmemW8 (Ch->Local + 5U, Up);
  SmemW8 (Ch->Local + 6U, Up);
  MemoryFence ();
  SmemW32 (Ch->Local, State);
  MemoryFence ();
  SmemW8 (Ch->Local + 10U, 1U);
  WcnssRingBell ();
}

STATIC
EFI_STATUS
WcnssSmdFind (
  IN  CONST CHAR8    *Name,
  OUT J6P_WCNSS_CHAN *Ch
  )
{
  STATIC CONST UINT32 Tables[2]  = { 13U, 266U };
  STATIC CONST UINT32 Headers[2] = { 14U, 138U };
  STATIC CONST UINT32 Fifos[2]   = { 338U, 202U };

  UINT32     PartOff  = 0;
  UINT32     PartSize = 0;
  EFI_STATUS Status;

  ZeroMem (Ch, sizeof (*Ch));
  Status = FindSmemPartition (4U, &PartOff, &PartSize);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (UINTN Pass = 0; Pass < ((PartSize != 0U) ? 2U : 1U); Pass++) {
    UINT32 POff  = (Pass == 0U) ? PartOff : 0U;
    UINT32 PSize = (Pass == 0U) ? PartSize : 0U;

    for (UINTN T = 0; T < 2; T++) {
      UINTN  TAddr = 0;
      UINT32 TOff  = 0;
      UINT32 TSize = 0;

      if (!LookupSmemItem (POff, PSize, Tables[T], FALSE, &TAddr, &TOff, &TSize)) {
        continue;
      }
      if ((TSize % 32U) != 0 || TSize > 64U * 32U) {
        return EFI_COMPROMISED_DATA;
      }
      for (UINT32 I = 0; I < TSize / 32U; I++) {
        UINT32 E     = TOff + I * 32U;
        UINT32 Cid;
        UINT32 Type;
        UINTN  HAddr = 0;
        UINTN  FAddr = 0;
        UINT32 HOff  = 0;
        UINT32 HSize = 0;
        UINT32 FOff  = 0;
        UINT32 FSize = 0;

        if (SmemR32 (E + 28U) == 0 || !SmemNameEq (E, Name)) {
          continue;
        }
        Cid  = SmemR32 (E + 20U);
        Type = SmemR32 (E + 24U);
        if ((Type & 0xFFU) != 6U) {
          continue;
        }
        if (Cid >= 64U || ((Type >> 8) & 15U) != 2U) {
          return EFI_UNSUPPORTED;
        }
        if (!LookupSmemItem (POff, PSize, Headers[T] + Cid, FALSE, &HAddr, &HOff, &HSize) ||
            !LookupSmemItem (POff, PSize, Fifos[T] + Cid, FALSE, &FAddr, &FOff, &FSize))
        {
          return EFI_NOT_READY;
        }
        if (HSize < 2U * WCNSS_SMD_HALF || FSize < 128U || FSize > 0x20000U || (FSize % 32U) != 0) {
          return EFI_COMPROMISED_DATA;
        }

        Ch->Local    = HOff;
        Ch->Remote   = HOff + WCNSS_SMD_HALF;
        Ch->Tx       = FOff;
        Ch->FifoSize = FSize / 2U;
        Ch->Rx       = FOff + Ch->FifoSize;
        return EFI_SUCCESS;
      }
    }
  }

  return EFI_NOT_FOUND;
}

STATIC
EFI_STATUS
WcnssSmdOpen (
  IN OUT J6P_WCNSS_CHAN *Ch
  )
{
  UINT32 Head;
  UINT32 Tail;
  UINT32 Remote;

  Remote = SmemR32 (Ch->Remote);
  if (SmemR32 (Ch->Local) != 0U || (Remote != 0U && Remote != 1U)) {
    return EFI_ACCESS_DENIED;
  }
  if (!WcnssSmdIndicesOk (Ch, Ch->Local, &Head, &Tail) ||
      !WcnssSmdIndicesOk (Ch, Ch->Remote, &Head, &Tail))
  {
    return EFI_COMPROMISED_DATA;
  }

  SmemW32 (Ch->Local + WCNSS_SMD_HEAD, 0U);
  SmemW32 (Ch->Remote + WCNSS_SMD_TAIL, 0U);
  SmemW8 (Ch->Local + 11U, 0U);
  Ch->Owned = TRUE;
  WcnssSmdSetState (Ch, 1U);

  for (UINTN I = 0; I < 2000U; I++) {
    Remote = SmemR32 (Ch->Remote);
    if (Remote == 2U) {
      if (!WcnssSmdIndicesOk (Ch, Ch->Local, &Head, &Tail) || Head != Tail) {
        return EFI_COMPROMISED_DATA;
      }
      WcnssSmdSetState (Ch, 2U);
      return EFI_SUCCESS;
    }
    if (Remote > 2U || SmemR32 (Ch->Local) != 1U) {
      return EFI_DEVICE_ERROR;
    }
    MicroSecondDelay (1000);
  }
  return EFI_TIMEOUT;
}

STATIC
VOID
WcnssSmdClose (
  IN OUT J6P_WCNSS_CHAN *Ch
  )
{
  if (Ch->Owned) {
    WcnssSmdSetState (Ch, 0U);
    Ch->Owned = FALSE;
  }
}

STATIC
EFI_STATUS
WcnssSmdSend (
  IN CONST J6P_WCNSS_CHAN *Ch,
  IN CONST UINT8          *Buf,
  IN UINT32                Len
  )
{
  UINT32 Head;
  UINT32 Tail;
  UINT32 FreeBytes;

  if (Len == 0 || Len > WCNSS_SMD_MAX_PKT || Ch->FifoSize < Len + WCNSS_SMD_PREFIX + WCNSS_SMD_RESERVE) {
    return EFI_INVALID_PARAMETER;
  }
  if (!Ch->Owned || SmemR32 (Ch->Local) != 2U || SmemR32 (Ch->Remote) != 2U) {
    return EFI_NOT_READY;
  }
  if (!WcnssSmdIndicesOk (Ch, Ch->Local, &Head, &Tail)) {
    return EFI_COMPROMISED_DATA;
  }
  FreeBytes = (Tail > Head) ? (Tail - Head) : (Ch->FifoSize - Head + Tail);
  if (FreeBytes < Len + WCNSS_SMD_PREFIX + WCNSS_SMD_RESERVE) {
    return EFI_NOT_READY;
  }

  for (UINT32 K = 0; K < WCNSS_SMD_PREFIX; K++) {
    UINT8 B = (K < 4U) ? (UINT8)(Len >> (K * 8U)) : 0U;
    SmemW8 (Ch->Tx + Head, B);
    Head = AdvWrap (Head, 1U, Ch->FifoSize);
  }
  for (UINT32 K = 0; K < Len; K++) {
    SmemW8 (Ch->Tx + Head, Buf[K]);
    Head = AdvWrap (Head, 1U, Ch->FifoSize);
  }
  MemoryFence ();
  SmemW32 (Ch->Local + WCNSS_SMD_HEAD, Head);
  MemoryFence ();
  SmemW8 (Ch->Local + 8U, 1U);
  WcnssRingBell ();
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
WcnssSmdRecv (
  IN  CONST J6P_WCNSS_CHAN *Ch,
  OUT UINT8                *Buf,
  IN  UINT32                Cap,
  OUT UINT32               *OutLen
  )
{
  UINT32 Head;
  UINT32 Tail;
  UINT32 Avail;
  UINT32 PktLen = 0;
  UINT32 Remote;

  *OutLen = 0;
  Remote  = SmemR32 (Ch->Remote);
  if (!Ch->Owned || SmemR32 (Ch->Local) != 2U || (Remote != 2U && Remote != 3U)) {
    return EFI_NOT_READY;
  }
  if (!WcnssSmdIndicesOk (Ch, Ch->Remote, &Head, &Tail)) {
    return EFI_COMPROMISED_DATA;
  }

  Avail = AdvWrap (Ch->FifoSize - Tail, Head, Ch->FifoSize);
  if (Avail < WCNSS_SMD_PREFIX) {
    return EFI_TIMEOUT;
  }
  for (UINT32 K = 0; K < 4U; K++) {
    PktLen |= ((UINT32)SmemR8 (Ch->Rx + AdvWrap (Tail, K, Ch->FifoSize))) << (K * 8U);
  }
  if (PktLen > WCNSS_SMD_MAX_PKT || PktLen > Cap ||
      PktLen + WCNSS_SMD_PREFIX + WCNSS_SMD_RESERVE > Ch->FifoSize)
  {
    return EFI_COMPROMISED_DATA;
  }
  if (Avail < PktLen + WCNSS_SMD_PREFIX) {
    return EFI_TIMEOUT;
  }

  Tail = AdvWrap (Tail, WCNSS_SMD_PREFIX, Ch->FifoSize);
  for (UINT32 K = 0; K < PktLen; K++) {
    Buf[K] = SmemR8 (Ch->Rx + AdvWrap (Tail, K, Ch->FifoSize));
  }
  MemoryFence ();
  SmemW32 (Ch->Remote + WCNSS_SMD_TAIL, AdvWrap (Tail, PktLen, Ch->FifoSize));
  MemoryFence ();
  SmemW8 (Ch->Local + 9U, 1U);
  WcnssRingBell ();
  *OutLen = PktLen;
  return (PktLen > 0U) ? EFI_SUCCESS : EFI_TIMEOUT;
}

STATIC
EFI_STATUS
WcnssQueryVersion (
  IN  CONST J6P_WCNSS_CHAN *Ch,
  OUT UINT32               *OutVersion
  )
{
  STATIC CONST UINT8 Req[8] = { 0x00, 0x00, 0x00, 0x01, 0x08, 0x00, 0x00, 0x00 }; // WCNSS_VERSION_REQ
  UINT8              Rsp[64];
  UINT32             Len    = 0;
  EFI_STATUS         Status = EFI_TIMEOUT;

  *OutVersion = 0;
  for (UINTN I = 0; I < 2000U; I++) {
    Status = WcnssSmdSend (Ch, Req, sizeof (Req));
    if (Status != EFI_NOT_READY) {
      break;
    }
    MicroSecondDelay (1000);
  }
  if (EFI_ERROR (Status)) {
    return Status;
  }

  for (UINTN I = 0; I < 2000U; I++) {
    Status = WcnssSmdRecv (Ch, Rsp, sizeof (Rsp), &Len);
    if (Status == EFI_TIMEOUT) {
      MicroSecondDelay (1000);
      continue;
    }
    if (EFI_ERROR (Status)) {
      return Status;
    }
    if (Len < 8U || ReadLe32 (Rsp + 4U) != Len) {
      return EFI_COMPROMISED_DATA;
    }
    if (ReadLe32 (Rsp) != 0x01000001U) {
      continue;
    }
    if (Len != 12U) {
      return EFI_COMPROMISED_DATA;
    }
    *OutVersion = ReadLe32 (Rsp + 8U);
    return EFI_SUCCESS;
  }

  return EFI_TIMEOUT;
}

STATIC
VOID
ClearHandoffReport (VOID)
{
  volatile UINT32 *Report = (volatile UINT32 *)(UINTN)J6P_WCNSS_REPORT_ADDR;
  ZeroMem ((VOID *)Report, J6P_WCNSS_REPORT_BYTES);
  WriteBackInvalidateDataCacheRange ((VOID *)Report, J6P_WCNSS_REPORT_BYTES);
  MemoryFence ();
}

STATIC
EFI_STATUS
WcnssSendStockNv (
  IN  CONST J6P_WCNSS_CHAN *CtrlChan,
  IN  CONST UINT8          *Nv,
  IN  UINT8                *Packet,
  OUT J6P_WCNSS_CHAN       *WlanChan
  )
{
  UINT32     Offset       = 4U;
  UINT32     Fragment     = 0U;
  BOOLEAN    Acknowledged = FALSE;
  BOOLEAN    CbcDone      = FALSE;
  EFI_STATUS Status;

  ZeroMem (WlanChan, sizeof (*WlanChan));

  while (Offset < J6P_STOCK_NV_SIZE) {
    UINT32 Bytes = J6P_STOCK_NV_SIZE - Offset;
    UINT32 Header[4];
    if (Bytes > J6P_NV_FRAGMENT_SIZE) {
      Bytes = J6P_NV_FRAGMENT_SIZE;
    }
    Header[0] = J6P_NV_REQUEST;
    Header[1] = sizeof (Header) + Bytes;
    Header[2] = Fragment;
    if (Offset + Bytes == J6P_STOCK_NV_SIZE) {
      Header[2] |= BIT16;
    }
    Header[3] = Bytes;
    CopyMem (Packet, Header, sizeof (Header));
    CopyMem (Packet + sizeof (Header), Nv + Offset, Bytes);

    Status = EFI_TIMEOUT;
    for (UINTN Try = 0; Try < 2000U; Try++) {
      Status = WcnssSmdSend (CtrlChan, Packet, Header[1]);
      if (Status != EFI_NOT_READY) {
        break;
      }
      MicroSecondDelay (1000);
    }
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] NV frag %u send failed: %r\n", Fragment, Status));
      return Status;
    }
    Offset += Bytes;
    Fragment++;
  }
  DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Sent %u NV fragments (%u B payload)\n", Fragment, J6P_STOCK_NV_SIZE - 4U));

  for (UINTN Try = 0; Try < 8000U; Try++) {
    UINT32 Len = 0;
    Status = WcnssSmdRecv (CtrlChan, Packet, J6P_NV_FRAGMENT_SIZE + 16U, &Len);
    if (Status == EFI_TIMEOUT) {
      MicroSecondDelay (1000);
      continue;
    }
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] NV reply recv failed: %r\n", Status));
      return Status;
    }
    if (Len < 8U || ReadLe32 (Packet + 4U) != Len) {
      return EFI_COMPROMISED_DATA;
    }
    switch (ReadLe32 (Packet)) {
      case J6P_NV_RESPONSE:
        if (Len != 9U) {
          return EFI_COMPROMISED_DATA;
        }
        DEBUG ((EFI_D_WARN, "[J6P-WCNSS] NV_RESPONSE status=%u\n", Packet[8]));
        if (Packet[8] != 1U && Packet[8] != J6P_NV_WAIT_FOR_CBC) {
          return EFI_DEVICE_ERROR;
        }
        Acknowledged = TRUE;
        if (Packet[8] == 1U) {
          CbcDone = TRUE;
        }
        break;
      case J6P_CBC_COMPLETE:
        if (Len != 8U) {
          return EFI_COMPROMISED_DATA;
        }
        DEBUG ((EFI_D_WARN, "[J6P-WCNSS] CBC_COMPLETE received OK\n"));
        CbcDone = TRUE;
        break;
      default:
        break;
    }

    if (Acknowledged && CbcDone) {
      for (UINTN W = 0; W < 5000U; W++) {
        Status = WcnssSmdFind ("WLAN_CTRL", WlanChan);
        if (Status == EFI_SUCCESS) {
          DEBUG ((
            EFI_D_WARN,
            "[J6P-WCNSS] WLAN_CTRL found (local=0x%x remote=0x%x tx=0x%x rx=0x%x fifo=%u)\n",
            WlanChan->Local,
            WlanChan->Remote,
            WlanChan->Tx,
            WlanChan->Rx,
            WlanChan->FifoSize
            ));
          return EFI_SUCCESS;
        }
        if (Status != EFI_NOT_FOUND && Status != EFI_NOT_READY) {
          return Status;
        }
        MicroSecondDelay (1000);
      }
      return EFI_TIMEOUT;
    }
  }

  return EFI_TIMEOUT;
}

// ---------------------------------------------------------------------------
// Main non-fatal Chặng B1 / Chặng B2 (Rev-7 Live Handoff) orchestrator
// ---------------------------------------------------------------------------
STATIC
VOID
RunWcnssHandoff (
  IN EFI_FILE_PROTOCOL *EspRoot
  )
{
  EFI_FILE_PROTOCOL   *MdtFile      = NULL;
  UINT64               MdtSize64    = 0;
  UINTN                MdtSize      = 0;
  UINTN                MetaPages    = 0;
  EFI_PHYSICAL_ADDRESS MetaPhys     = 0xFFFFFFFFULL;
  J6P_ELF_PLAN         Plan;
  J6P_POWER_STATE      Ps;
  J6P_WCNSS_CHAN       WcnssChan;
  J6P_WCNSS_CHAN       WlanChan;
  UINT8               *NvBuf        = NULL;
  UINT8               *MacCfgBuf    = NULL;
  UINT8               *PktBuf       = NULL;
  UINT32               SavedClkVote = 0;
  BOOLEAN              ClkChanged   = FALSE;
  BOOLEAN              NeedPasStop  = FALSE;
  BOOLEAN              LiveHandoff  = FALSE;
  BOOLEAN              StoppedOk    = TRUE;
  BOOLEAN              Success      = FALSE;
  UINT32               Version      = 0;
  EFI_STATUS           Status;

  ZeroMem (&Ps, sizeof (Ps));
  ZeroMem (&WcnssChan, sizeof (WcnssChan));
  ZeroMem (&WlanChan, sizeof (WlanChan));

  // Always clear report page first so ACPI _STA returns 0 on non-live / failed boots
  ClearHandoffReport ();

  DEBUG ((EFI_D_WARN, "\n[J6P-WCNSS] === WCNSS Pronto PIL Handoff start ===\n"));

  // Stage 1: Load & parse stock J6+ wcnss.mdt strictly from ESP (p50)
  Status = EspRoot->Open (EspRoot, &MdtFile, J6P_WCNSS_MDT_PATH, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status) || MdtFile == NULL) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] %s not found on ESP - skipping B1 (%r)\n", J6P_WCNSS_MDT_PATH, Status));
    return;
  }

  Status = GetOpenFileSize (MdtFile, &MdtSize64);
  if (EFI_ERROR (Status) || MdtSize64 < 52 || MdtSize64 > J6P_WCNSS_MAX_MDT) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Invalid wcnss.mdt size=%llu (%r)\n", MdtSize64, Status));
    MdtFile->Close (MdtFile);
    return;
  }

  MdtSize   = (UINTN)MdtSize64;
  MetaPages = EFI_SIZE_TO_PAGES (MdtSize);
  Status    = gBS->AllocatePages (AllocateMaxAddress, EfiReservedMemoryType, MetaPages, &MetaPhys);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] AllocatePages(mdt) failed: %r\n", Status));
    MdtFile->Close (MdtFile);
    MetaPages = 0;
    return;
  }

  ZeroMem ((VOID *)(UINTN)MetaPhys, EFI_PAGES_TO_SIZE (MetaPages));
  {
    UINTN ReadLen = MdtSize;
    Status = MdtFile->Read (MdtFile, &ReadLen, (VOID *)(UINTN)MetaPhys);
    MdtFile->Close (MdtFile);
    if (EFI_ERROR (Status) || ReadLen != MdtSize) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Read wcnss.mdt failed: %r (read=%u/%u)\n", Status, (UINT32)ReadLen, (UINT32)MdtSize));
      goto Cleanup;
    }
  }

  {
    INTN Rc = PlanWcnssElf ((CONST UINT8 *)(UINTN)MetaPhys, MdtSize, &Plan);
    if (Rc != 0) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] PlanWcnssElf rejected wcnss.mdt: rc=%d\n", (INT32)Rc));
      goto Cleanup;
    }
  }

  LiveHandoff = EspFileExists (EspRoot, J6P_WCNSS_LIVE_FLAG);
  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] MDT loaded (%u B @ 0x%08x) | Base=0x%08x Size=0x%06x Entry=0x%08x Segs=%u LiveFlag=%u\n",
    (UINT32)MdtSize,
    (UINT32)MetaPhys,
    Plan.Base,
    Plan.Size,
    Plan.Entry,
    Plan.Count,
    LiveHandoff ? 1U : 0U
    ));

  // Stage 2: Open RPM-SMD channel & vote shared XO
  Status = RpmOpen ();
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] RpmOpen failed: %r\n", Status));
    goto Cleanup;
  }
  {
    STATIC CONST UINT32 XoKey = RPM_KEY_ENAB;
    STATIC CONST UINT32 XoVal = 1U;
    Status = RpmVote (RPM_TYPE_CLK0, 0U, &XoKey, &XoVal, 1);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Shared XO vote failed: %r\n", Status));
      goto Cleanup;
    }
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Shared XO voted OK\n"));
  }

  // Stage 3: Enable GCC Crypto clocks for TrustZone RSA/SHA verification
  {
    UINT32 Cfg  = MmioRead32 (J6P_GCC_CRYPTO_CFG);
    UINT32 Cbcr = MmioRead32 (J6P_GCC_CRYPTO_CBCR);
    UINT32 Axi  = MmioRead32 (J6P_GCC_CRYPTO_AXI);
    UINT32 Ahb  = MmioRead32 (J6P_GCC_CRYPTO_AHB);
    SavedClkVote = MmioRead32 (J6P_GCC_CLOCK_VOTE);

    DEBUG ((
      EFI_D_WARN,
      "[J6P-WCNSS] GCC crypto pre: CFG=0x%08x CBCR=0x%08x AXI=0x%08x AHB=0x%08x VOTE=0x%08x\n",
      Cfg,
      Cbcr,
      Axi,
      Ahb,
      SavedClkVote
      ));
    if ((Cfg & 0x371FU) != 0x109U) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WARN: unexpected CRYPTO_CFG=0x%08x (continuing)\n", Cfg));
    }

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
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Crypto clocks enable timeout (CBCR=0x%08x AXI=0x%08x AHB=0x%08x)\n", Cbcr, Axi, Ahb));
      goto Cleanup;
    }
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] GCC crypto clocks ON (%u polls)\n", (UINT32)Poll));
  }

  // Stage 4: Probe AArch64 TrustZone SCM convention (SMC64 vs SMC32)
  if (ScmIsAvailable (J6P_PAS_INIT_BASE, J6P_SCM_SMC64_BIT)) {
    mSmc64Bit = J6P_SCM_SMC64_BIT;
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Selected TZ SCM convention: SMC64 (bit 0x40000000)\n"));
  } else if (ScmIsAvailable (J6P_PAS_INIT_BASE, 0U)) {
    mSmc64Bit = 0U;
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Selected TZ SCM convention: SMC32 (bit 0x00000000)\n"));
  } else {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] PAS_INIT unavailable via both SMC64 and SMC32 - aborting B1 safely\n"));
    goto Cleanup;
  }

  if (!ScmIsAvailable (J6P_PAS_MEM_BASE, mSmc64Bit) ||
      !ScmIsAvailable (J6P_PAS_START_BASE, mSmc64Bit) ||
      !ScmIsAvailable (J6P_PAS_STOP_BASE, mSmc64Bit))
  {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] One or more PAS commands unavailable - aborting B1 safely\n"));
    goto Cleanup;
  }

  if (!ScmPasCall (J6P_PAS_STOP_BASE, 1U, J6P_WCNSS_PAS_ID, 0U, 0U, "PAS_STOP(pre)")) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Initial PAS_STOP(6) failed - continuing cautiously? No, aborting safely\n"));
    goto Cleanup;
  }

  // Stage 5: Power on Pronto rails, configure TLMM GPIO 76..80, detect IRIS/XO
  Status = ProntoPowerOn (&Ps);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] ProntoPowerOn failed: %r\n", Status));
    goto Cleanup;
  }

  // Stage 6: Cache flush MDT -> PAS_INIT -> PAS_MEM -> Load wcnss.bXX -> Cache flush -> PAS_START
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)MetaPhys, EFI_PAGES_TO_SIZE (MetaPages));
  MemoryFence ();

  NeedPasStop = TRUE;
  if (!ScmPasCall (J6P_PAS_INIT_BASE, 0x82U, J6P_WCNSS_PAS_ID, (UINT32)MetaPhys, 0U, "PAS_INIT")) {
    goto Cleanup;
  }
  if (!ScmPasCall (J6P_PAS_MEM_BASE, 3U, J6P_WCNSS_PAS_ID, Plan.Base, Plan.Size, "PAS_MEM")) {
    goto Cleanup;
  }

  ZeroMem ((VOID *)(UINTN)Plan.Base, Plan.Size);
  {
    UINT32 SegsLoaded  = 0;
    UINT32 TotalCopied = 0;
    for (UINT32 I = 0; I < Plan.Count; I++) {
      J6P_ELF_SEG *S = &Plan.Seg[I];
      CHAR16       SegPath[64];

      if (S->FileSz == 0U) {
        continue;
      }
      UnicodeSPrint (SegPath, sizeof (SegPath), J6P_WCNSS_SEG_FMT, S->Index);
      Status = ReadExactEspFileToBuffer (EspRoot, SegPath, S->FileSz, (VOID *)(UINTN)S->Address);
      if (EFI_ERROR (Status)) {
        DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Load %s -> 0x%08x failed: %r\n", SegPath, S->Address, Status));
        goto Cleanup;
      }
      SegsLoaded++;
      TotalCopied += S->FileSz;
    }
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Loaded %u ELF segments (%u bytes) into 0x%08x\n", SegsLoaded, TotalCopied, Plan.Base));
  }

  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)Plan.Base, Plan.Size);
  MemoryFence ();

  if (!ScmPasCall (J6P_PAS_START_BASE, 1U, J6P_WCNSS_PAS_ID, 0U, 0U, "PAS_AUTH_AND_RESET")) {
    goto Cleanup;
  }
  DEBUG ((EFI_D_WARN, "[J6P-WCNSS] AUTH_AND_RESET OK! Polling SMEM for WCNSS_CTRL...\n"));

  // Stage 7: Discover & open SMD "WCNSS_CTRL" and query firmware version (5s timeout)
  for (UINTN I = 0; I < 5000U; I++) {
    Status = WcnssSmdFind ("WCNSS_CTRL", &WcnssChan);
    if (Status == EFI_SUCCESS) {
      break;
    }
    if (Status != EFI_NOT_FOUND && Status != EFI_NOT_READY) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WcnssSmdFind error: %r\n", Status));
      break;
    }
    MicroSecondDelay (1000);
  }
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WCNSS_CTRL not found within timeout: %r\n", Status));
    goto Cleanup;
  }
  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] WCNSS_CTRL found (local=0x%x remote=0x%x tx=0x%x rx=0x%x fifo=%u)\n",
    WcnssChan.Local,
    WcnssChan.Remote,
    WcnssChan.Tx,
    WcnssChan.Rx,
    WcnssChan.FifoSize
    ));

  Status = WcnssSmdOpen (&WcnssChan);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WcnssSmdOpen failed: %r\n", Status));
    goto Cleanup;
  }

  Status = WcnssQueryVersion (&WcnssChan, &Version);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WcnssQueryVersion failed: %r\n", Status));
    goto Cleanup;
  }

  Success = TRUE;
  DEBUG ((
    EFI_D_WARN,
    "[J6P-WCNSS] SUCCESS! WCNSS_CTRL version=0x%08x (major=%u minor=%u ver=%u rev=%u)\n",
    Version,
    (Version >> 24) & 0xFFU,
    (Version >> 16) & 0xFFU,
    (Version >> 8) & 0xFFU,
    Version & 0xFFU
    ));

  if (LiveHandoff) {
    volatile UINT32 *Report = (volatile UINT32 *)(UINTN)J6P_WCNSS_REPORT_ADDR;

    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] live_handoff.flag present: starting Rev-7 calibration & handoff\n"));
    if (Version != J6P_EXPECTED_VERSION) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Unexpected WCNSS version 0x%08x (expected 0x%08x)\n", Version, J6P_EXPECTED_VERSION));
      goto Cleanup;
    }

    NvBuf     = AllocatePool (J6P_STOCK_NV_SIZE);
    MacCfgBuf = AllocatePool (J6P_MAC_CFG_SIZE);
    PktBuf    = AllocatePool (J6P_NV_FRAGMENT_SIZE + 16U);
    if (NvBuf == NULL || MacCfgBuf == NULL || PktBuf == NULL) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Live handoff buffer alloc failed\n"));
      goto Cleanup;
    }

    Status = ReadExactEspFileToBuffer (EspRoot, J6P_WCNSS_NV_PATH, J6P_STOCK_NV_SIZE, NvBuf);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Load %s failed: %r\n", J6P_WCNSS_NV_PATH, Status));
      goto Cleanup;
    }
    Status = ReadExactEspFileToBuffer (EspRoot, J6P_WCNSS_MAC_CFG_PATH, J6P_MAC_CFG_SIZE, MacCfgBuf);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Load %s failed: %r\n", J6P_WCNSS_MAC_CFG_PATH, Status));
      goto Cleanup;
    }

    Status = WcnssSendStockNv (&WcnssChan, NvBuf, PktBuf, &WlanChan);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WcnssSendStockNv failed: %r\n", Status));
      goto Cleanup;
    }

    // Confirm WCNSS_CTRL FIFOs are clean/empty
    if (SmemR32 (WcnssChan.Local + WCNSS_SMD_TAIL) != SmemR32 (WcnssChan.Local + WCNSS_SMD_HEAD) ||
        SmemR32 (WcnssChan.Remote + WCNSS_SMD_TAIL) != SmemR32 (WcnssChan.Remote + WCNSS_SMD_HEAD))
    {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WCNSS_CTRL FIFO not empty before handoff\n"));
      goto Cleanup;
    }

    Status = WcnssSmdOpen (&WlanChan);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WcnssSmdOpen(WLAN_CTRL) failed: %r\n", Status));
      goto Cleanup;
    }

    if (SmemR32 (WlanChan.Local + WCNSS_SMD_TAIL) != SmemR32 (WlanChan.Local + WCNSS_SMD_HEAD) ||
        SmemR32 (WlanChan.Remote + WCNSS_SMD_TAIL) != SmemR32 (WlanChan.Remote + WCNSS_SMD_HEAD))
    {
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WLAN_CTRL FIFO not empty before handoff\n"));
      goto Cleanup;
    }

    // Publish Revision-7 report page (0xA9540000) for ACPI _STA and Windows NDIS driver
    ZeroMem ((VOID *)Report, J6P_WCNSS_REPORT_BYTES);
    Report[256] = WlanChan.Local;
    Report[257] = J6P_MAC_CFG_SIZE;
    CopyMem ((VOID *)(Report + 258), MacCfgBuf, J6P_MAC_CFG_SIZE);
    WriteBackInvalidateDataCacheRange ((VOID *)(Report + 256), (2U * sizeof (UINT32)) + J6P_MAC_CFG_SIZE);
    MemoryFence ();

    Report[1] = J6P_REPORT_REV;
    Report[2] = 1U;
    Report[3] = J6P_LIVE_STAGE;
    Report[4] = J6P_LIVE_VALUE;
    Report[5] = 0U;
    Report[6] = 0U;
    Report[7] = WcnssChan.Local;
    MemoryFence ();
    Report[0] = J6P_REPORT_MAGIC;
    WriteBackInvalidateDataCacheRange ((VOID *)Report, J6P_WCNSS_REPORT_BYTES);
    MemoryFence ();

    FreePool (NvBuf);
    FreePool (MacCfgBuf);
    FreePool (PktBuf);

    DEBUG ((
      EFI_D_WARN,
      "[J6P-WCNSS] LIVE HANDOFF REV-7 READY @0x%08x (ctrl=0x%x wlan=0x%x cfg=%u B)\n",
      J6P_WCNSS_REPORT_ADDR,
      WcnssChan.Local,
      WlanChan.Local,
      J6P_MAC_CFG_SIZE
      ));
    // Intentionally retain MetaPhys, 6 RPM rails, XO, GPIO 76..80, GCC crypto vote,
    // and open WCNSS_CTRL + WLAN_CTRL channels for Windows NDIS driver takeover.
    return;
  }

Cleanup:
  if (NvBuf != NULL) {
    FreePool (NvBuf);
  }
  if (MacCfgBuf != NULL) {
    FreePool (MacCfgBuf);
  }
  if (PktBuf != NULL) {
    FreePool (PktBuf);
  }
  if (LiveHandoff) {
    ClearHandoffReport ();
  }
  WcnssSmdClose (&WlanChan);
  WcnssSmdClose (&WcnssChan);
  if (NeedPasStop) {
    StoppedOk = ScmPasCall (J6P_PAS_STOP_BASE, 1U, J6P_WCNSS_PAS_ID, 0U, 0U, "PAS_STOP(cleanup)");
  }
  if (StoppedOk) {
    RestoreProntoPins (&Ps);
    if (MetaPages > 0U) {
      gBS->FreePages (MetaPhys, MetaPages);
      MetaPages = 0U;
    }
    if (ClkChanged) {
      MmioAnd32 (J6P_GCC_CLOCK_VOTE, ~(J6P_GCC_CRYPTO_MASK & ~SavedClkVote));
    }
  } else {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] WARN: PAS_STOP(cleanup) did not confirm stop; keeping metadata reserved\n"));
  }

  if (Success) {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] B1 verification complete; cleanly stopped WCNSS for Phase A Windows boot\n"));
  } else {
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] B1 non-fatal exit; continuing normal Phase A Windows boot\n"));
  }
}

STATIC
VOID
VoteAudioRailIfRequested (
  IN EFI_FILE_PROTOCOL *EspRoot
  )
{
  EFI_STATUS Status;

  if (!EspFileExists (EspRoot, J6P_ADSP_LIVE_FLAG)) {
    return;
  }

  if (!mRpm.Open) {
    Status = RpmOpen ();
    if (EFI_ERROR (Status)) {
      mWcnssDoneInfo.S4RailVoted = FALSE;
      mWcnssDoneInfo.S4Status    = (UINT32)Status;
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Audio rail smpa4 (2.05V) RpmOpen ERR: %r\n", Status));
      return;
    }
  }

  if (!mWcnssDoneInfo.RpmReady) {
    STATIC CONST UINT32 XoKey = RPM_KEY_ENAB;
    STATIC CONST UINT32 XoVal = 1U;

    Status = RpmVote (RPM_TYPE_CLK0, 0U, &XoKey, &XoVal, 1);
    if (!EFI_ERROR (Status)) {
      Status = VoteRpmLevel (RPM_TYPE_SMPA, 2U, 384U);
    }
    if (!EFI_ERROR (Status)) {
      Status = VoteRpmLdo (5U, 1800000U, 335U);
    }
    if (EFI_ERROR (Status)) {
      mWcnssDoneInfo.S4RailVoted = FALSE;
      mWcnssDoneInfo.S4Status    = (UINT32)Status;
      DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Audio rail prerequisites (XO/S2/L5) ERR: %r\n", Status));
      return;
    }
    mWcnssDoneInfo.RpmReady = TRUE;
  }

  Status = VoteRpmSmp (4U, 2050000U, 470U);
  if (!EFI_ERROR (Status)) {
    mWcnssDoneInfo.S4RailVoted = TRUE;
    mWcnssDoneInfo.S4Status    = 0U;
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Audio rail smpa4 (2.05V, 470mA) vote -> OK\n"));
  } else {
    mWcnssDoneInfo.S4RailVoted = FALSE;
    mWcnssDoneInfo.S4Status    = (UINT32)Status;
    DEBUG ((EFI_D_WARN, "[J6P-WCNSS] Audio rail smpa4 (2.05V, 470mA) vote -> ERR: %r\n", Status));
  }
}

STATIC
VOID
TryRunWcnssOnce (VOID)
{
  EFI_FILE_PROTOCOL *EspRoot = NULL;

  if (mWcnssAttempted) {
    return;
  }
  if (EFI_ERROR (OpenTargetEspRoot (&EspRoot)) || EspRoot == NULL) {
    return;
  }

  mWcnssAttempted = TRUE;
  RunWcnssHandoff (EspRoot);
  VoteAudioRailIfRequested (EspRoot);
  EspRoot->Close (EspRoot);
}

// ---------------------------------------------------------------------------
// SDCC2 (MicroSD) Cold-Plug Initialization (2.95V High Speed, non-fatal)
// ---------------------------------------------------------------------------
STATIC
BOOLEAN
Sdcc2SpmiObsRead (
  IN  UINT32  TargetPpid,
  IN  UINT8   RegOffset,
  OUT UINT8  *OutVal,
  OUT INT32  *OutCh OPTIONAL
  )
{
  INT32 LdoCh = -1;

  if (OutVal == NULL) {
    return FALSE;
  }
  *OutVal = 0;

  for (UINT32 Ch = 0; Ch < 256U; Ch++) {
    UINT32 Ppid = (MmioRead32 (J6P_SPMI_CHNL_TABLE (Ch)) >> 8) & 0xFFFU;
    if (Ppid == TargetPpid) {
      LdoCh = (INT32)Ch;
      break;
    }
  }
  if (OutCh != NULL) {
    *OutCh = LdoCh;
  }
  if (LdoCh < 0) {
    return FALSE;
  }

  UINTN ObsBase = J6P_SPMI_OBSRVR_BASE + J6P_SPMI_V2_CHNL_STRIDE * (UINT32)LdoCh;
  MmioWrite32 (ObsBase + 0x04U, 0U);
  MmioWrite32 (ObsBase + J6P_SPMI_REG_CMD, (J6P_SPMI_CMD_EXT_READL << 27) | ((UINT32)RegOffset << 4));

  for (UINTN I = 0; I < 1000U; I++) {
    UINT32 Sts = MmioRead32 (ObsBase + J6P_SPMI_REG_STATUS);
    if (Sts != 0U) {
      if (Sts != 1U) {
        return FALSE;
      }
      *OutVal = (UINT8)(MmioRead32 (ObsBase + J6P_SPMI_REG_RDATA0) & 0xFFU);
      return TRUE;
    }
    MicroSecondDelay (1);
  }
  return FALSE;
}

STATIC
UINT32
Sdcc2AckPwrIrq (
  IN UINTN CoreBase
  )
{
  for (UINTN Retry = 0; Retry < 1000U; Retry++) {
    UINT32 PwrSts = MmioRead32 (CoreBase + J6P_CORE_PWRCTL_STATUS);
    if (PwrSts != 0U) {
      MmioWrite32 (CoreBase + J6P_CORE_PWRCTL_CLEAR, PwrSts);
      UINT32 Ack = 0U;
      if (PwrSts & (J6P_CORE_PWRCTL_BUS_OFF | J6P_CORE_PWRCTL_BUS_ON)) {
        Ack |= J6P_CORE_PWRCTL_BUS_SUCCESS;
      }
      if (PwrSts & (J6P_CORE_PWRCTL_IO_LOW | J6P_CORE_PWRCTL_IO_HIGH)) {
        Ack |= J6P_CORE_PWRCTL_IO_SUCCESS;
      }
      if (Ack != 0U) {
        MmioWrite32 (CoreBase + J6P_CORE_PWRCTL_CTL, Ack);
      }
      return PwrSts;
    }
    MicroSecondDelay (10);
  }
  return 0U;
}

STATIC
VOID
J6pInitSdcc2ForWindows (VOID)
{
  EFI_STATUS Status;
  UINT32     CdCfg;
  UINT32     CdInOut;
  BOOLEAN    CardPresent;
  INT32      L11Ch = -1;
  INT32      L12Ch = -1;
  UINT8      L11En = 0, L11Sts = 0, L11V0 = 0, L11V1 = 0;
  UINT8      L12En = 0, L12Sts = 0, L12V0 = 0, L12V1 = 0;
  UINTN      I;
  BOOLEAN    AhbOk     = FALSE;
  BOOLEAN    RcgOk     = FALSE;
  BOOLEAN    AppsOk    = FALSE;
  BOOLEAN    CoreRstOk = FALSE;
  BOOLEAN    HcRstOk   = FALSE;
  UINT32     Caps0Pre, Caps1Pre;
  UINT32     NewCaps0, NewCaps1;
  UINT32     Caps0Post, Caps1Post;
  UINT32     PwrSts1, PwrSts2;

  if (mSdcc2Done) {
    return;
  }
  mSdcc2Done = TRUE;

  // 1. Read Card Detect GPIO 67 (0x43, active-low)
  CdCfg       = MmioRead32 (J6P_TLMM_GPIO_CFG (J6P_SDCC2_CD_GPIO));
  CdInOut     = MmioRead32 (J6P_TLMM_GPIO_IN_OUT (J6P_SDCC2_CD_GPIO));
  CardPresent = ((CdInOut & BIT0) == 0U);
  DEBUG ((EFI_D_WARN, "[SDCC2] CD=%u cfg=%x io=%x cp=%u\n",
    J6P_SDCC2_CD_GPIO, CdCfg, CdInOut, CardPresent ? 1U : 0U));

  // 2. Vote PM8917 L11 (2.95V vdd, 800mA) and L12 (2.95V vdd-io, 22mA) via RPM-SMD
  if (!mRpm.Open) {
    Status = RpmOpen ();
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_WARN, "[SDCC2] RpmOpen=%r\n", Status));
    }
  }

  if (mRpm.Open) {
    Status = VoteRpmLdo (11U, 2950000U, 800U);
    DEBUG ((EFI_D_WARN, "[SDCC2] L11=%r\n", Status));

    Status = VoteRpmLdo (12U, 2950000U, 22U);
    DEBUG ((EFI_D_WARN, "[SDCC2] L12=%r\n", Status));

    MicroSecondDelay (5000);
  }

  // Read back PM8917 L11/L12 status via SPMI Observer (read-only)
  Sdcc2SpmiObsRead (J6P_PM8917_L11_PPID, 0x46U, &L11En, &L11Ch);
  Sdcc2SpmiObsRead (J6P_PM8917_L11_PPID, 0x08U, &L11Sts, NULL);
  Sdcc2SpmiObsRead (J6P_PM8917_L11_PPID, 0x40U, &L11V0, NULL);
  Sdcc2SpmiObsRead (J6P_PM8917_L11_PPID, 0x41U, &L11V1, NULL);

  Sdcc2SpmiObsRead (J6P_PM8917_L12_PPID, 0x46U, &L12En, &L12Ch);
  Sdcc2SpmiObsRead (J6P_PM8917_L12_PPID, 0x08U, &L12Sts, NULL);
  Sdcc2SpmiObsRead (J6P_PM8917_L12_PPID, 0x40U, &L12V0, NULL);
  Sdcc2SpmiObsRead (J6P_PM8917_L12_PPID, 0x41U, &L12V1, NULL);

  DEBUG ((EFI_D_WARN, "[SDCC2] PM L11(%d) %x/%x %x/%x L12(%d) %x/%x %x/%x\n",
    L11Ch, L11En, L11Sts, L11V0, L11V1, L12Ch, L12En, L12Sts, L12V0, L12V1));

  // 3. Configure TLMM SDC2 drive/pull (clk: 12mA no-pull, cmd/data: 8mA pull-up)
  MmioWrite32 (J6P_TLMM_SDC2_HDRV_PULL_CTL, J6P_TLMM_SDC2_HDRV_PULL_VAL);
  DEBUG ((EFI_D_WARN, "[SDCC2] TLMM=%08x\n", MmioRead32 (J6P_TLMM_SDC2_HDRV_PULL_CTL)));

  // 4. Enable GCC SDCC2 AHB clock + APPS clock (GPLL0 / 16 = 50 MHz)
  MmioOr32 (J6P_GCC_SDCC2_AHB_CBCR, BIT0);
  for (I = 0; I < 10000U; I++) {
    if ((MmioRead32 (J6P_GCC_SDCC2_AHB_CBCR) & BIT31) == 0U) {
      AhbOk = TRUE;
      break;
    }
    MicroSecondDelay (1);
  }

  MmioWrite32 (J6P_GCC_SDCC2_APPS_M, 0U);
  MmioWrite32 (J6P_GCC_SDCC2_APPS_N, 0U);
  MmioWrite32 (J6P_GCC_SDCC2_APPS_D, 0U);
  MmioWrite32 (J6P_GCC_SDCC2_APPS_CFG_RCGR, 0x0000011FU);
  MmioOr32 (J6P_GCC_SDCC2_APPS_CMD_RCGR, BIT0);
  for (I = 0; I < 10000U; I++) {
    if ((MmioRead32 (J6P_GCC_SDCC2_APPS_CMD_RCGR) & BIT0) == 0U) {
      RcgOk = TRUE;
      break;
    }
    MicroSecondDelay (1);
  }

  MmioOr32 (J6P_GCC_SDCC2_APPS_CBCR, BIT0);
  for (I = 0; I < 10000U; I++) {
    if ((MmioRead32 (J6P_GCC_SDCC2_APPS_CBCR) & BIT31) == 0U) {
      AppsOk = TRUE;
      break;
    }
    MicroSecondDelay (1);
  }

  DEBUG ((EFI_D_WARN, "[SDCC2] GCC A=%u(%x) R=%u(%x) P=%u(%x)\n",
    AhbOk ? 1U : 0U, MmioRead32 (J6P_GCC_SDCC2_AHB_CBCR),
    RcgOk ? 1U : 0U, MmioRead32 (J6P_GCC_SDCC2_APPS_CFG_RCGR),
    AppsOk ? 1U : 0U, MmioRead32 (J6P_GCC_SDCC2_APPS_CBCR)));

  if (!AhbOk) {
    DEBUG ((EFI_D_WARN, "[SDCC2] AHB gated, skip\n"));
    return;
  }

  // 5. Reset SDCC2 core & switch to SDHCI mode
  MmioOr32 (J6P_SDCC2_CORE_BASE + J6P_MCI_POWER, J6P_MCI_POWER_SW_RST);
  for (I = 0; I < 10000U; I++) {
    if ((MmioRead32 (J6P_SDCC2_CORE_BASE + J6P_MCI_POWER) & J6P_MCI_POWER_SW_RST) == 0U) {
      CoreRstOk = TRUE;
      break;
    }
    MicroSecondDelay (10);
  }

  MmioWrite32 (
    J6P_SDCC2_CORE_BASE + J6P_MCI_HC_MODE,
    J6P_MCI_HC_MODE_EN | J6P_MCI_HC_FF_CLK_SW_RST_DIS
    );

  MmioWrite8 (J6P_SDCC2_HC_BASE + J6P_SDHCI_SOFTWARE_RESET, J6P_SDHCI_SW_RST_ALL);
  for (I = 0; I < 10000U; I++) {
    if ((MmioRead8 (J6P_SDCC2_HC_BASE + J6P_SDHCI_SOFTWARE_RESET) & J6P_SDHCI_SW_RST_ALL) == 0U) {
      HcRstOk = TRUE;
      break;
    }
    MicroSecondDelay (10);
  }
  PwrSts1 = Sdcc2AckPwrIrq (J6P_SDCC2_CORE_BASE);

  // 6. Force 2.95V IO pad (BIT15=1, BIT16=0) and mask 1.8V / UHS-I / 8-bit capabilities
  MmioWrite32 (
    J6P_SDCC2_HC_BASE + J6P_SDHCI_VENDOR_SPEC,
    J6P_CORE_VENDOR_SPEC_POR_VAL | J6P_VENDOR_IO_PAD_SW_EN
    );

  Caps0Pre = MmioRead32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_CAPABILITIES);
  Caps1Pre = MmioRead32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_CAPABILITIES_1);

  NewCaps0 = (Caps0Pre | J6P_CORE_3_0V_SUPPORT) &
             ~(J6P_CORE_1_8V_SUPPORT | J6P_CORE_8_BIT_SUPPORT |
               J6P_SDHCI_CAP0_SLOT_TYPE_MASK | J6P_SDHCI_CAP0_BASE_CLK_MASK);
  NewCaps0 |= J6P_SDHCI_CAP0_BASE_CLK_50MHZ;
  if (CardPresent) {
    NewCaps0 |= J6P_SDHCI_CAP0_SLOT_EMBEDDED;
  }
  NewCaps1 = Caps1Pre & ~(J6P_SDHCI_CAP1_SDR50 | J6P_SDHCI_CAP1_SDR104 | J6P_SDHCI_CAP1_DDR50);

  MmioWrite32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_VENDOR_SPEC_CAPS0, NewCaps0);
  MmioWrite32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_VENDOR_SPEC_CAPS1, NewCaps1);
  MemoryFence ();

  Caps0Post = MmioRead32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_CAPABILITIES);
  Caps1Post = MmioRead32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_CAPABILITIES_1);

  // 7. Enable 3.0V SD Bus Power and ensure 1.8V signaling is disabled
  MmioWrite8 (J6P_SDCC2_HC_BASE + J6P_SDHCI_POWER_CONTROL, 0x0DU);
  MmioAnd16 (J6P_SDCC2_HC_BASE + J6P_SDHCI_HOST_CONTROL2, (UINT16)(~J6P_SDHCI_HC2_1P8V_SIG_EN));
  PwrSts2 = Sdcc2AckPwrIrq (J6P_SDCC2_CORE_BASE);

  // 8. Enable status reporting for Windows sdbus.sys (polling/int signal masked for handoff)
  MmioWrite16 (J6P_SDCC2_HC_BASE + J6P_SDHCI_INT_STATUS_EN, 0xFFFFU);
  MmioWrite16 (J6P_SDCC2_HC_BASE + J6P_SDHCI_ERR_INT_STATUS_EN, 0xFFFFU);
  MmioWrite16 (J6P_SDCC2_HC_BASE + J6P_SDHCI_INT_SIGNAL_EN, 0x0000U);
  MmioWrite8  (J6P_SDCC2_HC_BASE + J6P_SDHCI_TIMEOUT_CONTROL, 0x0EU);

  DEBUG ((EFI_D_WARN, "[SDCC2] Rst=%u/%u PSt=%x/%x VS=%08x\n",
    CoreRstOk ? 1U : 0U, HcRstOk ? 1U : 0U, PwrSts1, PwrSts2,
    MmioRead32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_VENDOR_SPEC)));
  DEBUG ((EFI_D_WARN, "[SDCC2] C0 %08x->%08x C1 %08x->%08x\n",
    Caps0Pre, Caps0Post, Caps1Pre, Caps1Post));
  DEBUG ((EFI_D_WARN, "[SDCC2] Ok Pwr=%02x H2=%04x Prs=%08x Ps=%x\n",
    MmioRead8 (J6P_SDCC2_HC_BASE + J6P_SDHCI_POWER_CONTROL),
    MmioRead16 (J6P_SDCC2_HC_BASE + J6P_SDHCI_HOST_CONTROL2),
    MmioRead32 (J6P_SDCC2_HC_BASE + J6P_SDHCI_PRESENT_STATE),
    MmioRead32 (J6P_SDCC2_CORE_BASE + J6P_CORE_PWRCTL_STATUS)));
}

// ---------------------------------------------------------------------------
// Phase 3B-1: S2MU005 (0x3D, GPIO 18/19) READ-ONLY + USB0 EHCI/ULPI Init
// ---------------------------------------------------------------------------
STATIC
VOID
GpioI2cSetLine (
  IN UINT32  Pin,
  IN BOOLEAN High
  )
{
  UINTN Cfg = J6P_TLMM_GPIO_CFG (Pin);
  if (High) {
    MmioAnd32 (Cfg, ~(UINT32)(1U << 9));
  } else {
    MmioAnd32 (J6P_TLMM_GPIO_IN_OUT (Pin), ~(UINT32)2U);
    MmioOr32 (Cfg, (UINT32)(1U << 9));
  }
}

STATIC
BOOLEAN
GpioI2cReadSda (
  IN UINT32 Pin
  )
{
  return (MmioRead32 (J6P_TLMM_GPIO_IN_OUT (Pin)) & 1U) != 0U;
}

STATIC
VOID
GpioI2cStart (
  IN UINT32 Sda,
  IN UINT32 Scl
  )
{
  GpioI2cSetLine (Sda, TRUE);
  GpioI2cSetLine (Scl, TRUE);
  MicroSecondDelay (10);
  GpioI2cSetLine (Sda, FALSE);
  MicroSecondDelay (10);
  GpioI2cSetLine (Scl, FALSE);
  MicroSecondDelay (10);
}

STATIC
VOID
GpioI2cStop (
  IN UINT32 Sda,
  IN UINT32 Scl
  )
{
  GpioI2cSetLine (Sda, FALSE);
  MicroSecondDelay (10);
  GpioI2cSetLine (Scl, TRUE);
  MicroSecondDelay (10);
  GpioI2cSetLine (Sda, TRUE);
  MicroSecondDelay (10);
}

STATIC
BOOLEAN
GpioI2cWriteByte (
  IN UINT32 Sda,
  IN UINT32 Scl,
  IN UINT8  Data
  )
{
  BOOLEAN Ack;
  for (UINTN I = 0; I < 8U; I++) {
    GpioI2cSetLine (Sda, (Data & (0x80U >> I)) != 0U);
    MicroSecondDelay (10);
    GpioI2cSetLine (Scl, TRUE);
    MicroSecondDelay (10);
    GpioI2cSetLine (Scl, FALSE);
    MicroSecondDelay (10);
  }
  GpioI2cSetLine (Sda, TRUE);
  MicroSecondDelay (10);
  GpioI2cSetLine (Scl, TRUE);
  MicroSecondDelay (10);
  Ack = !GpioI2cReadSda (Sda);
  GpioI2cSetLine (Scl, FALSE);
  MicroSecondDelay (10);
  return Ack;
}

STATIC
UINT8
GpioI2cReadByte (
  IN UINT32  Sda,
  IN UINT32  Scl,
  IN BOOLEAN SendAck
  )
{
  UINT8 Val = 0;
  GpioI2cSetLine (Sda, TRUE);
  for (UINTN I = 0; I < 8U; I++) {
    MicroSecondDelay (10);
    GpioI2cSetLine (Scl, TRUE);
    MicroSecondDelay (10);
    if (GpioI2cReadSda (Sda)) {
      Val |= (UINT8)(0x80U >> I);
    }
    GpioI2cSetLine (Scl, FALSE);
  }
  GpioI2cSetLine (Sda, !SendAck);
  MicroSecondDelay (10);
  GpioI2cSetLine (Scl, TRUE);
  MicroSecondDelay (10);
  GpioI2cSetLine (Scl, FALSE);
  GpioI2cSetLine (Sda, TRUE);
  MicroSecondDelay (10);
  return Val;
}

STATIC
BOOLEAN
GpioI2cReadReg (
  IN  UINT32 Sda,
  IN  UINT32 Scl,
  IN  UINT8  Addr7,
  IN  UINT8  Reg,
  OUT UINT8 *Val
  )
{
  BOOLEAN Ok;

  MmioWrite32 (J6P_TLMM_GPIO_CFG (Sda), (MmioRead32 (J6P_TLMM_GPIO_CFG (Sda)) & ~0x3FFU) | 0x3U);
  MmioWrite32 (J6P_TLMM_GPIO_CFG (Scl), (MmioRead32 (J6P_TLMM_GPIO_CFG (Scl)) & ~0x3FFU) | 0x3U);
  GpioI2cStart (Sda, Scl);
  Ok  = GpioI2cWriteByte (Sda, Scl, (UINT8)(Addr7 << 1));
  Ok &= GpioI2cWriteByte (Sda, Scl, Reg);
  if (Ok) {
    GpioI2cStart (Sda, Scl);
    Ok = GpioI2cWriteByte (Sda, Scl, (UINT8)((Addr7 << 1) | 1U));
    if (Ok) {
      *Val = GpioI2cReadByte (Sda, Scl, FALSE);
    }
  }
  GpioI2cStop (Sda, Scl);
  return Ok;
}

STATIC
BOOLEAN
GpioI2cReadReg16Le (
  IN  UINT32  Sda,
  IN  UINT32  Scl,
  IN  UINT8   Addr7,
  IN  UINT8   Reg,
  OUT UINT16 *OutVal
  )
{
  UINT8   Lo = 0, Hi = 0;
  BOOLEAN Ok;

  MmioWrite32 (J6P_TLMM_GPIO_CFG (Sda), (MmioRead32 (J6P_TLMM_GPIO_CFG (Sda)) & ~0x3FFU) | 0x3U);
  MmioWrite32 (J6P_TLMM_GPIO_CFG (Scl), (MmioRead32 (J6P_TLMM_GPIO_CFG (Scl)) & ~0x3FFU) | 0x3U);
  GpioI2cStart (Sda, Scl);
  Ok  = GpioI2cWriteByte (Sda, Scl, (UINT8)(Addr7 << 1));
  Ok &= GpioI2cWriteByte (Sda, Scl, Reg);
  if (Ok) {
    GpioI2cStart (Sda, Scl);
    Ok = GpioI2cWriteByte (Sda, Scl, (UINT8)((Addr7 << 1) | 1U));
    if (Ok) {
      Lo = GpioI2cReadByte (Sda, Scl, TRUE);
      Hi = GpioI2cReadByte (Sda, Scl, FALSE);
    }
  }
  GpioI2cStop (Sda, Scl);
  *OutVal = (UINT16)((UINT16)Lo | ((UINT16)Hi << 8));
  return Ok;
}

STATIC
VOID
J6pDiagBatteryBacklightReadOnly (VOID)
{
  // 100% READ-ONLY probe: S2MU005-FG (0x3B, GPIO 0/1) & LM3632A (0x11, GPIO 20/21)
  STATIC CONST UINT8 kFgRegs[5] = { 0x00U, 0x04U, 0x06U, 0x08U, 0x0EU };
  UINT16 FgVals[5] = { 0 };
  UINT32 FgAck = 0U;
  UINT32 VbatMv = 0U, SocX10 = 0U;
  INT32  CurMa = 0;
  UINT8  BlVals[17];
  UINT32 BlAck = 0U;
  UINTN  I;

  for (I = 0; I < 5U; I++) {
    if (GpioI2cReadReg16Le (J6P_FG_SDA_GPIO, J6P_FG_SCL_GPIO, J6P_FG_ADDR7, kFgRegs[I], &FgVals[I])) {
      FgAck |= (1U << I);
    }
  }
  if (FgAck & BIT1) { VbatMv = ((UINT32)FgVals[1] * 1000U) >> 13; }
  if (FgAck & BIT2) { CurMa  = -(((INT32)(INT16)FgVals[2]) * 1000) >> 12; }
  if (FgAck & BIT3) {
    INT32 RawSoc = (INT32)(INT16)FgVals[3];
    SocX10 = (RawSoc <= 0) ? 0U : (((UINT32)RawSoc * 1000U) >> 14);
  }
  DEBUG ((EFI_D_WARN, "[S2MU005-FG] ack=%02x st=%04x vb=%04x(%umV) cur=%04x(%dmA) soc=%04x(%u.%u%%) cap=%04x\n",
    FgAck, FgVals[0], FgVals[1], VbatMv, FgVals[2], CurMa,
    FgVals[3], SocX10 / 10U, SocX10 % 10U, FgVals[4]));

  ZeroMem (BlVals, sizeof (BlVals));
  for (I = 0; I < 17U; I++) {
    if (GpioI2cReadReg (J6P_BL_SDA_GPIO, J6P_BL_SCL_GPIO, J6P_BL_ADDR7, (UINT8)(0x01U + I), &BlVals[I])) {
      BlAck |= (1U << I);
    }
  }
  DEBUG ((EFI_D_WARN, "[LM3632A] ack=%05x r01=%02x %02x %02x %02x %02x %02x %02x %02x\n",
    BlAck, BlVals[0], BlVals[1], BlVals[2], BlVals[3], BlVals[4], BlVals[5], BlVals[6], BlVals[7]));
  DEBUG ((EFI_D_WARN, "[LM3632A] r09=%02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
    BlVals[8], BlVals[9], BlVals[10], BlVals[11], BlVals[12], BlVals[13], BlVals[14], BlVals[15], BlVals[16]));
}

STATIC
BOOLEAN
GpioI2cWriteReg (
  IN UINT32 Sda,
  IN UINT32 Scl,
  IN UINT8  Addr7,
  IN UINT8  Reg,
  IN UINT8  Val
  )
{
  BOOLEAN Ok;

  MmioWrite32 (J6P_TLMM_GPIO_CFG (Sda), (MmioRead32 (J6P_TLMM_GPIO_CFG (Sda)) & ~0x3FFU) | 0x3U);
  MmioWrite32 (J6P_TLMM_GPIO_CFG (Scl), (MmioRead32 (J6P_TLMM_GPIO_CFG (Scl)) & ~0x3FFU) | 0x3U);
  GpioI2cStart (Sda, Scl);
  Ok  = GpioI2cWriteByte (Sda, Scl, (UINT8)(Addr7 << 1));
  Ok &= GpioI2cWriteByte (Sda, Scl, Reg);
  Ok &= GpioI2cWriteByte (Sda, Scl, Val);
  GpioI2cStop (Sda, Scl);
  return Ok;
}

STATIC
BOOLEAN
GpioI2cModifyReg (
  IN UINT32 Sda,
  IN UINT32 Scl,
  IN UINT8  Addr7,
  IN UINT8  Reg,
  IN UINT8  Mask,
  IN UINT8  Value
  )
{
  UINT8 Orig = 0;
  if (!GpioI2cReadReg (Sda, Scl, Addr7, Reg, &Orig)) {
    return FALSE;
  }
  return GpioI2cWriteReg (Sda, Scl, Addr7, Reg, (UINT8)((Orig & ~Mask) | (Value & Mask)));
}

STATIC
BOOLEAN
UsbUlpiWait (
  IN UINT32 Mask
  )
{
  for (UINTN T = 0; T < 10000U; T++) {
    if ((MmioRead32 (J6P_USB_BASE + 0x170U) & Mask) == 0U) {
      return TRUE;
    }
    MicroSecondDelay (1);
  }
  return FALSE;
}

STATIC
BOOLEAN
UsbUlpiWrite (
  IN UINT8 Reg,
  IN UINT8 Val
  )
{
  // ChipIdea ULPI wakeup handshake (drivers/usb/chipidea/ulpi.c:56-63)
  MmioWrite32 (J6P_USB_BASE + 0x170U, 0xA0000000U); // ULPI_WAKEUP | ULPI_WRITE
  if (!UsbUlpiWait (0x80000000U)) {
    return FALSE;
  }
  MmioWrite32 (J6P_USB_BASE + 0x170U, 0x60000000U | ((UINT32)Reg << 16) | (UINT32)Val);
  return UsbUlpiWait (0x40000000U);
}

STATIC
BOOLEAN
UsbUlpiRead (
  IN  UINT8  Reg,
  OUT UINT8 *OutVal
  )
{
  // ChipIdea ULPI wakeup handshake + ULPIDATRD[15:8] (drivers/usb/chipidea/ulpi.c:38-48)
  MmioWrite32 (J6P_USB_BASE + 0x170U, 0xA0000000U); // ULPI_WAKEUP | ULPI_WRITE
  if (!UsbUlpiWait (0x80000000U)) {
    *OutVal = 0;
    return FALSE;
  }
  MmioWrite32 (J6P_USB_BASE + 0x170U, 0x40000000U | ((UINT32)Reg << 16));
  if (!UsbUlpiWait (0x40000000U)) {
    *OutVal = 0;
    return FALSE;
  }
  *OutVal = (UINT8)((MmioRead32 (J6P_USB_BASE + 0x170U) >> 8) & 0xFFU);
  return TRUE;
}

STATIC
BOOLEAN
UsbWaitClkOn (
  IN UINTN CbcrReg
  )
{
  MmioOr32 (CbcrReg, BIT0);
  for (UINTN T = 0; T < 10000U; T++) {
    if ((MmioRead32 (CbcrReg) & BIT31) == 0U) {
      return TRUE;
    }
    MicroSecondDelay (1);
  }
  return FALSE;
}

STATIC
VOID
UsbFemtoPorPulse (
  IN  BOOLEAN CsrOk,
  OUT UINT8  *PreVal,
  OUT UINT8  *PostVal
  )
{
  MmioOr32 (J6P_GCC_USB2_HS_PHY_ONLY_BCR, BIT0);
  if (CsrOk) {
    UINT8 V = MmioRead8 (J6P_USB_PHY_CSR_COMMON0);
    if (PreVal != NULL) {
      *PreVal = V;
    }
    MmioWrite8 (J6P_USB_PHY_CSR_COMMON0, (UINT8)(V & ~BIT2));
  }
  MicroSecondDelay (20);
  MmioAnd32 (J6P_GCC_USB2_HS_PHY_ONLY_BCR, ~BIT0);
  MicroSecondDelay (100);
  if (CsrOk && (PostVal != NULL)) {
    *PostVal = MmioRead8 (J6P_USB_PHY_CSR_COMMON0);
  }
}

STATIC
VOID
J6pInitUsbHostDiagForWindows (VOID)
{
  STATIC CONST UINT8 kRegs[12] = {
    0x73U, 0x49U, 0x4AU, 0x4BU, 0x4CU, 0xB2U,
    0xB5U, 0xB7U, 0x08U, 0x09U, 0x0EU, 0x1DU
  };
  STATIC CONST UINT8 kDiagRegs[6] = {
    0x00U, 0x0BU, 0x1AU, 0x1BU, 0x20U, 0x88U
  };
  UINT8   Vals[12];
  UINT8   Dvals[6];
  UINT8   ChgVals[10];
  UINT8   ExtVals[7];
  STATIC CONST UINT8 kExtRegs[7] = {
    0x04U, 0x05U, 0x19U, 0x59U, 0x7CU, 0xA1U, 0xB8U
  };
  UINT32  AckMask = 0U;
  STATIC CONST UINT16 kUsbLdoPpid[3] = {
    J6P_PM8917_L2_PPID, J6P_PM8917_L7_PPID, J6P_PM8917_L13_PPID
  };
  STATIC CONST UINT8 kUsbLdoRegs[4] = { 0x46U, 0x08U, 0x40U, 0x41U };
  UINT8   LdoInfo[3][4];
  BOOLEAN AhbOk = FALSE, SysOk = FALSE, SlpOk = FALSE, CsrOk = FALSE, RstOk = FALSE;
  BOOLEAN OtgEnabled = FALSE;
  UINT32  UlpiWr = 0U;
  UINT8   Csr78Pre = 0, Csr78Post = 0;
  UINT8   U80[4] = { 0, 0, 0, 0 };
  UINT8   R88 = 0, R96 = 0, R04 = 0, R0A = 0;
  UINT64  RawEl = 0;
  UINTN   I;

  if (mUsbDone) {
    return;
  }
  mUsbDone = TRUE;

  // Log ARM64 CurrentEL (EL0..EL3)
  __asm__ volatile ("mrs %0, CurrentEL" : "=r" (RawEl));
  DEBUG ((EFI_D_WARN, "[CPU] CurrentEL=EL%u (raw=0x%x)\n",
    (UINT32)((RawEl >> 2) & 3U), (UINT32)RawEl));

  // Forensic read of untouched aboot TLMM state for GPIO 18 (SDA) / GPIO 19 (SCL)
  DEBUG ((
    EFI_D_WARN,
    "[S2MU005-GPIO] g18=%08x/%08x g19=%08x/%08x\n",
    MmioRead32 (J6P_TLMM_GPIO_CFG (J6P_S2MU005_SDA_GPIO)),
    MmioRead32 (J6P_TLMM_GPIO_IN_OUT (J6P_S2MU005_SDA_GPIO)),
    MmioRead32 (J6P_TLMM_GPIO_CFG (J6P_S2MU005_SCL_GPIO)),
    MmioRead32 (J6P_TLMM_GPIO_IN_OUT (J6P_S2MU005_SCL_GPIO))
    ));

  // Part A: Initial read-only dump of S2MU005 (0x3D on GPIO 18/19)
  ZeroMem (Vals, sizeof (Vals));
  for (I = 0; I < 12U; I++) {
    if (GpioI2cReadReg (J6P_S2MU005_SDA_GPIO, J6P_S2MU005_SCL_GPIO, J6P_S2MU005_ADDR7, kRegs[I], &Vals[I])) {
      AckMask |= (1U << I);
    }
  }
  ZeroMem (Dvals, sizeof (Dvals));
  for (I = 0; I < 6U; I++) {
    GpioI2cReadReg (J6P_S2MU005_SDA_GPIO, J6P_S2MU005_SCL_GPIO, J6P_S2MU005_ADDR7, kDiagRegs[I], &Dvals[I]);
  }
  ZeroMem (ChgVals, sizeof (ChgVals));
  for (I = 0; I < 10U; I++) {
    GpioI2cReadReg (J6P_S2MU005_SDA_GPIO, J6P_S2MU005_SCL_GPIO, J6P_S2MU005_ADDR7, (UINT8)(0x0FU + I), &ChgVals[I]);
  }
  ZeroMem (ExtVals, sizeof (ExtVals));
  for (I = 0; I < 7U; I++) {
    GpioI2cReadReg (J6P_S2MU005_SDA_GPIO, J6P_S2MU005_SCL_GPIO, J6P_S2MU005_ADDR7, kExtRegs[I], &ExtVals[I]);
  }
  DEBUG ((EFI_D_WARN, "[S2MU005] ack=%03x id=%02x adc=%02x dev=%02x/%02x/%02x\n",
    AckMask, Vals[0], Vals[1], Vals[2], Vals[3], Vals[4]));
  DEBUG ((EFI_D_WARN, "[S2MU005] c1=%02x sw=%02x c2=%02x cs=%02x/%02x c0=%02x c15=%02x\n",
    Vals[5], Vals[6], Vals[7], Vals[8], Vals[9], Vals[10], Vals[11]));
  DEBUG ((EFI_D_WARN, "[S2MU005-DIAG] int1=%02x st3=%02x c12=%02x c13=%02x c18=%02x r88=%02x\n",
    Dvals[0], Dvals[1], Dvals[2], Dvals[3], Dvals[4], Dvals[5]));
  DEBUG ((EFI_D_WARN, "[S2MU005-CHG] r0F=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
    ChgVals[0], ChgVals[1], ChgVals[2], ChgVals[3], ChgVals[4],
    ChgVals[5], ChgVals[6], ChgVals[7], ChgVals[8], ChgVals[9]));
  DEBUG ((EFI_D_WARN, "[S2MU005-EXT] mint=%02x/%02x c11=%02x r59=%02x r7c=%02x ra1=%02x c3=%02x\n",
    ExtVals[0], ExtVals[1], ExtVals[2], ExtVals[3], ExtVals[4], ExtVals[5], ExtVals[6]));

  // Conditional OTG enable matching Samsung J6+ kernel s2mu005_charger.c:176-226 & :743
  // ONLY when ADC[4:0] == 0x00 (ID-GND) AND CHGR_STATUS0 VBUS|CHG (0x90) == 0.
  if (((AckMask & ((1U << 1) | (1U << 8))) == ((1U << 1) | (1U << 8))) &&
      ((Vals[1] & 0x1FU) == 0x00U) &&
      ((Vals[8] & 0x90U) == 0x00U))
  {
    UINT32 WrMask = 0U;
    UINT8  Rc0 = 0, Rc15 = 0, Rcs0 = 0, Rcs1 = 0, Rsw = 0, Rc1 = 0, Rc4 = 0, Rc12 = 0, R88 = 0;
    UINT8  RInt1 = 0, RMint1 = 0, RMint2 = 0, RC11 = 0, R59 = 0, R7c = 0, Ra1 = 0, Rc3 = 0;

    OtgEnabled = TRUE;
    // 0. Verified stock J6+ baseline init before entering OTG mode (s2mu005_chg_init / muic / otg_control)
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x60U, 0x80U, 0x80U)) { WrMask |= BIT12; } // SELFDIS_CFG3
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x29U, 0x80U, 0x00U)) { WrMask |= BIT13; } // disable FC_CHG/PRE_CHG timers
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0xB8U, 0x04U, 0x00U)) { WrMask |= BIT14; } // set_adc_mode_oneshot(false)
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x01U, 0x20U, 0x00U)) { WrMask |= BIT15; } // unmask VMID_M
    // 1. Disable WDT (0x1A[1:0] = 0x01)
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x1AU, 0x03U, 0x01U)) { WrMask |= BIT0; }
    // 2. MUIC DM/DP -> USB
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0xB5U, 0xFCU, 0x24U)) { WrMask |= BIT1; }
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0xB2U, 0x14U, 0x10U)) { WrMask |= BIT2; }
    // 3. Safe transition: T_EN_OTG=0 (0x1D[3:2]=0) & disable SCP (0x12 BIT5=1)
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x1DU, 0x0CU, 0x00U)) { WrMask |= BIT3; }
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x12U, 0x20U, 0x20U)) { WrMask |= BIT4; }
    // 4. OP_MODE=OTG (0x0E[2:0]=4) & OCP debounce 1ms (0x88[3:2]=0xC)
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x0EU, 0x07U, 0x04U)) { WrMask |= BIT5; }
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x88U, 0x0CU, 0x0CU)) { WrMask |= BIT6; }
    // 5. Wait 5ms
    MicroSecondDelay (5000);
    // 6. T_EN_OTG=1<<2 (0x1D[3:2]=0x04) & re-enable SCP (0x12 BIT5=0)
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x1DU, 0x0CU, 0x04U)) { WrMask |= BIT7; }
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x12U, 0x20U, 0x00U)) { WrMask |= BIT8; }
    // 7. Boost 1MHz (0x19[6:5]=0x40), OCP 1.5A + OCP_SW_OFF=1 (0x12[4:2]=0x1C), VMID 5.1V (0x13[4:0]=0x16)
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x19U, 0x60U, 0x40U)) { WrMask |= BIT9; }
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x12U, 0x1CU, 0x1CU)) { WrMask |= BIT10; }
    if (GpioI2cModifyReg (18U, 19U, 0x3DU, 0x13U, 0x1FU, 0x16U)) { WrMask |= BIT11; }

    MicroSecondDelay (10000);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x0EU, &Rc0);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x1DU, &Rc15);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x08U, &Rcs0);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x09U, &Rcs1);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0xB5U, &Rsw);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0xB2U, &Rc1);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x12U, &Rc4);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x1AU, &Rc12);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x88U, &R88);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x00U, &RInt1);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x04U, &RMint1);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x05U, &RMint2);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x19U, &RC11);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x59U, &R59);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x7CU, &R7c);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0xA1U, &Ra1);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0xB8U, &Rc3);
    DEBUG ((EFI_D_WARN, "[S2MU005] otg_en=1 wr=%04x c0=%02x c15=%02x cs=%02x/%02x sw=%02x c1=%02x c4=%02x c12=%02x r88=%02x\n",
      WrMask, Rc0, Rc15, Rcs0, Rcs1, Rsw, Rc1, Rc4, Rc12, R88));
    DEBUG ((EFI_D_WARN, "[S2MU005-10MS] int1=%02x mint=%02x/%02x c11=%02x r59=%02x r7c=%02x ra1=%02x c3=%02x\n",
      RInt1, RMint1, RMint2, RC11, R59, R7c, Ra1, Rc3));
  } else {
    DEBUG ((EFI_D_WARN, "[S2MU005] otg_en=0 (adc=%02x cs=%02x/%02x)\n",
      Vals[1], Vals[8], Vals[9]));
  }

  // Part B: Vote USB LDOs (pm8917_l2/l7/l13) and enable GCC_USB_HS clocks
  if (!mRpm.Open) {
    RpmOpen ();
  }
  if (mRpm.Open) {
    VoteRpmLdo (2U,  1200000U, 30U);
    VoteRpmLdo (7U,  1800000U, 28U);
    VoteRpmLdo (13U, 3075000U, 30U);
    MicroSecondDelay (5000);
  }
  for (I = 0U; I < 3U; I++) {
    UINTN J;
    for (J = 0U; J < 4U; J++) {
      LdoInfo[I][J] = 0U;
      Sdcc2SpmiObsRead (kUsbLdoPpid[I], kUsbLdoRegs[J], &LdoInfo[I][J], NULL);
    }
  }
  DEBUG ((EFI_D_WARN, "[USB0] PM L2=%02x/%02x(%02x/%02x) L7=%02x/%02x(%02x/%02x) L13=%02x/%02x(%02x/%02x)\n",
    LdoInfo[0][0], LdoInfo[0][1], LdoInfo[0][2], LdoInfo[0][3],
    LdoInfo[1][0], LdoInfo[1][1], LdoInfo[1][2], LdoInfo[1][3],
    LdoInfo[2][0], LdoInfo[2][1], LdoInfo[2][2], LdoInfo[2][3]));

  // Clean BCR block reset & clock init (j6p_phy-msm-usb.c:500-634, no live RCGR switch)
  if ((MmioRead32 (J6P_GCC_USB_HS_AHB_CBCR) & BIT31) == 0U) {
    MmioAnd32 (J6P_USB_BASE + 0x098U, ~(UINT32)BIT31);
  }
  MmioAnd32 (J6P_GCC_USB_HS_AHB_CBCR,         ~BIT0);
  MmioAnd32 (J6P_GCC_USB_HS_SYSTEM_CBCR,      ~BIT0);
  MmioAnd32 (J6P_GCC_USB2A_PHY_SLEEP_CBCR,    ~BIT0);
  MmioAnd32 (J6P_GCC_USB_HS_PHY_CFG_AHB_CBCR, ~BIT0);

  MmioOr32  (J6P_GCC_USB_HS_BCR,    BIT0);
  MmioOr32  (J6P_GCC_QUSB2_PHY_BCR, BIT0);
  MicroSecondDelay (1000);
  MmioAnd32 (J6P_GCC_QUSB2_PHY_BCR, ~BIT0);
  MicroSecondDelay (100);
  CsrOk = UsbWaitClkOn (J6P_GCC_USB_HS_PHY_CFG_AHB_CBCR);
  SlpOk = UsbWaitClkOn (J6P_GCC_USB2A_PHY_SLEEP_CBCR);

  MicroSecondDelay (1000);
  MmioAnd32 (J6P_GCC_USB_HS_BCR, ~BIT0);
  MicroSecondDelay (10);

  // J6+ nominal 133.33 MHz (GPLL0 / 6 -> 0x10B), switched only while SYSTEM_CBCR is gated OFF
  if ((MmioRead32 (J6P_GCC_USB_HS_SYSTEM_CFG_RCGR) & 0x71FU) != 0x0000010BU) {
    MmioWrite32 (J6P_GCC_USB_HS_SYSTEM_CFG_RCGR, 0x0000010BU);
    MmioOr32 (J6P_GCC_USB_HS_SYSTEM_CMD_RCGR, BIT0);
    for (I = 0; I < 10000U; I++) {
      if ((MmioRead32 (J6P_GCC_USB_HS_SYSTEM_CMD_RCGR) & BIT0) == 0U) {
        break;
      }
      MicroSecondDelay (1);
    }
  }
  SysOk = UsbWaitClkOn (J6P_GCC_USB_HS_SYSTEM_CBCR);
  AhbOk = UsbWaitClkOn (J6P_GCC_USB_HS_AHB_CBCR);

  if (!AhbOk || !SysOk) {
    DEBUG ((EFI_D_WARN, "[USB0] clk gated a=%u s=%u slp=%u csr=%u\n",
      AhbOk ? 1U : 0U, SysOk ? 1U : 0U, SlpOk ? 1U : 0U, CsrOk ? 1U : 0U));
    return;
  }

  // Part C: ChipIdea EHCI link reset + dual SNPS Femto PHY POR + ULPI runtime
  MmioWrite32 (
    J6P_USB_BASE + 0x184U,
    (MmioRead32 (J6P_USB_BASE + 0x184U) & 0x3FFFFFFFU) | 0x80000000U
    );
  MmioOr32 (J6P_USB_BASE + 0x140U, 2U);
  for (I = 0; I < 10000U; I++) {
    if ((MmioRead32 (J6P_USB_BASE + 0x140U) & 2U) == 0U) {
      RstOk = TRUE;
      break;
    }
    MicroSecondDelay (10);
  }
  MmioWrite32 (
    J6P_USB_BASE + 0x184U,
    (MmioRead32 (J6P_USB_BASE + 0x184U) & 0x3FFFFFFFU) | 0x80000000U
    );
  MmioWrite32 (J6P_USB_BASE + 0x090U, 0U);
  MmioWrite32 (J6P_USB_BASE + 0x098U, 8U);
  MmioAnd32   (J6P_USB_BASE + 0x09CU, ~(UINT32)BIT4);
  MmioAnd32   (J6P_USB_BASE + 0x0A0U, ~(UINT32)BIT19);
  MmioAnd32   (J6P_USB_BASE + 0x380U, ~(UINT32)BIT0);
  MicroSecondDelay (20000);

  // POR #1 (only touches 0x0006C078 when PHY_CFG_AHB_CBCR is ON)
  UsbFemtoPorPulse (CsrOk, &Csr78Pre, NULL);

  // J6+ DTS phy-init-seq: (val, reg) = (0x5D, 0x81), (0x2B, 0x82)
  if (UsbUlpiWrite (0x81U, 0x5DU)) { UlpiWr |= BIT0; }
  if (UsbUlpiWrite (0x82U, 0x2BU)) { UlpiWr |= BIT1; }

  // POR #2 (latches 0x81/0x82 overrides into Femto PHY analog core)
  UsbFemtoPorPulse (CsrOk, NULL, &Csr78Post);

  // Post-POR2 ULPI runtime (NO manual 0x04 write; NEVER write 0x60 to 0x0A)
  UsbUlpiRead (0x88U, &R88);
  UsbUlpiWrite (0x88U, (UINT8)(R88 | 0x01U)); // OTG_COMP_DISABLE
  UsbUlpiRead (0x96U, &R96);
  UsbUlpiWrite (0x96U, (UINT8)(R96 & ~0x03U)); // clear aboot dp-manual-pullup

  // Samsung J6+ msm_otg_host_phy_tune: always apply (NO extra POR) so hot-plug OTG in Windows gets 480 Mbps HS
  if (UsbUlpiWrite (0x81U, 0x33U)) { UlpiWr |= BIT3; }
  if (UsbUlpiWrite (0x82U, 0x14U)) { UlpiWr |= BIT4; }

  MmioWrite32 (J6P_USB_BASE + 0x1A8U, 0x13U);
  MmioWrite32 (
    J6P_USB_BASE + 0x184U,
    (MmioRead32 (J6P_USB_BASE + 0x184U) & 0x3FFFFFFFU) | 0x80001000U
    );
  MicroSecondDelay (2000);

  UsbUlpiRead (0x0AU, &R0A);
  if (OtgEnabled && ((R0A & 0x06U) != 0x06U)) {
    if (UsbUlpiWrite (0x0AU, (UINT8)((R0A & ~0x60U) | 0x06U))) {
      UlpiWr |= BIT2;
    }
    MicroSecondDelay (2000);
    UsbUlpiRead (0x0AU, &R0A);
  }

  for (I = 0U; I < 4U; I++) {
    UsbUlpiRead ((UINT8)(0x80U + I), &U80[I]);
  }
  UsbUlpiRead (0x88U, &R88);
  UsbUlpiRead (0x96U, &R96);
  UsbUlpiRead (0x04U, &R04);

  DEBUG ((
    EFI_D_WARN,
    "[USB0] gcc a=%u s=%u slp=%u csr=%u r=%x rst=%u wr=%x csr78=%02x->%02x\n",
    AhbOk ? 1U : 0U, SysOk ? 1U : 0U, SlpOk ? 1U : 0U, CsrOk ? 1U : 0U,
    MmioRead32 (J6P_GCC_USB_HS_SYSTEM_CFG_RCGR), RstOk ? 1U : 0U, UlpiWr,
    Csr78Pre, Csr78Post
    ));
  DEBUG ((
    EFI_D_WARN,
    "[USB0] u80=%02x/%02x/%02x/%02x r88=%02x r96=%02x r04=%02x r0a=%02x mode=%02x portsc=%08x\n",
    U80[0], U80[1], U80[2], U80[3], R88, R96, R04, R0A,
    MmioRead32 (J6P_USB_BASE + 0x1A8U),
    MmioRead32 (J6P_USB_BASE + 0x184U)
    ));

  // Keep post-PartC charging check when !OtgEnabled
  if (!OtgEnabled) {
    UINT8 PSt0 = 0, PIin = 0, PFast = 0, PDev1 = 0, PC1 = 0;
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x08U, &PSt0);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x10U, &PIin);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x15U, &PFast);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0x4AU, &PDev1);
    GpioI2cReadReg (18U, 19U, 0x3DU, 0xB2U, &PC1);
    DEBUG ((EFI_D_WARN, "[S2MU005-POSTC] st0=%02x iin=%02x fast=%02x dev1=%02x c1=%02x\n",
      PSt0, PIin, PFast, PDev1, PC1));
  }

  // Phase 4A: 100% read-only diagnostics for S2MU005-FG (0x3B) & LM3632A (0x11)
  J6pDiagBatteryBacklightReadOnly ();
}

STATIC CONST EFI_GUID mJ6pWcnssDoneProtocolGuid = {
  0x6A10F610, 0xAD50, 0x4B51, { 0x9E, 0x10, 0xA5, 0xD0, 0x5B, 0x01, 0x00, 0x01 }
};
STATIC BOOLEAN mWcnssDoneSignaled = FALSE;

STATIC
VOID
SignalWcnssDoneOnce (VOID)
{
  EFI_HANDLE Handle = NULL;
  if (mWcnssDoneSignaled) {
    return;
  }
  mWcnssDoneSignaled = TRUE;
  gBS->InstallProtocolInterface (
         &Handle,
         (EFI_GUID *)&mJ6pWcnssDoneProtocolGuid,
         EFI_NATIVE_INTERFACE,
         &mWcnssDoneInfo
         );
}

STATIC
VOID
EFIAPI
OnFsReady (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  TryRunWcnssOnce ();
  if (mWcnssAttempted) {
    J6pInitSdcc2ForWindows ();
    J6pInitUsbHostDiagForWindows ();
    SignalWcnssDoneOnce ();
  }
}

STATIC
VOID
EFIAPI
OnEndOfDxe (
  IN EFI_EVENT Event,
  IN VOID     *Context
  )
{
  TryRunWcnssOnce ();
  J6pInitSdcc2ForWindows ();
  J6pInitUsbHostDiagForWindows ();
  if (mWcnssAttempted) {
    SignalWcnssDoneOnce ();
  }
}

EFI_STATUS
EFIAPI
J6pWcnssDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_EVENT FsEvent  = NULL;
  EFI_EVENT EodEvent = NULL;
  VOID     *FsReg    = NULL;

  DEBUG ((EFI_D_WARN, "[J6P-WCNSS] J6pWcnssDxe registered (waiting for ESP p50)\n"));

  if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnFsReady, NULL, &FsEvent))) {
    gBS->RegisterProtocolNotify (&gEfiSimpleFileSystemProtocolGuid, FsEvent, &FsReg);
  }
  gBS->CreateEventEx (
         EVT_NOTIFY_SIGNAL,
         TPL_CALLBACK,
         OnEndOfDxe,
         NULL,
         &gEfiEndOfDxeEventGroupGuid,
         &EodEvent
         );

  TryRunWcnssOnce ();
  if (mWcnssAttempted) {
    J6pInitSdcc2ForWindows ();
    J6pInitUsbHostDiagForWindows ();
    SignalWcnssDoneOnce ();
  }
  return EFI_SUCCESS;
}
