@echo off
chcp 65001 >nul
rem 在桌面创建睡眠快捷方式（调用同名 .ps1）
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0create-desktop-shortcut.ps1"
echo.
pause
