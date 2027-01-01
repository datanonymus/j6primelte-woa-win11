<#
.SYNOPSIS
    Read-only S2MU005 diagnostic decoder for Samsung Galaxy J6+ (j6p_battery.sys)
.DESCRIPTION
    Enumerates the Battery device interface {72631e54-78a4-11d0-bcf7-00aa00b7b32a},
    issues IOCTL_J6P_BATT_DIAG_READ (0x00226000) to j6p_battery.sys, and decodes
    the 24 charger/MUIC registers (0x3D) plus 3 fuel-gauge 16-bit registers (0x3B).
.PARAMETER Watch
    Continuously poll and print live register snapshots.
.PARAMETER IntervalSec
    Polling interval in seconds when -Watch is specified (default: 2).
#>
[CmdletBinding()]
param(
    [switch]$Watch,
    [int]$IntervalSec = 2
)

$ErrorActionPreference = 'Stop'

$csharpSource = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

public static class J6pBattDiagNative
{
    public static readonly Guid GUID_DEVICE_BATTERY = new Guid("72631e54-78a4-11d0-bcf7-00aa00b7b32a");
    public const uint IOCTL_J6P_BATT_DIAG_READ = 0x00226000;

    private const uint DIGCF_PRESENT         = 0x00000002;
    private const uint DIGCF_DEVICEINTERFACE = 0x00000010;
    private const uint GENERIC_READ          = 0x80000000;
    private const uint FILE_SHARE_READ       = 0x00000001;
    private const uint FILE_SHARE_WRITE      = 0x00000002;
    private const uint OPEN_EXISTING         = 3;
    private const uint ERROR_NO_MORE_ITEMS   = 259;

    private static readonly IntPtr INVALID_HANDLE_VALUE = new IntPtr(-1);

    [StructLayout(LayoutKind.Sequential)]
    private struct SP_DEVICE_INTERFACE_DATA
    {
        public uint cbSize;
        public Guid InterfaceClassGuid;
        public uint Flags;
        public IntPtr Reserved;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct J6pBattDiagData
    {
        public uint Version;
        public uint AckMask;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 24)]
        public byte[] Regs;
        public ushort RawVbat;
        public ushort RawCur;
        public ushort RawSoc;
        public ushort Reserved;
    }

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr SetupDiGetClassDevsW(
        ref Guid ClassGuid,
        string Enumerator,
        IntPtr hwndParent,
        uint Flags);

    [DllImport("setupapi.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetupDiEnumDeviceInterfaces(
        IntPtr DeviceInfoSet,
        IntPtr DeviceInfoData,
        ref Guid InterfaceClassGuid,
        uint MemberIndex,
        ref SP_DEVICE_INTERFACE_DATA DeviceInterfaceData);

    [DllImport("setupapi.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetupDiGetDeviceInterfaceDetailW(
        IntPtr DeviceInfoSet,
        ref SP_DEVICE_INTERFACE_DATA DeviceInterfaceData,
        IntPtr DeviceInterfaceDetailData,
        uint DeviceInterfaceDetailDataSize,
        out uint RequiredSize,
        IntPtr DeviceInfoData);

    [DllImport("setupapi.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetupDiDestroyDeviceInfoList(IntPtr DeviceInfoSet);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateFileW(
        string lpFileName,
        uint dwDesiredAccess,
        uint dwShareMode,
        IntPtr lpSecurityAttributes,
        uint dwCreationDisposition,
        uint dwFlagsAndAttributes,
        IntPtr hTemplateFile);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DeviceIoControl(
        IntPtr hDevice,
        uint dwIoControlCode,
        IntPtr lpInBuffer,
        uint nInBufferSize,
        IntPtr lpOutBuffer,
        uint nOutBufferSize,
        out uint lpBytesReturned,
        IntPtr lpOverlapped);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CloseHandle(IntPtr hObject);

    public static string[] FindBatteryInterfaces()
    {
        List<string> paths = new List<string>();
        Guid guid = GUID_DEVICE_BATTERY;
        IntPtr infoSet = SetupDiGetClassDevsW(ref guid, null, IntPtr.Zero, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (infoSet == INVALID_HANDLE_VALUE)
            throw new InvalidOperationException("SetupDiGetClassDevsW failed: Win32 " + Marshal.GetLastWin32Error());

        try
        {
            uint index = 0;
            while (true)
            {
                SP_DEVICE_INTERFACE_DATA ifData = new SP_DEVICE_INTERFACE_DATA();
                ifData.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVICE_INTERFACE_DATA));
                if (!SetupDiEnumDeviceInterfaces(infoSet, IntPtr.Zero, ref guid, index, ref ifData))
                {
                    int err = Marshal.GetLastWin32Error();
                    if (err == ERROR_NO_MORE_ITEMS)
                        break;
                    throw new InvalidOperationException("SetupDiEnumDeviceInterfaces failed: Win32 " + err);
                }

                uint reqSize = 0;
                SetupDiGetDeviceInterfaceDetailW(infoSet, ref ifData, IntPtr.Zero, 0, out reqSize, IntPtr.Zero);
                if (reqSize >= 8)
                {
                    IntPtr detailBuf = Marshal.AllocHGlobal((int)reqSize);
                    try
                    {
                        Marshal.WriteInt32(detailBuf, IntPtr.Size == 8 ? 8 : 6);
                        uint unused = 0;
                        if (SetupDiGetDeviceInterfaceDetailW(infoSet, ref ifData, detailBuf, reqSize, out unused, IntPtr.Zero))
                        {
                            string devPath = Marshal.PtrToStringUni(new IntPtr(detailBuf.ToInt64() + 4));
                            if (!string.IsNullOrEmpty(devPath))
                                paths.Add(devPath);
                        }
                    }
                    finally
                    {
                        Marshal.FreeHGlobal(detailBuf);
                    }
                }
                index++;
            }
        }
        finally
        {
            SetupDiDestroyDeviceInfoList(infoSet);
        }
        return paths.ToArray();
    }

    public static J6pBattDiagData ReadSnapshot(out string matchedPath)
    {
        string[] paths = FindBatteryInterfaces();
        if (paths.Length == 0)
            throw new InvalidOperationException("No active Battery device interface ({72631e54-78a4-11d0-bcf7-00aa00b7b32a}) found.");

        int outSize = Marshal.SizeOf(typeof(J6pBattDiagData));
        if (outSize != 40)
            throw new InvalidOperationException("Unexpected J6pBattDiagData size: " + outSize);

        List<string> errors = new List<string>();
        foreach (string p in paths)
        {
            IntPtr h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);
            if (h == INVALID_HANDLE_VALUE)
            {
                errors.Add(p + ": open err=" + Marshal.GetLastWin32Error());
                continue;
            }
            IntPtr outBuf = Marshal.AllocHGlobal(outSize);
            try
            {
                uint returned = 0;
                if (DeviceIoControl(h, IOCTL_J6P_BATT_DIAG_READ, IntPtr.Zero, 0, outBuf, (uint)outSize, out returned, IntPtr.Zero))
                {
                    if (returned == 40)
                    {
                        J6pBattDiagData data = (J6pBattDiagData)Marshal.PtrToStructure(outBuf, typeof(J6pBattDiagData));
                        if (data.Version == 1)
                        {
                            matchedPath = p;
                            return data;
                        }
                        errors.Add(p + ": unexpected Version=" + data.Version);
                    }
                    else
                    {
                        errors.Add(p + ": short read=" + returned);
                    }
                }
                else
                {
                    errors.Add(p + ": ioctl err=" + Marshal.GetLastWin32Error());
                }
            }
            finally
            {
                Marshal.FreeHGlobal(outBuf);
                CloseHandle(h);
            }
        }

        throw new InvalidOperationException("IOCTL_J6P_BATT_DIAG_READ (0x00226000) not supported or failed on all battery interfaces:\n  " + string.Join("\n  ", errors.ToArray()));
    }
}
'@

if (-not ('J6pBattDiagNative' -as [type])) {
    Add-Type -TypeDefinition $csharpSource -Language CSharp
}

$script:RegAddrs = @(
    0x00, 0x04, 0x05, 0x08, 0x09, 0x0A, 0x0B, 0x0C,
    0x0E, 0x0F, 0x10, 0x12, 0x13, 0x14, 0x15, 0x16,
    0x19, 0x1A, 0x1D, 0x49, 0x4A, 0xB2, 0xB5, 0xB8
)

function Format-FlagList {
    param([int]$Value, [hashtable]$BitMap)
    $hits = @()
    foreach ($bit in ($BitMap.Keys | Sort-Object)) {
        if (($Value -band (1 -shl $bit)) -ne 0) {
            $hits += $BitMap[$bit]
        }
    }
    if ($hits.Count -eq 0) { return 'none' }
    return ($hits -join '|')
}

function Show-Snapshot {
    $matched = ''
    $d = [J6pBattDiagNative]::ReadSnapshot([ref]$matched)

    $r = @{}
    for ($i = 0; $i -lt $script:RegAddrs.Count; $i++) {
        $r[$script:RegAddrs[$i]] = [int]$d.Regs[$i]
    }
    $ack = [uint32]$d.AckMask

    # Fuel gauge (0x3B) conversions matching j6p_battery.c & s2mu005_fuelgauge.c
    $rawVbat = [uint32]$d.RawVbat
    $rawCur  = if ($d.RawCur -ge 0x8000) { [int]$d.RawCur - 0x10000 } else { [int]$d.RawCur }
    $rawSoc  = if ($d.RawSoc -ge 0x8000) { [int]$d.RawSoc - 0x10000 } else { [int]$d.RawSoc }
    $vbatMv  = [uint32](($rawVbat * 1000) -shr 13)
    $curMa   = [int]((-($rawCur * 1000)) -shr 12)
    $pwrMw   = [int][math]::Round(($curMa * [double]$vbatMv) / 1000.0)
    $socX10  = if ($rawSoc -le 0) { 0 } else { [int](($rawSoc * 1000) -shr 14) }
    if ($socX10 -gt 1000) { $socX10 = 1000 }
    $socPct  = '{0:F1}' -f ($socX10 / 10.0)

    # Decode 0x00 SC_INT
    $scIntMap = @{ 0='DET_BAT'; 1='BAT'; 2='IVR'; 3='EVENT'; 4='CHG'; 5='VMID'; 6='WCIN'; 7='VBUS' }
    $scIntStr = Format-FlagList -Value $r[0x00] -BitMap $scIntMap

    # Decode 0x04/0x05 MUIC INT1/2
    $mInt1Map = @{ 0='ATTACH'; 1='DETACH'; 2='KP'; 3='LKP'; 4='LKR'; 5='RID_CHG' }
    $mInt2Map = @{ 0='VBUS_ON'; 1='RSVD_ATT'; 2='ADC_CHG'; 3='STUCK'; 4='STUCKRCV'; 5='MHDL'; 6='AV_CHG'; 7='VBUS_OFF' }

    # Decode 0x08 CHG_STATUS0
    $st0 = $r[0x08]
    $chgStateCode = $st0 -band 0x0F
    $chgStateStr = switch ($chgStateCode) {
        0x00 { 'OFF' }
        0x02 { 'PRE_CHARGE' }
        0x03 { 'COOL_CHARGE' }
        0x04 { 'CC' }
        0x05 { 'CV' }
        0x06 { 'DONE_FLAG' }
        0x07 { 'TOP_OFF' }
        0x08 { 'DONE' }
        0x0F { 'INPUT_INVALID' }
        default { "UNKNOWN(0x{0:X})" -f $chgStateCode }
    }
    $st0Flags = @()
    if ($st0 -band 0x80) { $st0Flags += 'VBUS_OK' }
    if ($st0 -band 0x40) { $st0Flags += 'WCIN_OK' }
    if ($st0 -band 0x20) { $st0Flags += 'VMID_OK' }
    if ($st0 -band 0x10) { $st0Flags += 'CHG_OK' }
    $st0FlagStr = if ($st0Flags.Count -gt 0) { $st0Flags -join '|' } else { 'none' }

    # Decode 0x09 CHG_STATUS1 (VBUS_OVP[6:4], DET_BAT[7])
    $st1 = $r[0x09]
    $detBat = if ($st1 -band 0x80) { 1 } else { 0 }
    $vbusSt = ($st1 -shr 4) -band 0x07
    $vbusHealth = switch ($vbusSt) {
        0x02 { 'OVP' }
        0x03 { 'GOOD' }
        0x05 { 'GOOD' }
        default { "UVLO/OTHER(0x$vbusSt)" }
    }

    # Decode 0x0A CHG_STATUS2 (BAT_STATUS[6:4])
    $st2 = $r[0x0A]
    $batSt = ($st2 -shr 4) -band 0x07
    $batStStr = switch ($batSt) {
        0 { 'BAT_OVP_DET' }
        1 { 'BAT_SELF_DISCHG' }
        2 { 'LOW_BAT_IN_CHG' }
        5 { 'COOL_CHARGE_DET' }
        6 { 'FAST_CHARGE_DET' }
        7 { 'BAT_VOL_DET' }
        default { "0x$batSt" }
    }

    # Decode 0x0B CHG_STATUS3 (EVENT[3:0])
    $st3 = $r[0x0B]
    $evCode = $st3 -band 0x0F
    $st3Str = switch ($evCode) {
        0 { 'OK' }
        1 { 'THERMAL_SHUTDOWN' }
        2 { 'THERMAL_FOLDBACK' }
        3 { 'VSYS_OVER_VOVP' }
        4 { 'VSYS_OVER_VUVLO' }
        5 { 'WDT_SUSPENSION' }
        6 { 'WDT_AP_RESET' }
        default { "0x{0:X}" -f $evCode }
    }

    # Decode 0x0C CHG_STATUS4 (IVR bit1 = 0x02)
    $st4 = $r[0x0C]
    $ivrActive = if ($st4 -band 0x02) { 'ACTIVE' } else { 'inactive' }

    # Decode 0x0E CHG_CTRL0 (OP_MODE[2:0], EN_CHG[4])
    $c0 = $r[0x0E]
    $opMode = $c0 -band 0x07
    $opModeStr = switch ($opMode) {
        0 { 'CHARGER_OFF' }
        1 { 'BUCK' }
        2 { 'CHG' }
        3 { 'CHG(0x3)' }
        4 { 'OTG' }
        5 { 'TX' }
        6 { 'OTG_BST(0x6)' }
        default { "0x$opMode" }
    }
    $enChg = if ($c0 -band 0x10) { 1 } else { 0 }

    # Limits & timers
    $mivrMv  = 4200 + ((($r[0x0F] -shr 4) -band 0x07) * 100)
    $iinCode = $r[0x10] -band 0x3F
    $iinMa   = $iinCode * 50 + 100
    $coolRaw = $r[0x14] -band 0x3F
    if ($coolRaw -gt 0x33) { $coolRaw = 0x33 }
    $coolMa  = if ($coolRaw -eq 0) { 100 } else { ($coolRaw - 1) * 50 + 100 }
    $fastRaw = $r[0x15] -band 0x3F
    if ($fastRaw -gt 0x33) { $fastRaw = 0x33 }
    $fastMa  = if ($fastRaw -eq 0) { 100 } else { ($fastRaw - 1) * 50 + 100 }
    $vbatReg = (($r[0x16] -shr 1) -band 0x3F) * 10 + 3900
    $wdtBits = $r[0x1A] -band 0x03
    $wdtStr  = switch ($wdtBits) { 1 { 'OFF' } 2 { 'ON' } default { "0x$wdtBits" } }
    $mivrEn  = if ($r[0x1A] -band 0x80) { 1 } else { 0 }

    # MUIC & OTG
    $adcVal = $r[0x49] -band 0x1F
    $adcStr = switch ($adcVal) { 0x00 { 'GND(OTG)' } 0x1F { 'OPEN' } default { "0x{0:02X}" -f $adcVal } }
    $dev1Map = @{ 0='AUDIO_1'; 1='AUDIO_2/LANHUB'; 2='USB(SDP)'; 3='UART'; 4='T1_T2_CHG'; 5='CDP'; 6='DCP'; 7='USB_OTG' }
    $dev1Str = Format-FlagList -Value $r[0x4A] -BitMap $dev1Map
    $c1      = $r[0xB2]
    $c1Note  = if ($c1 -eq 0xDF) { 'RESET_DEFAULT(0xDF!)' } else { "AUTO_SW=$(if ($c1 -band 0x04) {1} else {0}) INT_MASK=$(if ($c1 -band 0x01) {1} else {0})" }
    $sw      = $r[0xB5]
    $dmSw    = ($sw -shr 5) -band 0x07
    $dpSw    = ($sw -shr 2) -band 0x07
    $swStr   = if ($dmSw -eq 1 -and $dpSw -eq 1) { 'USB' } elseif ($dmSw -eq 2 -and $dpSw -eq 2) { 'UART' } elseif ($dmSw -eq 0 -and $dpSw -eq 0) { 'OPEN' } else { "DM=$dmSw/DP=$dpSw" }
    $oneshot = if ($r[0xB8] -band 0x04) { 'ONESHOT' } else { 'CONTINUOUS' }

    # OTG cluster
    $c4       = $r[0x12]
    $otgScp   = if ($c4 -band 0x20) { 'OFF' } else { 'ON' }
    $ocpSwOff = if ($c4 -band 0x10) { 1 } else { 0 }
    $ocpLim   = ($c4 -shr 2) -band 0x03
    $vmidRaw  = $r[0x13] -band 0x1F
    $oscBst   = ($r[0x19] -shr 5) -band 0x03
    $tEnOtg   = ($r[0x1D] -shr 2) -band 0x03

    $now = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    Write-Host "=== S2MU005 Live Diag @ $now ===" -ForegroundColor Cyan
    Write-Host ("Interface : {0}" -f $matched)
    Write-Host ("Version   : {0} | AckMask: 0x{1:X7} (0x3D={2}/24, 0x3B={3}/3)" -f $d.Version, $ack, `
        ([convert]::ToString(($ack -band 0xFFFFFF), 2).Replace('0','').Length), `
        ([convert]::ToString((($ack -shr 24) -band 0x7), 2).Replace('0','').Length))
    Write-Host ""
    Write-Host "[Fuel Gauge 0x3B]" -ForegroundColor Yellow
    Write-Host ("  Vbat    : {0} mV (raw=0x{1:X4})" -f $vbatMv, $d.RawVbat)
    Write-Host ("  Current : {0:+#;-#;0} mA | Power: {1:+#;-#;0} mW (raw=0x{2:X4})" -f $curMa, $pwrMw, $d.RawCur)
    Write-Host ("  SOC     : {0}% (raw=0x{1:X4})" -f $socPct, $d.RawSoc)
    Write-Host ""
    Write-Host "[Charger Status 0x3D]" -ForegroundColor Yellow
    Write-Host ("  0x0E OP_MODE   : 0x{0:X2} -> mode={1}, EN_CHG={2}" -f $c0, $opModeStr, $enChg)
    Write-Host ("  0x08 ST0       : 0x{0:X2} -> {1} | {2}" -f $st0, $chgStateStr, $st0FlagStr)
    Write-Host ("  0x09 ST1       : 0x{0:X2} -> DET_BAT={1}, VBUS_HEALTH={2} (raw=0x{3})" -f $st1, $detBat, $vbusHealth, $vbusSt)
    Write-Host ("  0x0A ST2       : 0x{0:X2} -> BAT_STATUS={1}" -f $st2, $batStStr)
    Write-Host ("  0x0B ST3/FAULT : 0x{0:X2} -> {1}" -f $st3, $st3Str)
    Write-Host ("  0x0C ST4/IVR   : 0x{0:X2} -> IVR={1}" -f $st4, $ivrActive)
    Write-Host ("  0x00 SC_INT    : 0x{0:X2} -> {1}" -f $r[0x00], $scIntStr)
    Write-Host ("  0x04/05 MINT   : 0x{0:X2} ({1}) / 0x{2:X2} ({3})" -f $r[0x04], (Format-FlagList $r[0x04] $mInt1Map), $r[0x05], (Format-FlagList $r[0x05] $mInt2Map))
    Write-Host ""
    Write-Host "[Charger Limits & Timers 0x3D]" -ForegroundColor Yellow
    Write-Host ("  0x0F MIVR      : 0x{0:X2} -> {1} mV" -f $r[0x0F], $mivrMv)
    Write-Host ("  0x10 IIN_LIMIT : 0x{0:X2} -> {1} mA" -f $r[0x10], $iinMa)
    Write-Host ("  0x14 COOL_CHG  : 0x{0:X2} -> {1} mA" -f $r[0x14], $coolMa)
    Write-Host ("  0x15 FAST_CHG  : 0x{0:X2} -> {1} mA" -f $r[0x15], $fastMa)
    Write-Host ("  0x16 VBAT_REG  : 0x{0:X2} -> {1} mV" -f $r[0x16], $vbatReg)
    Write-Host ("  0x1A WDT/MIVR  : 0x{0:X2} -> WDT={1}, MIVR_EN={2}" -f $r[0x1A], $wdtStr, $mivrEn)
    Write-Host ""
    Write-Host "[MUIC & OTG Cluster 0x3D]" -ForegroundColor Yellow
    Write-Host ("  0x49 ADC       : 0x{0:X2} -> {1}" -f $r[0x49], $adcStr)
    Write-Host ("  0x4A DEV_TYPE1 : 0x{0:X2} -> {1}" -f $r[0x4A], $dev1Str)
    Write-Host ("  0xB2 MUIC_C1   : 0x{0:X2} -> {1}" -f $c1, $c1Note)
    Write-Host ("  0xB5 SW_CTRL   : 0x{0:X2} -> {1}" -f $sw, $swStr)
    Write-Host ("  0xB8 MUIC_C3   : 0x{0:X2} -> ADC_MODE={1}" -f $r[0xB8], $oneshot)
    Write-Host ("  0x12 OTG_CTRL4 : 0x{0:X2} -> SCP={1}, OCP_SW_OFF={2}, SET_OTG_OCP={3}" -f $c4, $otgScp, $ocpSwOff, $ocpLim)
    Write-Host ("  0x13 VMID_BST  : 0x{0:X2} -> vmid_bst_raw=0x{1:X2}" -f $r[0x13], $vmidRaw)
    Write-Host ("  0x19 OSC_BST   : 0x{0:X2} -> osc_bst={1}" -f $r[0x19], $oscBst)
    Write-Host ("  0x1D T_EN_OTG  : 0x{0:X2} -> t_en_otg={1}" -f $r[0x1D], $tEnOtg)
    Write-Host ""
    if (($ack -band 0x08000000) -ne 0) {
        $smRaw       = [int]$d.Reserved
        $drvStateVal = $smRaw -band 0x0F
        $faultVal    = ($smRaw -shr 4) -band 0x0F
        $otgToggles  = ($smRaw -shr 8) -band 0x0F
        $writeErrs   = ($smRaw -shr 12) -band 0x0F
        $drvStateStr = switch ($drvStateVal) {
            0 { 'IDLE' }
            1 { 'OTG' }
            2 { 'CHG_DCP' }
            3 { 'CHG_CDP' }
            4 { 'CHG_SDP' }
            5 { 'FAULT_COOLDOWN' }
            6 { 'SHUTDOWN' }
            default { "UNKNOWN($drvStateVal)" }
        }
        $faultStr = switch ($faultVal) {
            0 { 'NONE' }
            1 { 'DETACH_ADC' }
            2 { 'ST3_FAULT' }
            3 { 'VBUS_UNEXPECTED' }
            4 { 'VMID_DROP' }
            5 { 'OPMODE_LOST' }
            6 { 'I2C_WRITE_ERR' }
            7 { 'WHITELIST_DENY' }
            default { "UNKNOWN($faultVal)" }
        }
        Write-Host "[OTG / Charger Power State Machine]" -ForegroundColor Yellow
        Write-Host ("  DriverState    : {0} ({1})" -f $drvStateStr, $drvStateVal)
        Write-Host ("  LastFault      : {0} ({1})" -f $faultStr, $faultVal)
        Write-Host ("  OtgToggleCount : {0} (mod 16)" -f $otgToggles)
        Write-Host ("  WriteErrCount  : {0} (sat 15)" -f $writeErrs)
        Write-Host ("  Raw Reserved   : 0x{0:X4}" -f $smRaw)
        Write-Host ""
    }
    $pairs = for ($i = 0; $i -lt $script:RegAddrs.Count; $i++) { '{0:X2}={1:X2}' -f $script:RegAddrs[$i], $d.Regs[$i] }
    Write-Host ("Raw 0x3D: {0}" -f ($pairs -join ' '))
}

if ($Watch) {
    if ($IntervalSec -lt 1) { $IntervalSec = 1 }
    while ($true) {
        Show-Snapshot
        Write-Host ("--- waiting {0}s (Ctrl+C to stop) ---`n" -f $IntervalSec) -ForegroundColor DarkGray
        Start-Sleep -Seconds $IntervalSec
    }
} else {
    Show-Snapshot
}
