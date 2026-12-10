@echo off
chcp 65001 >nul
title ESP32 WoL - Step 2: test wake
cd /d "%~dp0"

echo ============================================================
echo  ESP32 Wake - Step 2: end-to-end test
echo ============================================================
echo.
echo This will REALLY put the PC to sleep.
echo A failsafe timer wakes it after 90s even if WoL fails.
echo.
echo Make sure Step 1 succeeded and ESP32 is powered on.
echo.
echo A UAC prompt will appear - click YES.
echo.

powershell -NoProfile -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-NoExit','-File','%~dp02-test-wol.ps1'"

echo.
pause
