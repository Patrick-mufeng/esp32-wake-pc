# 检查本机的睡眠 / 唤醒能力
# 用法：右键 → 使用 PowerShell 运行；或在终端执行 powershell -ExecutionPolicy Bypass -File .\check-wake-capability.ps1
# 不需要管理员权限

$ErrorActionPreference = 'SilentlyContinue'

function Section($title) {
    Write-Host ""
    Write-Host ("=" * 60) -ForegroundColor Cyan
    Write-Host $title -ForegroundColor Cyan
    Write-Host ("=" * 60) -ForegroundColor Cyan
}

Section "1. 系统支持的睡眠状态"
powercfg /a

Section "2. 当前能唤醒电脑的设备（wake_armed）"
powercfg /devicequery wake_armed

Section "3. 驱动声称可被编程唤醒的设备（wake_programmable）"
powercfg /devicequery wake_programmable

Section "4. 最近一次唤醒来源"
powercfg /lastwake

Section "5. 机箱/笔记本型号"
Get-CimInstance Win32_ComputerSystem | Select-Object Manufacturer, Model | Format-List

Section "6. 网卡信息"
Get-NetAdapter | Select-Object Name, InterfaceDescription, Status, MacAddress |
    Format-Table -AutoSize

Section "7. 快速启动状态（HiberbootEnabled）"
Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' |
    Select-Object HiberbootEnabled | Format-List

Section "8. 唤醒定时器策略"
powercfg /q SCHEME_CURRENT SUB_SLEEP RTCWAKE

Write-Host ""
Write-Host "提示：如果某设备想在睡眠时唤醒电脑，必须出现在第 2 节列表里。" -ForegroundColor Yellow
