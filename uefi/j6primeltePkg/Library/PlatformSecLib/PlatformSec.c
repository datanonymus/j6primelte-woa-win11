#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/IoLib.h>
#include <Library/PcdLib.h>
#include <Library/TimerLib.h>
#include <Library/PlatformSecLib.h>
#include <Library/MemoryMapHelperLib.h>

#include <J6pRamLog.h>

//
// MSM8917 MDSS MDP5 v1.16 (MDSS_BASE = 0x01A00000, MDP = +0x1000)
//
#define MDP_BASE                    0x01A01000
#define MDP_CTL0_FLUSH              (MDP_BASE + 0x01000 + 0x18)

#define SSPP_SRC_SIZE               0x00
#define SSPP_SRC0_ADDR              0x14
#define SSPP_SRC_YSTRIDE0           0x24
#define SSPP_SRC_FORMAT             0x30
#define SSPP_SRC_UNPACK_PATTERN     0x34

// 32bpp BGRX8888 (PixelBlueGreenRedReserved8BitPerColor):
// C0=G(0), C1=B(1), C2=R(2), C3=A(3) -> memory bytes [B, G, R, X] = 0x03020001
#define MDP5_FORMAT_BGRX8888        0x000236FF
#define MDP5_UNPACK_BGRX8888        0x03020001

//
// Samsung Galaxy J6+ panel dimensions: 720 x 1480
//
#define J6P_EXPECTED_SRC_SIZE       ((1480U << 16) | 720U)

#define GCC_USB_HS_SYSTEM_CBCR      0x01841004
#define GCC_USB_HS_AHB_CBCR         0x01841008
#define GCC_USB_HS_SYSTEM_CMD_RCGR  0x01841010
#define GCC_USB_HS_SYSTEM_CFG_RCGR  0x01841014
#define GCC_USB2A_PHY_SLEEP_CBCR    0x0184102C
#define GCC_USB_HS_PHY_CFG_AHB_CBCR 0x01841030

#define USB_HS_BASE                 0x078DB000
#define USB_HS_USBCMD               (USB_HS_BASE + 0x140)
#define USB_HS_PORTSC               (USB_HS_BASE + 0x184)
#define USB_HS_USBMODE              (USB_HS_BASE + 0x1A8)

#define TLMM_GPIO_CFG(n)            (0x01000000 + 0x1000 * (n))

STATIC
VOID
InitRamLogBuffer (VOID)
{
  J6P_RAM_LOG_HEADER *Log = (J6P_RAM_LOG_HEADER *)(UINTN)J6P_LOG_BUFFER_BASE;
  UINT32 Capacity = J6P_LOG_BUFFER_SIZE - (UINT32)sizeof (J6P_RAM_LOG_HEADER);

  ZeroMem (Log, sizeof (J6P_RAM_LOG_HEADER));
  Log->Magic    = J6P_LOG_MAGIC;
  Log->Version  = J6P_LOG_VERSION;
  Log->Capacity = Capacity;
  Log->WritePos = 0;
  Log->FlushedPos = 0;
  Log->Wrapped  = 0;
  WriteBackInvalidateDataCacheRange (Log, sizeof (J6P_RAM_LOG_HEADER));
}

STATIC
VOID
SwitchMdssPipeTo32bpp (VOID)
{
  J6P_RAM_LOG_HEADER *Log = (J6P_RAM_LOG_HEADER *)(UINTN)J6P_LOG_BUFFER_BASE;
  if (FixedPcdGet8 (PcdFrameBufferColorDepth) != 32) {
    return;
  }

  UINT32 NewFbBase = J6P_FB_NEW_BASE;
  UINT32 NewFbSize = J6P_FB_NEW_SIZE;
  EFI_MEMORY_REGION_DESCRIPTOR FbRegion;
  if (!EFI_ERROR (LocateMemoryRegionByName ("Display Reserved", &FbRegion)) && FbRegion.Address != 0) {
    NewFbBase = (UINT32)FbRegion.Address;
    NewFbSize = (UINT32)FbRegion.Length;
  }

  // Clear the new 5 MB 32-bit BGRA8888 framebuffer cleanly before pointing MDP5 to it
  ZeroMem ((VOID *)(UINTN)NewFbBase, NewFbSize);
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)NewFbBase, NewFbSize);

  UINT32 PipeOffsets[] = { 0x14000, 0x16000, 0x04000, 0x24000 }; // RGB0, RGB1, VIG0, DMA0
  UINT32 FlushBits[]   = { BIT3,    BIT4,    BIT0,    BIT11   };
  UINT32 Stride        = FixedPcdGet32 (PcdFrameBufferWidth) * 4;
  UINT32 MatchedIdx    = 0xFFFFFFFFU;

  // Pass 1: Match ABOOT splash_region (0xA8000000..0xA8400000) or already-relocated FB
  for (UINTN i = 0; i < ARRAY_SIZE (PipeOffsets); i++) {
    UINTN  PipeBase = MDP_BASE + PipeOffsets[i];
    UINT32 SrcAddr  = MmioRead32 (PipeBase + SSPP_SRC0_ADDR);
    if ((SrcAddr >= J6P_FB_ABOOT_BASE && SrcAddr < (J6P_FB_ABOOT_BASE + J6P_FB_ABOOT_SIZE)) ||
        (SrcAddr >= NewFbBase && SrcAddr < (NewFbBase + NewFbSize))) {
      MatchedIdx = (UINT32)i;
      break;
    }
  }

  // Pass 2: Fallback match on exact panel source dimensions (720x1480)
  if (MatchedIdx == 0xFFFFFFFFU) {
    for (UINTN i = 0; i < ARRAY_SIZE (PipeOffsets); i++) {
      UINTN  PipeBase = MDP_BASE + PipeOffsets[i];
      UINT32 SrcSize  = MmioRead32 (PipeBase + SSPP_SRC_SIZE);
      if (SrcSize == J6P_EXPECTED_SRC_SIZE) {
        MatchedIdx = (UINT32)i;
        break;
      }
    }
  }

  if (MatchedIdx != 0xFFFFFFFFU) {
    UINTN PipeBase = MDP_BASE + PipeOffsets[MatchedIdx];

    Log->MdpMatched    = 1;
    Log->MdpPipeIdx    = MatchedIdx;
    Log->MdpOldSrcAddr = MmioRead32 (PipeBase + SSPP_SRC0_ADDR);
    Log->MdpOldSrcSize = MmioRead32 (PipeBase + SSPP_SRC_SIZE);
    Log->MdpOldStride  = MmioRead32 (PipeBase + SSPP_SRC_YSTRIDE0);
    Log->MdpOldFormat  = MmioRead32 (PipeBase + SSPP_SRC_FORMAT);
    Log->MdpOldUnpack  = MmioRead32 (PipeBase + SSPP_SRC_UNPACK_PATTERN);
    Log->MdpNewSrcAddr = NewFbBase;
    Log->MdpNewStride  = Stride;

    MmioWrite32 (PipeBase + SSPP_SRC0_ADDR,          NewFbBase);
    MmioWrite32 (PipeBase + SSPP_SRC_YSTRIDE0,       Stride);
    MmioWrite32 (PipeBase + SSPP_SRC_FORMAT,         MDP5_FORMAT_BGRX8888);
    MmioWrite32 (PipeBase + SSPP_SRC_UNPACK_PATTERN, MDP5_UNPACK_BGRX8888);
    MmioWrite32 (MDP_CTL0_FLUSH,                     FlushBits[MatchedIdx]);
  } else {
    // Record RGB0 snapshot for diagnostics even if unmatched
    UINTN PipeBase     = MDP_BASE + PipeOffsets[0];
    Log->MdpMatched    = 0;
    Log->MdpPipeIdx    = 0xFFFFFFFFU;
    Log->MdpOldSrcAddr = MmioRead32 (PipeBase + SSPP_SRC0_ADDR);
    Log->MdpOldSrcSize = MmioRead32 (PipeBase + SSPP_SRC_SIZE);
    Log->MdpOldStride  = MmioRead32 (PipeBase + SSPP_SRC_YSTRIDE0);
    Log->MdpOldFormat  = MmioRead32 (PipeBase + SSPP_SRC_FORMAT);
    Log->MdpOldUnpack  = MmioRead32 (PipeBase + SSPP_SRC_UNPACK_PATTERN);
    Log->MdpNewSrcAddr = NewFbBase;
    Log->MdpNewStride  = Stride;
  }

  WriteBackInvalidateDataCacheRange (Log, sizeof (J6P_RAM_LOG_HEADER));
}

STATIC
VOID
InitUsbHsHostMode (VOID)
{
  // Keep USB_HS clocks enabled at J6+ nominal 133.33 MHz (GPLL0 / 6)
  MmioWrite32 (GCC_USB_HS_SYSTEM_CFG_RCGR, 0x0000010B);
  MmioOr32    (GCC_USB_HS_SYSTEM_CMD_RCGR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_USB_HS_SYSTEM_CMD_RCGR) & BIT0) == 0) {
      break;
    }
  }
  MmioOr32 (GCC_USB_HS_AHB_CBCR,         BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_USB_HS_AHB_CBCR) & BIT31) == 0) {
      break;
    }
  }
  MmioOr32 (GCC_USB2A_PHY_SLEEP_CBCR,    BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_USB2A_PHY_SLEEP_CBCR) & BIT31) == 0) {
      break;
    }
  }
  MmioOr32 (GCC_USB_HS_PHY_CFG_AHB_CBCR, BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_USB_HS_PHY_CFG_AHB_CBCR) & BIT31) == 0) {
      break;
    }
  }
  MmioOr32 (GCC_USB_HS_SYSTEM_CBCR,      BIT0);
  for (UINTN i = 0; i < 10000; i++) {
    if ((MmioRead32 (GCC_USB_HS_SYSTEM_CBCR) & BIT31) == 0) {
      break;
    }
  }

  MmioAnd32 (USB_HS_USBCMD, ~BIT0);
  MmioOr32  (USB_HS_USBCMD, BIT1);
  for (UINTN i = 0; i < 100000; i++) {
    if ((MmioRead32 (USB_HS_USBCMD) & BIT1) == 0) {
      break;
    }
  }

  MmioWrite32 (USB_HS_USBMODE, 0x00000003); // Host Mode
  MmioOr32    (USB_HS_PORTSC,  BIT12);      // Port Power (PP)
}

STATIC
VOID
InitSafeGpios (VOID)
{
  // NOTE: Do NOT touch panel power/reset GPIOs or LM3632A!
  // On J6+, sec_ts is TDDI/incell sharing power/reset with S6D7AT0B01.
  // Only ensure Touch INT (GPIO 65) is input, bias-disable (Rev06 DTB: tsp_int_active).
  MmioWrite32 (TLMM_GPIO_CFG (65), 0x00000000);
}

VOID
PlatformInitialize (VOID)
{
  InitRamLogBuffer ();
  SwitchMdssPipeTo32bpp ();
  InitUsbHsHostMode ();
  InitSafeGpios ();
}
