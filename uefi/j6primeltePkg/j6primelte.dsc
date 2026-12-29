##
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME                  = j6primelte
  PLATFORM_GUID                  = 6A10F610-6C91-4B27-A5D3-8F1C2E4B7A90
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/j6primeltePkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = j6primeltePkg/j6primelte.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0

!include MSM8917Pkg/MSM8917Pkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # DDR Memory (3 GB: 0x40000000 - 0xFFFFFFFF)
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x40000000

  #
  # UEFI Stack (right after FD @ 0x9A000000 size 0x200000)
  #
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0x9A200000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Samsung"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"Galaxy J6+"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"SM-J610F"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"j6primelte"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"MSM8917"

  #
  # Simple Frame Buffer (720x1480 @ 32-bit BGRX8888, relocated to 0xA9000000 5MB)
  #
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|720
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|1480
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferDelay|0

  #
  # Keep Stage-1/2 logging verbose even for quick diagnostics
  #
  gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x2F
  gEfiMdePkgTokenSpaceGuid.PcdDebugPrintErrorLevel|0x8007EE0F

[LibraryClasses]
  #
  # Override SEC for J6+ MDP5 relocation + RAM log init
  #
  PlatformSecLib|j6primeltePkg/Library/PlatformSecLib/PlatformSecLib.inf

  #
  # Stage-1 Debug Logger: RAM Ring Buffer (0xA9500000) + FB Console (0xA9000000)
  #
  SerialPortLib|j6primeltePkg/Library/RamFbSerialPortLib/RamFbSerialPortLib.inf
  DebugLib|MdePkg/Library/BaseDebugLibSerialPort/BaseDebugLibSerialPort.inf

  #
  # Memory Libraries
  #
  MemoryMapLib|j6primeltePkg/Library/MemoryMapLib/MemoryMapLib.inf

  #
  # Input Libraries (Vol+ = GPIO 127, Power/Vol- = PM8937 PON)
  #
  KeypadDeviceLib|j6primeltePkg/Library/KeypadDeviceLib/KeypadDeviceLib.inf

  #
  # SMBIOS Processor Speed (1.40 GHz / 19 MHz external clock)
  #
  SmBiosTableLib|j6primeltePkg/Library/SmBiosTableLib/SmBiosTableLib.inf

[LibraryClasses.common.DXE_DRIVER]
  ResetSystemLib|MdeModulePkg/Library/DxeResetSystemLib/DxeResetSystemLib.inf

[LibraryClasses.common.UEFI_APPLICATION]
  ResetSystemLib|MdeModulePkg/Library/DxeResetSystemLib/DxeResetSystemLib.inf

[LibraryClasses.common.DXE_RUNTIME_DRIVER]
  # Never link RamFbSerialPortLib into runtime drivers (0xA9000000/0xA9500000 are unmapped in Windows)
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
  SerialPortLib|MdePkg/Library/BaseSerialPortLibNull/BaseSerialPortLibNull.inf
  HwResetSystemLib|j6primeltePkg/Library/ResetSystemLib/ResetSystemLib.inf

[Components]
  #
  # ACPI Tables
  #
  j6primelte/AcpiTables.inf

  #
  # Storage (J6+-clean SDHCI without riva RPM/BQ25601 calls)
  #
  j6primeltePkg/Drivers/J6pSdhciDxe/J6pSdhciDxe.inf

  #
  # Stage-2 Logger (\mu_uefi.log on ESP) + sec_ts read-only probe
  #
  j6primeltePkg/Drivers/EfiLogFlushDxe/EfiLogFlushDxe.inf

  #
  # Chặng B1: Non-fatal AArch64 WCNSS Pronto PIL Handoff
  #
  j6primeltePkg/Drivers/J6pWcnssDxe/J6pWcnssDxe.inf

  #
  # Phase 5B-1: Opt-in non-fatal ADSP PIL + SMD apr_audio_svc + APR AVCS smoke probe
  #
  j6primeltePkg/Drivers/J6pAdspDxe/J6pAdspDxe.inf

  #
  # Input
  #
  SiliciumPkg/Drivers/KeypadDxe/KeypadDxe.inf
  SiliciumPkg/Drivers/KeypadDeviceDxe/KeypadDeviceDxe.inf
