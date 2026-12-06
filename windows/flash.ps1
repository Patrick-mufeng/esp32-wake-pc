# 烧录 ESP32 固件（当前只有一套：WoL + Web 控制台）
#
# 自动选择烧录方式：
#   1) 装了 PlatformIO → 编译 + 上传（推荐，改完 config.h 用它）
#   2) 没装 → 用 esptool 烧 prebuilt/esp32dev-wol.bin
#
# 用法：
#   .\flash.ps1 -Port COM3
#
# 注意：改完 firmware\include\config.h 后必须用 PlatformIO 重新编译，
#       prebuilt 里的 bin 不会自动更新。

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

# ---------- 回退：esptool + 预编译 bin ----------
Write-Host "未找到 PlatformIO，改用 esptool 烧预编译固件" -ForegroundColor Yellow

$bin = Join-Path $projectDir "prebuilt\esp32dev-wol.bin"
if (-not (Test-Path $bin)) {
    throw "固件不存在: $bin"
}

python -m esptool version 2>$null | Out-Null
if ($LASTEXITCODE -ne 0) {
    Write-Host ""
    Write-Host "缺少 esptool。任选其一：" -ForegroundColor Yellow
    Write-Host "  1) pip install esptool"
    Write-Host "  2) pip install platformio   （然后重跑本脚本，会自动走编译上传）"
    exit 1
}

Write-Host "烧录 -> $Port"
Write-Host "文件: $bin"

# ESP32-WROOM-32：app 从 0x10000 开始
python -m esptool --chip esp32 --port $Port --baud $Baud `
    --before default_reset --after hard_reset `
    write_flash -z --flash_mode dio --flash_freq 40m --flash_size detect `
    0x10000 $bin

if ($LASTEXITCODE -eq 0) {
    Write-Host "完成。按 RST 键或断电重上电启动。" -ForegroundColor Green
} else {
    Write-Host "烧录失败，检查串口号/驱动。" -ForegroundColor Red
    exit $LASTEXITCODE
}
