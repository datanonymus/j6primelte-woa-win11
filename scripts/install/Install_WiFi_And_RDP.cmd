@echo off
setlocal EnableExtensions
title Galaxy J6+ Wi-Fi (WCN3610 ARM64) + RDP Installer

:: Auto-elevate to Administrator
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Requesting Administrator privileges...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

set "STAGE=C:\J6P_Stage\wifi"
set "LOG=C:\J6P_Stage\wifi_diag.txt"
if not exist "C:\J6P_Stage" mkdir "C:\J6P_Stage"

echo ================================================================ > "%LOG%"
echo  Galaxy J6+ Wi-Fi + RDP Diagnostic Log (%DATE% %TIME%) >> "%LOG%"
echo ================================================================ >> "%LOG%"

echo [1/5] Installing j6p_wcnss_wifi.inf via pnputil...
echo. >> "%LOG%"
echo === [1/5] pnputil /add-driver === >> "%LOG%"
pnputil /add-driver "%STAGE%\j6p_wcnss_wifi.inf" /install >> "%LOG%" 2>&1
echo pnputil exit code: %ERRORLEVEL% >> "%LOG%"
pnputil /scan-devices >> "%LOG%" 2>&1
timeout /t 2 /nobreak >nul

echo === Setting EnableAmpdu=1 and applying MAC from mac.info === >> "%LOG%"
reg add "HKLM\SYSTEM\CurrentControlSet\Services\j6p_wcnss_wifi\Parameters" /v EnableAmpdu /t REG_DWORD /d 1 /f >> "%LOG%" 2>&1

powershell -NoProfile -ExecutionPolicy Bypass -Command "$f='C:\J6P_Stage\wifi\mac.info'; if (Test-Path -LiteralPath $f) { $raw=(Get-Content -LiteralPath $f -Raw -ErrorAction SilentlyContinue); $mac=($raw -replace '[^0-9A-Fa-f]','').ToUpperInvariant(); if ($mac -match '^[0-9A-F]{12}$') { $cls='HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}'; Get-ChildItem -LiteralPath $cls -ErrorAction SilentlyContinue | Where-Object { $_.PSChildName -match '^0\d{3}$' } | ForEach-Object { $mid=(Get-ItemProperty -LiteralPath $_.PSPath -Name MatchingDeviceId -ErrorAction SilentlyContinue).MatchingDeviceId; if ($mid -like '*J6PW0001*') { Set-ItemProperty -LiteralPath $_.PSPath -Name NetworkAddress -Value $mac -Type String; Write-Output ('Applied NetworkAddress=' + $mac + ' to ' + $_.PSChildName) } } } else { Write-Output ('SKIP invalid mac.info: ' + $mac) } } else { Write-Output 'INFO: mac.info not present (driver will use UEFI handoff MAC).' }" >> "%LOG%" 2>&1

pnputil /restart-device "ACPI\J6PW0001\0" >> "%LOG%" 2>&1
timeout /t 3 /nobreak >nul

echo [2/5] Enabling Remote Desktop (RDP), Firewall (all profiles), and EnableAmpdu=1...
echo. >> "%LOG%"
echo === [2/5] RDP + Firewall + EnableAmpdu === >> "%LOG%"
reg add "HKLM\SYSTEM\CurrentControlSet\Services\j6p_wcnss_wifi\Parameters" /v EnableAmpdu /t REG_DWORD /d 1 /f >> "%LOG%" 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server" /v fDenyTSConnections /t REG_DWORD /d 0 /f >> "%LOG%" 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations\RDP-Tcp" /v UserAuthentication /t REG_DWORD /d 0 /f >> "%LOG%" 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Lsa" /v LimitBlankPasswordUse /t REG_DWORD /d 0 /f >> "%LOG%" 2>&1
netsh advfirewall firewall set rule group="remote desktop" new enable=Yes >> "%LOG%" 2>&1
netsh advfirewall firewall delete rule name="J6P RDP TCP 3389" >nul 2>&1
netsh advfirewall firewall delete rule name="J6P RDP UDP 3389" >nul 2>&1
netsh advfirewall firewall add rule name="J6P RDP TCP 3389" dir=in action=allow protocol=TCP localport=3389 profile=any enable=yes >> "%LOG%" 2>&1
netsh advfirewall firewall add rule name="J6P RDP UDP 3389" dir=in action=allow protocol=UDP localport=3389 profile=any enable=yes >> "%LOG%" 2>&1
sc config WlanSvc start= auto >> "%LOG%" 2>&1
sc config TermService start= auto >> "%LOG%" 2>&1
net start WlanSvc >> "%LOG%" 2>&1
net stop TermService /y >nul 2>&1
net start TermService >> "%LOG%" 2>&1

echo [3/5] Installing J6+ Brightness Tray utility (if staged)...
echo. >> "%LOG%"
echo === [3/5] Brightness Tray === >> "%LOG%"
call :InstallTrayIfPresent

echo [4/5] Collecting native diagnostics...
echo. >> "%LOG%"
echo === [4/5] pnputil /enum-devices ACPI\J6PW0001\0 === >> "%LOG%"
pnputil /enum-devices /instanceid "ACPI\J6PW0001\0" /properties >> "%LOG%" 2>&1

echo. >> "%LOG%"
echo === pnputil /enum-devices /class Net === >> "%LOG%"
pnputil /enum-devices /class Net >> "%LOG%" 2>&1

echo. >> "%LOG%"
echo === sc query j6p_wcnss_wifi / WlanSvc / TermService === >> "%LOG%"
sc query j6p_wcnss_wifi >> "%LOG%" 2>&1
sc query WlanSvc >> "%LOG%" 2>&1
sc query TermService >> "%LOG%" 2>&1

echo. >> "%LOG%"
echo === netsh wlan show interfaces === >> "%LOG%"
netsh wlan show interfaces >> "%LOG%" 2>&1

echo. >> "%LOG%"
echo === netsh wlan show networks === >> "%LOG%"
netsh wlan show networks >> "%LOG%" 2>&1

echo. >> "%LOG%"
echo === netstat :3389 === >> "%LOG%"
netstat -ano | findstr :3389 >> "%LOG%" 2>&1

echo. >> "%LOG%"
echo === ipconfig /all === >> "%LOG%"
ipconfig /all >> "%LOG%" 2>&1

echo.
echo ================================================================
echo  RDP Ready! Use mstsc.exe from PC with IPv4 below:
echo ================================================================
ipconfig | findstr /i "IPv4"
echo.
echo  Port 3389 status:
netstat -ano | findstr :3389
echo ================================================================
echo [5/5] Done! Opening %LOG% in Notepad...
start "" notepad.exe "%LOG%"
pause
exit /b 0

:InstallTrayIfPresent
set "TRAY_PS1=C:\J6P_Install\post_install\install_brightness_tray.ps1"
if exist "%TRAY_PS1%" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%TRAY_PS1%" >> "%LOG%" 2>&1
    set "TRAY_RC=%ERRORLEVEL%"
    echo install_brightness_tray.ps1 exit code: %TRAY_RC% >> "%LOG%"
    if "%TRAY_RC%"=="0" (
        echo   OK: Brightness tray installed ^(RC=%TRAY_RC%^)
    ) else (
        echo   WARNING: Brightness tray installer returned RC=%TRAY_RC% (see %LOG%).
    )
) else (
    echo INFO: %TRAY_PS1% not present; skipping brightness tray install. >> "%LOG%"
    echo   INFO: Brightness tray not staged; skipping.
)
exit /b 0
