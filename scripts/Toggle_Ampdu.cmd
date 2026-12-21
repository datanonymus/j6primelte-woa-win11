@echo off
setlocal enabledelayedexpansion
set "KEY=HKLM\SYSTEM\CurrentControlSet\Services\j6p_wcnss_wifi\Parameters"
set "CUR=0"

for /f "tokens=3" %%A in ('reg query "%KEY%" /v EnableAmpdu 2^>nul ^| findstr /i "EnableAmpdu"') do (
    set "RAW=%%A"
    if /i "!RAW!"=="0x1" set "CUR=1"
    if "!RAW!"=="1" set "CUR=1"
)

if "!CUR!"=="1" (
    set "NEXT=0"
    set "LABEL=OFF (0)"
) else (
    set "NEXT=1"
    set "LABEL=ON (1)"
)

echo Current EnableAmpdu: !CUR!  --^>  Setting EnableAmpdu to !LABEL!
reg add "%KEY%" /v EnableAmpdu /t REG_DWORD /d !NEXT! /f
if errorlevel 1 (
    echo ERROR: Run as Administrator!
    pause
    exit /b 1
)

echo Restarting ACPI\J6PW0001\0...
pnputil /restart-device "ACPI\J6PW0001\0"
timeout /t 4 /nobreak >nul
echo Done. EnableAmpdu is now !LABEL!.
pause
