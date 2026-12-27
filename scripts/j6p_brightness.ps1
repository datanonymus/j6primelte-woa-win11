<#
.SYNOPSIS
    Samsung Galaxy J6+ (SM-J610F / j6primelte) LCD Backlight Utility (TI LM3632A)
.DESCRIPTION
    Communicates with \\.\J6pBacklight (j6p_backlight.sys) via DeviceIoControl.
    - No arguments: opens a compact WinForms slider GUI (5%..100%) with quick buttons.
    - -Get: prints current Percent, Raw11, and read-only LM3632A registers (0x02/0x03/0x04/0x05/0x09/0x0A).
    - -Set <5..100>: sets brightness by percentage and prints readback confirmation.
    - -Raw <64..2047>: sets brightness by raw 11-bit value (kernel clamped [64..2047]).
#>
[CmdletBinding()]
param(
    [switch]$Get,
    [int]$Set = -1,
    [int]$Raw = -1
)

$ErrorActionPreference = 'Stop'

$csharpSource = @'
using System;
using System.Runtime.InteropServices;

public static class J6pBacklightNative
{
    public const string DevicePath = @"\\.\J6pBacklight";
    public const uint GENERIC_READ  = 0x80000000;
    public const uint GENERIC_WRITE = 0x40000000;
    public const uint FILE_SHARE_READ  = 1;
    public const uint FILE_SHARE_WRITE = 2;
    public const uint OPEN_EXISTING = 3;

    public const uint IOCTL_J6P_BL_GET = 0x00222000;
    public const uint IOCTL_J6P_BL_SET = 0x00222004;

    public const uint MODE_PERCENT = 0;
    public const uint MODE_RAW11   = 1;

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct J6pBlInfo
    {
        public uint Percent;
        public uint Raw11;
        public byte Reg02;
        public byte Reg03;
        public byte Reg04;
        public byte Reg05;
        public byte Reg09;
        public byte Reg0A;
        public byte Reserved0;
        public byte Reserved1;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    public struct J6pBlSetReq
    {
        public uint Mode;
        public uint Value;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr CreateFileW(
        string lpFileName,
        uint dwDesiredAccess,
        uint dwShareMode,
        IntPtr lpSecurityAttributes,
        uint dwCreationDisposition,
        uint dwFlagsAndAttributes,
        IntPtr hTemplateFile);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static extern bool DeviceIoControl(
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
    public static extern bool CloseHandle(IntPtr hObject);

    private static readonly IntPtr INVALID_HANDLE_VALUE = new IntPtr(-1);

    private static string DescribeWin32Error(int err)
    {
        if (err == 2)
            return "ERROR_FILE_NOT_FOUND (2): j6p_backlight.sys chưa được cài hoặc chưa khởi chạy (thiếu ACPI\\J6PL0001).";
        if (err == 5)
            return "ERROR_ACCESS_DENIED (5): Không đủ quyền truy cập \\\\.\\J6pBacklight. Hãy chạy PowerShell bằng quyền Administrator.";
        return string.Format("Win32 error {0} (0x{0:X8})", err);
    }

    public static J6pBlInfo GetBrightness()
    {
        IntPtr h = CreateFileW(DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);
        if (h == INVALID_HANDLE_VALUE)
            throw new InvalidOperationException(DescribeWin32Error(Marshal.GetLastWin32Error()));

        int outSize = Marshal.SizeOf(typeof(J6pBlInfo));
        IntPtr outBuf = Marshal.AllocHGlobal(outSize);
        try
        {
            uint returned = 0;
            bool ok = DeviceIoControl(h, IOCTL_J6P_BL_GET, IntPtr.Zero, 0, outBuf, (uint)outSize, out returned, IntPtr.Zero);
            if (!ok)
                throw new InvalidOperationException("IOCTL_J6P_BL_GET thất bại: " + DescribeWin32Error(Marshal.GetLastWin32Error()));
            if (returned < (uint)outSize)
                throw new InvalidOperationException("IOCTL_J6P_BL_GET trả về thiếu dữ liệu: " + returned + " bytes.");
            return (J6pBlInfo)Marshal.PtrToStructure(outBuf, typeof(J6pBlInfo));
        }
        finally
        {
            Marshal.FreeHGlobal(outBuf);
            CloseHandle(h);
        }
    }

    public static J6pBlInfo SetBrightness(uint mode, uint value)
    {
        IntPtr h = CreateFileW(DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, IntPtr.Zero, OPEN_EXISTING, 0, IntPtr.Zero);
        if (h == INVALID_HANDLE_VALUE)
            throw new InvalidOperationException(DescribeWin32Error(Marshal.GetLastWin32Error()));

        int inSize  = Marshal.SizeOf(typeof(J6pBlSetReq));
        int outSize = Marshal.SizeOf(typeof(J6pBlInfo));
        IntPtr inBuf  = Marshal.AllocHGlobal(inSize);
        IntPtr outBuf = Marshal.AllocHGlobal(outSize);
        try
        {
            J6pBlSetReq req = new J6pBlSetReq();
            req.Mode = mode;
            req.Value = value;
            Marshal.StructureToPtr(req, inBuf, false);

            uint returned = 0;
            bool ok = DeviceIoControl(h, IOCTL_J6P_BL_SET, inBuf, (uint)inSize, outBuf, (uint)outSize, out returned, IntPtr.Zero);
            if (!ok)
                throw new InvalidOperationException("IOCTL_J6P_BL_SET thất bại: " + DescribeWin32Error(Marshal.GetLastWin32Error()));
            if (returned < (uint)outSize)
                throw new InvalidOperationException("IOCTL_J6P_BL_SET trả về thiếu dữ liệu: " + returned + " bytes.");
            return (J6pBlInfo)Marshal.PtrToStructure(outBuf, typeof(J6pBlInfo));
        }
        finally
        {
            Marshal.FreeHGlobal(inBuf);
            Marshal.FreeHGlobal(outBuf);
            CloseHandle(h);
        }
    }
}
'@

if (-not ('J6pBacklightNative' -as [type])) {
    Add-Type -TypeDefinition $csharpSource -Language CSharp
}

function Format-BlInfo {
    param([J6pBacklightNative+J6pBlInfo]$Info)
    return ("Brightness: {0}% | Raw11: {1} (0x{1:X3}) | LM3632A r02=0x{2:X2} r03=0x{3:X2} r04=0x{4:X2} r05=0x{5:X2} r09=0x{6:X2} r0A=0x{7:X2}" -f `
        $Info.Percent, $Info.Raw11, $Info.Reg02, $Info.Reg03, $Info.Reg04, $Info.Reg05, $Info.Reg09, $Info.Reg0A)
}

if ($Set -ge 0 -and $Raw -ge 0) {
    throw "Chỉ truyền -Set hoặc -Raw, không dùng đồng thời cả hai."
}

if ($Get -and $Set -lt 0 -and $Raw -lt 0) {
    $info = [J6pBacklightNative]::GetBrightness()
    Write-Output (Format-BlInfo -Info $info)
    exit 0
}

if ($Set -ge 0) {
    $clampedPct = [Math]::Max(5, [Math]::Min(100, $Set))
    $info = [J6pBacklightNative]::SetBrightness([J6pBacklightNative]::MODE_PERCENT, [uint32]$clampedPct)
    Write-Output ("Applied {0}% -> {1}" -f $clampedPct, (Format-BlInfo -Info $info))
    exit 0
}

if ($Raw -ge 0) {
    $clampedRaw = [Math]::Max(64, [Math]::Min(2047, $Raw))
    $info = [J6pBacklightNative]::SetBrightness([J6pBacklightNative]::MODE_RAW11, [uint32]$clampedRaw)
    Write-Output ("Applied raw11={0} -> {1}" -f $clampedRaw, (Format-BlInfo -Info $info))
    exit 0
}

# Default: compact WinForms GUI
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

$initial = $null
try {
    $initial = [J6pBacklightNative]::GetBrightness()
} catch {
    [System.Windows.Forms.MessageBox]::Show(
        $_.Exception.Message,
        'J6+ Backlight (LM3632A)',
        [System.Windows.Forms.MessageBoxButtons]::OK,
        [System.Windows.Forms.MessageBoxIcon]::Error
    ) | Out-Null
    exit 1
}

$form = New-Object System.Windows.Forms.Form
$form.Text = 'J6+ Backlight (LM3632A)'
$form.ClientSize = New-Object System.Drawing.Size(360, 155)
$form.FormBorderStyle = [System.Windows.Forms.FormBorderStyle]::FixedDialog
$form.MaximizeBox = $false
$form.MinimizeBox = $true
$form.StartPosition = [System.Windows.Forms.FormStartPosition]::CenterScreen
$form.TopMost = $true

$lblTitle = New-Object System.Windows.Forms.Label
$lblTitle.Location = New-Object System.Drawing.Point(16, 12)
$lblTitle.Size = New-Object System.Drawing.Size(328, 22)
$lblTitle.Font = New-Object System.Drawing.Font('Segoe UI', 10, [System.Drawing.FontStyle]::Bold)
$lblTitle.Text = ("Độ sáng: {0}%  (Raw11: {1} / 0x{1:X3})" -f $initial.Percent, $initial.Raw11)
$form.Controls.Add($lblTitle)

$slider = New-Object System.Windows.Forms.TrackBar
$slider.Location = New-Object System.Drawing.Point(12, 40)
$slider.Size = New-Object System.Drawing.Size(336, 45)
$slider.Minimum = 5
$slider.Maximum = 100
$slider.TickFrequency = 5
$slider.SmallChange = 1
$slider.LargeChange = 5
$slider.Value = [Math]::Max(5, [Math]::Min(100, [int]$initial.Percent))
$form.Controls.Add($slider)

$lblStatus = New-Object System.Windows.Forms.Label
$lblStatus.Location = New-Object System.Drawing.Point(16, 126)
$lblStatus.Size = New-Object System.Drawing.Size(328, 20)
$lblStatus.Font = New-Object System.Drawing.Font('Segoe UI', 8)
$lblStatus.ForeColor = [System.Drawing.Color]::DimGray
$lblStatus.Text = ("r02=0x{0:X2}  r03=0x{1:X2}  r04=0x{2:X2}  r05=0x{3:X2}  r09=0x{4:X2}  r0A=0x{5:X2}" -f `
    $initial.Reg02, $initial.Reg03, $initial.Reg04, $initial.Reg05, $initial.Reg09, $initial.Reg0A)
$form.Controls.Add($lblStatus)

$script:updatingUi = $false

$applyPercent = {
    param([int]$pct)
    if ($script:updatingUi) { return }
    $target = [Math]::Max(5, [Math]::Min(100, $pct))
    try {
        $rb = [J6pBacklightNative]::SetBrightness([J6pBacklightNative]::MODE_PERCENT, [uint32]$target)
        $script:updatingUi = $true
        $slider.Value = [Math]::Max(5, [Math]::Min(100, [int]$rb.Percent))
        $lblTitle.Text = ("Độ sáng: {0}%  (Raw11: {1} / 0x{1:X3})" -f $rb.Percent, $rb.Raw11)
        $lblStatus.Text = ("r02=0x{0:X2}  r03=0x{1:X2}  r04=0x{2:X2}  r05=0x{3:X2}  r09=0x{4:X2}  r0A=0x{5:X2}" -f `
            $rb.Reg02, $rb.Reg03, $rb.Reg04, $rb.Reg05, $rb.Reg09, $rb.Reg0A)
    } catch {
        $lblStatus.Text = "Lỗi: " + $_.Exception.Message
    } finally {
        $script:updatingUi = $false
    }
}

$presets = @(20, 50, 80, 100)
$btnX = 16
foreach ($p in $presets) {
    $btn = New-Object System.Windows.Forms.Button
    $btn.Location = New-Object System.Drawing.Point($btnX, 88)
    $btn.Size = New-Object System.Drawing.Size(74, 28)
    $btn.Text = "$p%"
    $btn.Tag = $p
    $btn.Add_Click({
        param($sender, $e)
        & $applyPercent ([int]$sender.Tag)
    })
    $form.Controls.Add($btn)
    $btnX += 84
}

# Attach ValueChanged only after initial read-only sync so opening the GUI never alters brightness.
$slider.Add_ValueChanged({
    & $applyPercent ([int]$slider.Value)
})

[void]$form.ShowDialog()
