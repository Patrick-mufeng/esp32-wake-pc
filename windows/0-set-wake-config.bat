@echo off
chcp 65001 >nul
title ESP32 Wake - 一键配置唤醒（需管理员）

echo ============================================================
echo  把本机唤醒配置设成「ESP32 网页按钮可用」状态
echo ============================================================
echo.
echo   WiFi 网卡 : 开启魔术包唤醒 / 关闭广播模式唤醒
echo   有线网卡  : 开启魔术包唤醒 / 关闭广播模式唤醒
echo   两块网卡都加入 wake_armed 唤醒列表
echo.
echo  会备份当前值到 backups\wake-config-backup.json
echo  可随时用 set-wake-config.ps1 -Rollback 还原
echo.
echo  将弹出 UAC，请点「是」。
echo.

powershell -NoProfile -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-NoExit','-File','%~dp0set-wake-config.ps1'"

echo.
echo 如果没看到新窗口，右键本文件 -> 以管理员身份运行。
pause
