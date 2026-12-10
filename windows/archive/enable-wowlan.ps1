# 启用 WiFi 网卡（Intel AC 9461）的 WoWLAN 唤醒
#
# 需要管理员权限。用法：
#   powershell -ExecutionPolicy Bypass -File .\enable-wowlan.ps1
#   powershell -ExecutionPolicy Bypass -File .\enable-wowlan.ps1 -Rollback
#
# 做的三件事：
#   1. 清掉 PnPCapabilities 里的 PDCAP 禁止唤醒位（0x10）
#   2. 写 WakeOnMagicPacket / WakeOnPattern / DeviceSleepOnDisconnect
#   3. powercfg /deviceenablewake 把网卡加入唤醒列表
#   4. 重启网卡使设置生效，并用 DeviceWakeUpEnable 验证

param(
    [switch]$Rollback,
    [string]$AdapterName = "WLAN"
)

$ErrorActionPreference = "Stop"

function Assert-Admin {
    $ok = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
    if (-not $ok) {
        Write-Host "❌ 需要管理员权限" -ForegroundColor Red
        Write-Host "   请右键 PowerShell → 以管理员身份运行" -ForegroundColor Yellow
        exit 1
    }
}

Assert-Admin

$backupFile = Join-Path $PSScriptRoot "backups\wowlan-backup.json"
New-Item -ItemType Directory -Path (Split-Path $backupFile) -Force | Out-Null
$classRoot  = 'SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}'

$adapter = Get-NetAdapter -Name $AdapterName -ErrorAction SilentlyContinue
if (-not $adapter) { throw "找不到网卡: $AdapterName" }

Write-Host "网卡: $($adapter.InterfaceDescription)" -ForegroundColor Cyan
Write-Host "MAC : $($adapter.MacAddress)"
Write-Host "状态: $($adapter.Status) / DeviceWakeUpEnable=$($adapter.DeviceWakeUpEnable)"

# ---------- 定位注册表键 ----------
$targetKey = $null
foreach ($sub in (Get-ChildItem "HKLM:\$classRoot" -ErrorAction SilentlyContinue)) {
    $p = Get-ItemProperty $sub.PSPath -ErrorAction SilentlyContinue
    if ($p.DriverDesc -eq $adapter.InterfaceDescription) { $targetKey = $sub.PSChildName; break }
}
if (-not $targetKey) { throw "找不到驱动注册表键" }
$regPath = "HKLM:\$classRoot\$targetKey"
Write-Host "注册表: $regPath" -ForegroundColor Green

# ---------- 回滚 ----------
if ($Rollback) {
    if (-not (Test-Path $backupFile)) { throw "找不到备份 $backupFile" }
    $backup = Get-Content $backupFile -Raw | ConvertFrom-Json
    foreach ($item in $backup.Values) {
        if ($null -eq $item.Value) {
            Remove-ItemProperty -Path $regPath -Name $item.Name -ErrorAction SilentlyContinue
        } else {
            Set-ItemProperty -Path $regPath -Name $item.Name -Value $item.Value -ErrorAction SilentlyContinue
        }
        Write-Host "  还原 $($item.Name) = $($item.Value)"
    }
    Restart-NetAdapter -Name $AdapterName -Confirm:$false
    powercfg /devicedisablewake $adapter.InterfaceDescription 2>$null
    Write-Host "✅ 已回滚" -ForegroundColor Green
    exit 0
}

# ---------- 备份 ----------
$names = @('PnPCapabilities', '*WakeOnMagicPacket', '*WakeOnPattern',
           '*DeviceSleepOnDisconnect', '*PMARPOffload', '*PMNSOffload')
$snapshot = foreach ($n in $names) {
    [pscustomobject]@{
        Name  = $n
        Value = (Get-ItemProperty -Path $regPath -Name $n -ErrorAction SilentlyContinue).$n
    }
}
[pscustomobject]@{
    Timestamp = (Get-Date).ToString('s')
    Key       = $regPath
    Values    = $snapshot
} | ConvertTo-Json -Depth 5 | Set-Content $backupFile -Encoding UTF8
Write-Host "已备份 -> $backupFile" -ForegroundColor Green

# ---------- 应用 ----------
Write-Host ""
Write-Host "应用设置..." -ForegroundColor Cyan

$pnp = (Get-ItemProperty -Path $regPath -Name 'PnPCapabilities' -ErrorAction SilentlyContinue).PnPCapabilities
if ($null -eq $pnp) {
    Set-ItemProperty -Path $regPath -Name 'PnPCapabilities' -Value 0 -Type DWord
    Write-Host "  PnPCapabilities: 新建 = 0"
} elseif ($pnp -band 0x10) {
    $new = $pnp -band (-bnot 0x10)
    Set-ItemProperty -Path $regPath -Name 'PnPCapabilities' -Value $new -Type DWord
    Write-Host "  PnPCapabilities: $pnp -> $new（清掉 PDCAP 禁止唤醒位）" -ForegroundColor Yellow
} else {
    Write-Host "  PnPCapabilities: $pnp（本就允许）"
}

foreach ($kv in @(
    @{ N = '*WakeOnMagicPacket';         V = '1' },
    @{ N = '*WakeOnPattern';             V = '1' },
    @{ N = '*DeviceSleepOnDisconnect';   V = '0' },
    @{ N = '*PMARPOffload';              V = '1' },
    @{ N = '*PMNSOffload';               V = '1' }
)) {
    try {
        Set-ItemProperty -Path $regPath -Name $kv.N -Value $kv.V -Type String -ErrorAction Stop
        Write-Host "  $($kv.N) = $($kv.V)"
    } catch {
        Write-Host "  $($kv.N) 写入失败" -ForegroundColor DarkGray
    }
}

Write-Host ""
powercfg /deviceenablewake $adapter.InterfaceDescription 2>&1 | Out-Null
Write-Host "powercfg /deviceenablewake 已执行"

# ---------- 重启网卡 ----------
Write-Host ""
Write-Host "重启网卡（会断网几秒）..." -ForegroundColor Cyan
Restart-NetAdapter -Name $AdapterName -Confirm:$false
Start-Sleep -Seconds 4

# ---------- 验证 ----------
Write-Host ""
Write-Host "========== 验证 ==========" -ForegroundColor Cyan

$a2 = Get-NetAdapter -Name $AdapterName
Write-Host "DeviceWakeUpEnable = $($a2.DeviceWakeUpEnable)" -ForegroundColor $(if ($a2.DeviceWakeUpEnable) { 'Green' } else { 'Yellow' })

Write-Host ""
Write-Host "wake_armed 列表："
powercfg /devicequery wake_armed | ForEach-Object { Write-Host "  $_" }

$armed = (powercfg /devicequery wake_armed) -join "`n"
if ($armed -match 'Wireless|Intel') {
    Write-Host ""
    Write-Host "✅ WiFi 网卡已在唤醒列表中！" -ForegroundColor Green
    Write-Host "   下一步：双击 SleepNow.exe 睡眠，然后按 ESP32 的 BOOT 键测试。" -ForegroundColor Green
} else {
    Write-Host ""
    Write-Host "⚠️ 网卡仍未进入唤醒列表" -ForegroundColor Yellow
    Write-Host "   接下来检查 BIOS：开机按 F10 → Advanced → Power Management" -ForegroundColor Yellow
    Write-Host "   找 'Wake on WLAN' / 'Wake on LAN' / 'Power On By PCI-E'，设为 Enabled" -ForegroundColor Yellow
}
