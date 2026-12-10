@echo off
chcp 65001 >nul
title Enable WoWLAN - ESP32 Wake Bridge

echo ============================================
echo  Enable WiFi Wake (WoWLAN) for ESP32
echo ============================================
echo.
echo This will:
echo   1. Clear the "block wake" flag on the WiFi adapter
echo   2. Enable Wake on Magic Packet / Pattern Match
echo   3. Add the adapter to the wake_armed list
echo   4. Restart the adapter (network drops for a few seconds)
echo.
echo A UAC prompt will appear - click YES.
echo.

powershell -NoProfile -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-NoExit','-File','%~dp0enable-wowlan.ps1'"

echo.
echo If the window did not appear, right-click this file and choose
echo "Run as administrator".
echo.
pause
