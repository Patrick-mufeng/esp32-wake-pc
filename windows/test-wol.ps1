# Step 2（修正版）: 端到端测试 WoL
#
# 相比上一版的修正：
#   1. 不再用 rundll32（参数不可靠，会变成休眠）—— 改用 SleepNow.exe 直接调 API
#   2. 睡前把 WakeOnPattern 临时关掉，避免局域网广播把机器"吵醒"（1 秒就醒的元凶）
#   3. 明确的兜底定时器 + 自动清理
#   4. 记录精确时间，和事件日志对齐
#
# 用法（管理员）：powershell -ExecutionPolicy Bypass -File .\2-test-wol.ps1

param(
    [string]$EspIp = "192.168.1.50",
    [int]$FailsafeSeconds = 90
)

$ErrorActionPreference = "Continue"

function Assert-Admin {
    $ok = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
    if (-not $ok) { Write-Host "Need admin." -ForegroundColor Red; Read-Host; exit 1 }
}
Assert-Admin

$root = Split-Path -Parent $PSScriptRoot
$sleepExe = Join-Path $root "sleep-tool\bin\SleepNow.exe"
if (-not (Test-Path $sleepExe)) {
    Write-Host "SleepNow.exe not found: $sleepExe" -ForegroundColor Red
    Read-Host; exit 1
}

$logDir = Join-Path $PSScriptRoot "logs"
New-Item -ItemType Directory -Path $logDir -Force | Out-Null
$logFile = Join-Path $logDir (("wol-test-{0}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss')))
function Log([string]$m) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $m
    Write-Host $line
    Add-Content -Path $logFile -Value $line -Encoding UTF8
}

$adapter = Get-NetAdapter | Where-Object { $_.InterfaceDescription -match 'Realtek PCIe' } | Select-Object -First 1
if (-not $adapter) { Write-Host "Realtek adapter not found." -ForegroundColor Red; Read-Host; exit 1 }
$name = $adapter.Name

Clear-Host
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host " ESP32 Wake-on-LAN test (fixed version)" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

Log "=== BEFORE ==="
Log "Adapter : $($adapter.InterfaceDescription)"
Log "MAC     : $($adapter.MacAddress)"
Log "Link    : $($adapter.Status) / $($adapter.LinkSpeed)"
Log "SleepExe: $sleepExe"

$armed = (powercfg /devicequery wake_armed) -join ' | '
Log "wake_armed: $armed"
if ($armed -notmatch 'Realtek') {
    Write-Host ""
    Write-Host "Ethernet not armed. Run 1-enable-ethernet-wol.bat first." -ForegroundColor Yellow
    Read-Host; exit 1
}

# ---------------------------------------------------------------- 关掉 pattern wake
Write-Host ""
Write-Host "--- Disabling WakeOnPattern (LAN broadcast was causing 1s wake) ---" -ForegroundColor Cyan
$patBefore = (Get-NetAdapterAdvancedProperty -Name $name -RegistryKeyword '*WakeOnPattern' -ErrorAction SilentlyContinue).RegistryValue
if ($patBefore -eq '0') {
    Log "WakeOnPattern already 0"
} else {
    try {
        Set-NetAdapterAdvancedProperty -Name $name -RegistryKeyword '*WakeOnPattern' -RegistryValue '0' -ErrorAction Stop
        Log "WakeOnPattern: $patBefore -> 0"
    } catch {
        Log "WakeOnPattern change failed: $($_.Exception.Message)"
    }
}

# ---------------------------------------------------------------- 清掉 PnPCapabilities 的 D3 禁用位
# PnPCapabilities = 8 表示 PNPCAP_NO_D3_SUPPORT，会禁用 D3，而 WoL 依赖 D3 唤醒
Write-Host ""
Write-Host "--- Checking PnPCapabilities (bit 0x8 blocks D3 = breaks WoL) ---" -ForegroundColor Cyan
$classRoot = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}'
foreach ($sub in (Get-ChildItem $classRoot -ErrorAction SilentlyContinue)) {
    $pp = Get-ItemProperty $sub.PSPath -ErrorAction SilentlyContinue
    if ($pp.DriverDesc -ne $adapter.InterfaceDescription) { continue }
    $val = $pp.PnPCapabilities
    if ($null -eq $val) {
        Log "PnPCapabilities: not set (OK)"
    } elseif ($val -band 0x8) {
        $newVal = $val -band (-bnot 0x8)
        try {
            Set-ItemProperty -Path $sub.PSPath -Name 'PnPCapabilities' -Value $newVal -Type DWord -ErrorAction Stop
            Log "PnPCapabilities: $val -> $newVal  (cleared NO_D3_SUPPORT bit)"
        } catch {
            Log "PnPCapabilities: could not clear bit 0x8 ($val) - $($_.Exception.Message)"
        }
    } else {
        Log "PnPCapabilities: $val (bit 0x8 not set, OK)"
    }
}

# ---------------------------------------------------------------- ESP32 检查（带重试，失败不中断）
Write-Host ""
$espOk = $false
for ($i = 1; $i -le 3; $i++) {
    try {
        $r = Invoke-WebRequest -Uri "http://$EspIp/stats" -TimeoutSec 6 -UseBasicParsing
        Log "ESP32 (try $i): $($r.Content)"
        $espOk = $true
        break
    } catch {
        Log "ESP32 try $i failed: $($_.Exception.Message)"
        Start-Sleep -Seconds 2
    }
}

if (-not $espOk) {
    Write-Host ""
    Write-Host "WARNING: ESP32 web endpoint not responding." -ForegroundColor Yellow
    Write-Host "         Ping check:" -ForegroundColor Yellow
    $ping = Test-Connection -ComputerName $EspIp -Count 2 -Quiet -ErrorAction SilentlyContinue
    Write-Host "         ping = $ping" -ForegroundColor Yellow
    Write-Host ""
    Write-Host "         Continuing anyway. If ping works, the packets will be sent" -ForegroundColor Yellow
    Write-Host "         by ESP32 up to its 2-second wake burst window." -ForegroundColor Yellow
    Write-Host ""
    Log "ESP32 web unreachable, ping=$ping, continuing"
}

# 关键：让 ESP32 "延迟 N 秒后开始发"
# 真实场景 = 电脑先睡熟，然后再唤醒。所以必须先延迟，不能入睡前就开火。
# 上一版在睡前就持续发包，导致刚进 S3 第一秒就被打醒，测不出真实效果。
$delaySec = 30
$loopSec  = 25

if ($espOk) {
    Log "Arming ESP32: delay=${delaySec}s then loop=${loopSec}s"
    $ok = $false
    for ($i = 1; $i -le 3; $i++) {
        try {
            $r = Invoke-WebRequest -Uri ("http://{0}/wake?delay={1}&for={2}" -f $EspIp, $delaySec, $loopSec) `
                 -Method POST -TimeoutSec 8 -UseBasicParsing
            Log "  ESP32 armed: $($r.Content)"
            $ok = $true
            break
        } catch {
            Log "  attempt $i failed: $($_.Exception.Message)"
            Start-Sleep -Seconds 2
        }
    }
    if (-not $ok) {
        Log "WARNING: could not arm ESP32"
        Write-Host "Could not arm ESP32 with delay." -ForegroundColor Yellow
        Write-Host ""
        $cont = Read-Host "Continue anyway? (y/N)"
        if ($cont -ne 'y') { Read-Host "Press Enter to exit"; exit 0 }
    }
}

# ---------------------------------------------------------------- 兜底定时器
Write-Host ""
$taskName = "WolTestFailsafe"
schtasks /Delete /TN $taskName /F 2>$null | Out-Null

$wakeTime = (Get-Date).AddSeconds($FailsafeSeconds)
$xmlPath = Join-Path $env:TEMP "wol-failsafe.xml"
$xml = @"
<?xml version="1.0" encoding="UTF-16"?>
<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <RegistrationInfo><Description>WoL test failsafe wake</Description></RegistrationInfo>
  <Triggers>
    <TimeTrigger>
      <StartBoundary>$($wakeTime.ToString('yyyy-MM-ddTHH:mm:ss'))</StartBoundary>
      <Enabled>true</Enabled>
    </TimeTrigger>
  </Triggers>
  <Principals>
    <Principal id="Author">
      <UserId>S-1-5-18</UserId>
      <RunLevel>HighestAvailable</RunLevel>
    </Principal>
  </Principals>
  <Settings>
    <WakeToRun>true</WakeToRun>
    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
    <ExecutionTimeLimit>PT1M</ExecutionTimeLimit>
  </Settings>
  <Actions Context="Author"><Exec><Command>cmd.exe</Command><Arguments>/c exit</Arguments></Exec></Actions>
</Task>
"@
$xml | Set-Content -Path $xmlPath -Encoding Unicode
schtasks /Create /TN $taskName /XML $xmlPath /F 2>&1 | Out-Null
Log "Failsafe timer set for $($wakeTime.ToString('HH:mm:ss'))"

# ---------------------------------------------------------------- 触发 ESP32
# 注意：不在这里再触发一次，否则会立刻发包、破坏延迟逻辑

Write-Host ""
Write-Host "============================================================" -ForegroundColor Yellow
Write-Host " Sleeping in 3 seconds via SleepNow.exe (real S3 sleep)" -ForegroundColor Yellow
Write-Host " Failsafe wake at $($wakeTime.ToString('HH:mm:ss')) ($FailsafeSeconds s)" -ForegroundColor Yellow
Write-Host " ESP32 will fire in ${delaySec}s (after you are asleep)" -ForegroundColor Yellow
Write-Host "============================================================" -ForegroundColor Yellow
Start-Sleep -Seconds 3

$sleepStart = Get-Date
Log ">>> CALLING SleepNow.exe at $($sleepStart.ToString('HH:mm:ss.fff'))"

# 真正的 S3 睡眠（不是 rundll32 的不可靠调用）
Start-Process -FilePath $sleepExe -Wait

# ================= 唤醒后 =================
$wokeAt = Get-Date
$slept = [math]::Round(($wokeAt - $sleepStart).TotalSeconds, 1)

Write-Host ""
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host " RESUMED after $slept seconds" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host ""

Log ""
Log "=== AFTER WAKE ==="
Log "Slept for: $slept s"
Write-Host "Waiting 6 s for event log to flush..."
Start-Sleep -Seconds 6

$lw = (powercfg /lastwake) -join "`n"
Log "lastwake:"
$lw -split "`n" | ForEach-Object { Log "  $_" }

$events = Get-WinEvent -FilterHashtable @{
    LogName = 'System'
    ProviderName = 'Microsoft-Windows-Kernel-Power'
    Id = 42, 107, 109
    StartTime = $sleepStart.AddMinutes(-1)
} -MaxEvents 10 -ErrorAction SilentlyContinue

Log "Kernel-Power events:"
foreach ($e in $events) {
    $msg = ($e.Message -replace '\s+', ' ')
    if ($msg.Length -gt 90) { $msg = $msg.Substring(0, 90) }
    Log ("  {0}  Id={1}  {2}" -f $e.TimeCreated.ToString('HH:mm:ss'), $e.Id, $msg)
}

$a2 = Get-NetAdapter -Name $name
Log "Adapter after: $($a2.Status) / $($a2.LinkSpeed)"

# ---------------------------------------------------------------- 判定
Write-Host ""
Write-Host "================= RESULT =================" -ForegroundColor Cyan

$earlyWake = $slept -lt ($FailsafeSeconds - 20)
$lwHasNic  = $lw -match 'Realtek|GbE|PCI Express Root Port|Ethernet'
$lwHasDev  = $lw -match 'USB|HID|Keyboard|Mouse'
$lwEmpty   = $lw -match '唤醒源计数 - 0|Wake Source Count - 0'

if ($earlyWake -and $lwHasNic) {
    Write-Host "PASS - Ethernet magic packet woke the machine." -ForegroundColor Green
    Write-Host "       slept ${slept}s, lastwake shows the NIC." -ForegroundColor Green
    Log "VERDICT: PASS_NIC"
}
elseif ($earlyWake -and $lwEmpty) {
    Write-Host "PARTIAL - woke early (${slept}s) but no wake source recorded." -ForegroundColor Yellow
    Write-Host "          Something woke it. Retest with keyboard/mouse unplugged." -ForegroundColor Yellow
    Log "VERDICT: PARTIAL_NO_SOURCE"
}
elseif ($lwHasDev) {
    Write-Host "CONFOUNDED - a USB device woke it (${slept}s)." -ForegroundColor Yellow
    Write-Host "             Unplug keyboard/mouse and retest to isolate." -ForegroundColor Yellow
    Log "VERDICT: CONFOUNDED_USB"
}
elseif ($earlyWake) {
    Write-Host "UNKNOWN - woke at ${slept}s. Check lastwake above." -ForegroundColor Yellow
    Log "VERDICT: UNKNOWN_EARLY"
}
else {
    Write-Host "FAIL - hit the ${FailsafeSeconds}s failsafe, WoL did not wake it." -ForegroundColor Red
    Write-Host ""
    Write-Host "Next steps:" -ForegroundColor Yellow
    Write-Host "  1. BIOS: reboot, press F10, Advanced -> Power Management" -ForegroundColor Yellow
    Write-Host "     Enable 'Wake on LAN' / 'Power On By PCI-E'" -ForegroundColor Yellow
    Write-Host "  2. Verify router forwards broadcasts on the wired segment" -ForegroundColor Yellow
    Log "VERDICT: FAIL"
}

# ---------------------------------------------------------------- 恢复
Write-Host ""
if ($patBefore -and $patBefore -ne '0') {
    try {
        Set-NetAdapterAdvancedProperty -Name $name -RegistryKeyword '*WakeOnPattern' -RegistryValue $patBefore -ErrorAction Stop
        Log "WakeOnPattern restored to $patBefore"
    } catch { Log "WakeOnPattern restore failed" }
}

schtasks /Delete /TN $taskName /F 2>$null | Out-Null
Log "Failsafe timer removed"

Write-Host ""
Write-Host "Log: $logFile" -ForegroundColor Green
Read-Host "Press Enter to close"
