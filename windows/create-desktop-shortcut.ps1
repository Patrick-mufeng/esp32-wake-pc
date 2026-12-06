# 在桌面创建睡眠相关的快捷方式
#
# 用法：powershell -ExecutionPolicy Bypass -File .\create-desktop-shortcut.ps1
#
# 创建三个快捷方式：
#   Sleep.lnk        弹窗选择（立即 / 5-60 分钟预设 / 自定义分钟）
#   Sleep 5min.lnk   直接 5 分钟倒计时
#   Sleep 30min.lnk  直接 30 分钟倒计时

$ErrorActionPreference = "Stop"

$here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$target = Join-Path $here "..\sleep-tool\bin\SleepNow.exe"
$icon   = Join-Path $here "..\sleep-tool\moon.ico"

$target = [System.IO.Path]::GetFullPath($target)
$icon   = [System.IO.Path]::GetFullPath($icon)

if (-not (Test-Path $target)) {
    Write-Host "找不到 SleepNow.exe: $target" -ForegroundColor Red
    Write-Host "先跑 sleep-tool\build.bat 编译" -ForegroundColor Yellow
    exit 1
}

$desktop = [Environment]::GetFolderPath('Desktop')
$ws = New-Object -ComObject WScript.Shell

function New-SleepLink {
    param(
        [Parameter(Mandatory)][string]$FileName,
        [string]$Arguments = "",
        [Parameter(Mandatory)][string]$Description
    )

    $path = Join-Path $desktop $FileName
    $sc = $ws.CreateShortcut($path)
    $sc.TargetPath       = $target
    $sc.Arguments        = $Arguments
    $sc.IconLocation     = $icon
    $sc.WorkingDirectory = Split-Path $target
    $sc.Description      = $Description
    $sc.Save()

    if (Test-Path $path) {
        Write-Host ("  已创建: " + $FileName) -ForegroundColor Green
    } else {
        Write-Host ("  失败: " + $FileName) -ForegroundColor Red
    }
}

Write-Host "目标程序: $target"
Write-Host ""

New-SleepLink -FileName "Sleep.lnk"        -Description "睡眠（立即或定时）"
New-SleepLink -FileName "Sleep 5min.lnk"   -Arguments "5m"  -Description "5 分钟后睡眠"
New-SleepLink -FileName "Sleep 30min.lnk"  -Arguments "30m" -Description "30 分钟后睡眠"

Write-Host ""
Write-Host "桌面已就绪。双击 Sleep.lnk 可选立即或定时。" -ForegroundColor Cyan
