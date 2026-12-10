# 烧录 ESP32 固件
#
# 用 PlatformIO 编译并上传（必须）。改完 config.h 后重跑本脚本即可。
#
# 用法：
#   .\flash.ps1 -Port COM3
#
# 找不到串口号？设备管理器 -> 端口(COM 和 LPT)，找 CH340 那个。

param(
    [Parameter(Mandatory = $true)]
    [string]$Port,

    [int]$Baud = 921600
)

$ErrorActionPreference = "Stop"

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $here
$projectDir = Join-Path $root "firmware"
$envName = "esp32dev-wol"

# ---------- 找可用的 PlatformIO ----------
# 本机 PlatformIO 装在 Python 3.13 下；默认的 python 是 3.14（没有 platformio），
# 所以把 3.13 排在前面，省掉一次无谓的失败尝试。
function Find-PlatformIO {
    $candidates = @(
        @{ Exe = "C:\Program Files\Python313\python.exe"; Args = @("-m", "platformio") },
        @{ Exe = "python";  Args = @("-m", "platformio") },
        @{ Exe = "py";      Args = @("-3", "-m", "platformio") },
        @{ Exe = "pio";     Args = @() }
    )
    foreach ($c in $candidates) {
        if ($c.Exe -like "*\*" -and -not (Test-Path $c.Exe)) { continue }
        try {
            $out = & $c.Exe @($c.Args + "--version") 2>$null
            if ($LASTEXITCODE -eq 0 -and $out -match "PlatformIO") {
                return $c
            }
        } catch { }
    }
    return $null
}

$pio = Find-PlatformIO

if ($pio) {
    Write-Host "使用 PlatformIO 编译并上传 -> $Port" -ForegroundColor Cyan

    & $pio.Exe @($pio.Args + @(
        "run", "-e", $envName, "-d", $projectDir,
        "-t", "upload", "--upload-port", $Port
    ))

    if ($LASTEXITCODE -eq 0) {
        Write-Host "完成。固件已写入。" -ForegroundColor Green
    } else {
        Write-Host "上传失败。检查 COM 口、驱动（CH340/CP2102）、USB 线是否支持数据。" -ForegroundColor Red
        exit $LASTEXITCODE
    }
    exit 0
}

# ---------- 没装 PlatformIO ----------
# 早先这里有个「回退到 esptool + 预编译 bin」的分支，但预编译固件里
# 烧死了编译时的 WiFi/MAC/IP 配置，对别人没用（自己的设备配置也不该入库）。
# 所以现在明确要求装 PlatformIO —— 任何改配置的人都必须先编译。
Write-Host ""
Write-Host "未找到 PlatformIO。本项目只支持通过 PlatformIO 编译烧录。" -ForegroundColor Yellow
Write-Host ""
Write-Host "为什么不用预编译固件：" -ForegroundColor DarkGray
Write-Host "  固件里写死了 WiFi 密码、网卡 MAC、目标 IP，" -ForegroundColor DarkGray
Write-Host "  这些值每个人都不一样，必须自己编译。" -ForegroundColor DarkGray
Write-Host ""
Write-Host "安装（任选其一）：" -ForegroundColor Cyan
Write-Host "  1) pip install platformio"
Write-Host "  2) VS Code + PlatformIO 插件（图形界面，更简单）"
Write-Host ""
Write-Host "装好后改 firmware/include/config.h，再重跑本脚本。" -ForegroundColor Cyan
exit 1
