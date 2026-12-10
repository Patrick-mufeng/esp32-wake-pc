@echo off
chcp 65001 >nul
title ESP32 WoL - Step 4: fix black screen after wake
cd /d "%~dp0"

echo ============================================================
echo  Step 4: fix "fan spins but screen stays black" after wake
echo ============================================================
echo.
echo Applies 3 fixes:
echo   [1] Disable hybrid sleep
echo   [2] Disable fast startup
echo   [3] Keep GPU powered during S3
echo.
echo Also reports if a virtual display adapter needs manual handling.
echo All changes are backed up and reversible with -Rollback.
echo.
echo A UAC prompt will appear - click YES.
echo.

powershell -NoProfile -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-NoExit','-File','%~dp04-fix-display-wake.ps1'"

echo.
pause
