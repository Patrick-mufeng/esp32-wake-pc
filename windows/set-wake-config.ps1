# 一条命令把本机的唤醒配置设成「ESP32 网页按钮可用」状态
#
# 为什么需要它：
#   排查过程中为了隔离唤醒源，WiFi 网卡的 *WakeOnMagicPacket 被关掉了
#   （见 archive\5-isolate-wake-source.ps1）。
#
#   注意：实测证明那个开关**不是**"能不能唤醒"的开关 —— 关着也能被唤醒，
#   真正兜底的是硬件能力位 PDCAP_WAKE_FROM_D3。开关的作用是让驱动注册
#   唤醒归因，这样 powercfg /lastwake 才能记录是谁唤醒了机器。
#   关着的时候 lastwake 会报空/未知，排查起来很痛苦。
#
# 这个脚本做的（幂等，可反复跑）：
#   WiFi 网卡  → *WakeOnMagicPacket=1  *WakeOnPattern=0  + 加入 wake_armed
#   有线网卡   → *WakeOnMagicPacket=1  *WakeOnPattern=0  + 加入 wake_armed
#   WakeOnPattern 关掉的原因：局域网广播会把电脑从睡眠里秒吵醒，
#   而 ESP32 只发魔术包，不需要 pattern 匹配。
#
# 用法（管理员）：
#   powershell -ExecutionPolicy Bypass -File .\set-wake-config.ps1
#   ... -Rollback     还原成运行前
#   ... -Check        只看不改

param(
    [switch]$Rollback,
    [switch]$Check
)

$ErrorActionPreference = "Continue"

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

$backupFile = Join-Path $PSScriptRoot "backups\wake-config-backup.json"
$plan = @(
    # 顺序有意义：先关 pattern 再开 magic
    @{ Key = 'wifi-magic'; AdapterMatch = 'Intel.*Wireless';   Name = '*WakeOnMagicPacket'; Want = '1' },
    @{ Key = 'wifi-pat';   AdapterMatch = 'Intel.*Wireless';   Name = '*WakeOnPattern';     Want = '0' },
    @{ Key = 'eth-magic';  AdapterMatch = 'Realtek PCIe';      Name = '*WakeOnMagicPacket'; Want = '1' },
    @{ Key = 'eth-pat';    AdapterMatch = 'Realtek PCIe';      Name = '*WakeOnPattern';     Want = '0' }
)

function Get-Adapter([string]$match) {
    Get-NetAdapter -ErrorAction SilentlyContinue |
        Where-Object { $_.InterfaceDescription -match $match } |
        Select-Object -First 1
}

# RegistryKeyword 里的 '*' 会被当通配符，可能返回多个对象，
# 这里按精确匹配再取第一个，避免 .RegistryValue 变成数组。
function Get-Val([string]$adapter, [string]$key) {
    $items = Get-NetAdapterAdvancedProperty -Name $adapter -ErrorAction SilentlyContinue |
             Where-Object { $_.RegistryKeyword -like $key }
    $exact = $items | Where-Object { $_.RegistryKeyword -eq $key } | Select-Object -First 1
    if (-not $exact) { $exact = $items | Select-Object -First 1 }
    if ($exact) { return [string]$exact.RegistryValue }
    return '<n/a>'
}

function Show-State {
    Write-Host ""
    Write-Host "--- 当前状态 ---" -ForegroundColor DarkCyan

    $wifi = Get-Adapter 'Intel.*Wireless'
    $eth  = Get-Adapter 'Realtek PCIe'

    if ($wifi) {
        $m = Get-Val $wifi.Name '*WakeOnMagicPacket'
        $p = Get-Val $wifi.Name '*WakeOnPattern'
        $ok = ($m -eq '1' -and $p -eq '0')
        Write-Host ("  WiFi     {0,-10} Magic={1}  Pattern={2}  {3}" -f $wifi.Name, $m, $p,
            $(if ($ok) { 'OK' } else { '<-- 需要修正' })) `
            -ForegroundColor $(if ($ok) { 'Green' } else { 'Yellow' })
    } else {
        Write-Host "  WiFi     未找到 Intel 无线网卡" -ForegroundColor Red
    }

    if ($eth) {
        $m = Get-Val $eth.Name '*WakeOnMagicPacket'
        $p = Get-Val $eth.Name '*WakeOnPattern'
        $ok = ($m -eq '1' -and $p -eq '0')
        Write-Host ("  有线     {0,-10} Magic={1}  Pattern={2}  {3}" -f $eth.Name, $m, $p,
            $(if ($ok) { 'OK' } else { '<-- 需要修正' })) `
            -ForegroundColor $(if ($ok) { 'Green' } else { 'Yellow' })
    } else {
        Write-Host "  有线     未找到 Realtek 网卡" -ForegroundColor Red
    }

    Write-Host ""
    Write-Host "  wake_armed:" -ForegroundColor DarkCyan
    powercfg /devicequery wake_armed | ForEach-Object {
        if ($_.Trim()) { Write-Host "    $_" }
    }
}

Show-State

if ($Check) {
    Write-Host ""
    Write-Host "（-Check 模式，未做任何修改）" -ForegroundColor Cyan
    exit 0
}

if (-not $isAdmin) {
    Write-Host ""
    Write-Host "需要管理员权限。请右键 PowerShell -> 以管理员身份运行，或运行对应 .bat。" -ForegroundColor Red
    Read-Host "按 Enter 退出"
    exit 1
}

# ---------------------------------------------------------------- 回滚
if ($Rollback) {
    if (-not (Test-Path $backupFile)) { throw "找不到备份: $backupFile" }
    $b = Get-Content $backupFile -Raw | ConvertFrom-Json
    foreach ($item in $b) {
        try {
            Set-NetAdapterAdvancedProperty -Name $item.Adapter -RegistryKeyword $item.Key `
                -RegistryValue $item.Value -ErrorAction Stop
            Write-Host "  还原 $($item.Adapter) / $($item.Key) = $($item.Value)"
        } catch {
            Write-Host "  还原失败: $($item.Adapter) / $($item.Key)" -ForegroundColor DarkGray
        }
    }
    Write-Host "已回滚。" -ForegroundColor Green
    exit 0
}

# ---------------------------------------------------------------- 备份
New-Item -ItemType Directory -Path (Split-Path $backupFile) -Force | Out-Null
$snapshot = @()
foreach ($p in $plan) {
    $a = Get-Adapter $p.AdapterMatch
    if (-not $a) { continue }
    $snapshot += [pscustomobject]@{
        Adapter = $a.Name
        Key     = $p.Name
        Value   = (Get-Val $a.Name $p.Name)
    }
}
$snapshot | ConvertTo-Json -Depth 3 | Set-Content $backupFile -Encoding UTF8
Write-Host ""
Write-Host "已备份 -> $backupFile" -ForegroundColor Green

# ---------------------------------------------------------------- 应用
Write-Host ""
Write-Host "--- 应用设置 ---" -ForegroundColor Cyan

foreach ($p in $plan) {
    $a = Get-Adapter $p.AdapterMatch
    if (-not $a) { continue }
    $cur = Get-Val $a.Name $p.Name
    if ($cur -eq '<n/a>') {
        Write-Host ("  {0} / {1}: 驱动未暴露该项，跳过" -f $a.Name, $p.Name) -ForegroundColor DarkGray
        continue
    }
    if ($cur -eq $p.Want) {
        Write-Host ("  {0} / {1}: 已是 {2}" -f $a.Name, $p.Name, $p.Want) -ForegroundColor Green
        continue
    }
    try {
        Set-NetAdapterAdvancedProperty -Name $a.Name -RegistryKeyword $p.Name -RegistryValue $p.Want -ErrorAction Stop
        Write-Host ("  {0} / {1}: {2} -> {3}" -f $a.Name, $p.Name, $cur, $p.Want) -ForegroundColor Yellow
    } catch {
        Write-Host ("  {0} / {1}: 写入失败 - {2}" -f $a.Name, $p.Name, $_.Exception.Message) -ForegroundColor Red
    }
}

# ---------------------------------------------------------------- 加入唤醒列表
# 清掉 PnPCapabilities 的 0x10（PNPCAP_WAKE_FROM_D3 禁止位）
$classRoot = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}'
Write-Host ""
Write-Host "--- 唤醒列表 ---" -ForegroundColor Cyan

foreach ($match in @('Intel.*Wireless', 'Realtek PCIe')) {
    $a = Get-Adapter $match
    if (-not $a) { continue }

    foreach ($sub in (Get-ChildItem $classRoot -ErrorAction SilentlyContinue)) {
        $pr = Get-ItemProperty $sub.PSPath -ErrorAction SilentlyContinue
        if ($pr.DriverDesc -ne $a.InterfaceDescription) { continue }
        $val = $pr.PnPCapabilities
        if ($null -ne $val -and ($val -band 0x10)) {
            $new = $val -band (-bnot 0x10)
            try {
                Set-ItemProperty -Path $sub.PSPath -Name 'PnPCapabilities' -Value $new -Type DWord -ErrorAction Stop
                Write-Host ("  {0}: PnPCapabilities {1} -> {2}（清掉禁止唤醒位）" -f $a.Name, $val, $new) -ForegroundColor Yellow
            } catch {
                Write-Host ("  {0}: PnPCapabilities 写入失败" -f $a.Name) -ForegroundColor Red
            }
        }
        break
    }

    powercfg /deviceenablewake $a.InterfaceDescription 2>&1 | Out-Null
    $a2 = Get-NetAdapter -Name $a.Name -ErrorAction SilentlyContinue
    Write-Host ("  {0}: DeviceWakeUpEnable = {1}" -f $a.Name, $a2.DeviceWakeUpEnable) `
        -ForegroundColor $(if ($a2.DeviceWakeUpEnable) { 'Green' } else { 'Yellow' })
}

Write-Host ""
Show-State

Write-Host ""
Write-Host "==================== 下一步 ====================" -ForegroundColor Cyan
Write-Host "  1. 确认 ESP32 在线:  .\verify-wake.ps1"
Write-Host "  2. 双击 sleep-tool\bin\SleepNow.exe 让电脑睡下"
Write-Host "  3. 手机打开 http://192.168.1.50/ 点大按钮"
Write-Host "     页面会显示实时发包进度和电脑是否已上线"
Write-Host ""
Write-Host "  说明：实测 WLAN 处于 Disconnected 时也能被魔术包唤醒，" -ForegroundColor DarkGray
Write-Host "        所以有线在用、WiFi 断开的情况下本方案照样有效。" -ForegroundColor DarkGray
Write-Host "        开启 WakeOnMagicPacket 的收益是让 powercfg /lastwake" -ForegroundColor DarkGray
Write-Host "        能正常记录唤醒源，便于排查。" -ForegroundColor DarkGray
Write-Host ""
Write-Host "  回滚: .\set-wake-config.ps1 -Rollback" -ForegroundColor DarkGray
