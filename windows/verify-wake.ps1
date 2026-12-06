# 完整验证一次「网页按钮唤醒」，把每个环节的证据都收集下来
#
# 做三件事（全程约 20 秒）：
#   1. 后台抓包，看魔术包是否真的出现在网络上
#   2. 调 ESP32 的 /wake，并每 250ms 采样 /stats，记录发包进度
#   3. 汇总：ESP32 自报计数 vs 抓包实测 vs 目标机是否在线
#
# 用法：
#   powershell -ExecutionPolicy Bypass -File .\verify-wake.ps1
#   ... -EspIp 192.168.1.50 -Seconds 18
#
# 不需要管理员权限。

param(
    [string]$EspIp = "192.168.1.50",
    [int]$Seconds = 18
)

$ErrorActionPreference = "Continue"

$here = $PSScriptRoot
$root = Split-Path -Parent $here
$logDir = Join-Path $here "logs"
New-Item -ItemType Directory -Path $logDir -Force | Out-Null
$logFile = Join-Path $logDir ("verify-{0}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))

function Log([string]$m) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $m
    Write-Host $line
    Add-Content -Path $logFile -Value $line -Encoding UTF8
}

function Get-Stats {
    try {
        $r = Invoke-WebRequest -Uri "http://$EspIp/stats" -TimeoutSec 4 -UseBasicParsing
        return $r.Content | ConvertFrom-Json
    } catch { return $null }
}

Clear-Host
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host " 验证网页按钮唤醒" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "ESP32 : $EspIp"
Write-Host "日志  : $logFile"
Write-Host ""

# ---------------------------------------------------------------- 1. 抓包
Log "启动抓包（$Seconds 秒）"
$capOut = Join-Path $env:TEMP ("wakecap-{0}.txt" -f (Get-Date -Format 'HHmmss'))
$py = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $py) { $py = "python" }
$capProc = Start-Process -FilePath $py `
    -ArgumentList @("-I", (Join-Path $here "watch-magic.py"), "$Seconds") `
    -RedirectStandardOutput $capOut -NoNewWindow -PassThru
Start-Sleep -Seconds 2

# ---------------------------------------------------------------- 2. 触发
$before = Get-Stats
if (-not $before) {
    Log "❌ 无法连接 ESP32，先确认它在线"
    if ($capProc -and -not $capProc.HasExited) { $capProc.Kill() }
    Read-Host "按 Enter 退出"; exit 1
}
Log "触发前: count=$($before.count)  ip=$($before.ip)  rssi=$($before.rssi)"

Log "POST /wake"
try {
    $w = Invoke-WebRequest -Uri "http://$EspIp/wake" -Method POST -TimeoutSec 8 -UseBasicParsing
    Log "  响应: $($w.Content)"
} catch {
    Log "❌ /wake 请求失败: $($_.Exception.Message)"
}

# ---------------------------------------------------------------- 3. 采样进度
$samples = @()
$deadline = (Get-Date).AddSeconds(12)
$lastPhase = ""
while ((Get-Date) -lt $deadline) {
    $s = Get-Stats
    if ($s) {
        $line = "  {0,-12} {1,2}/{2} fail={3}  probe={4} woke={5}" -f `
            $s.job.phase, $s.job.sent, $s.job.total, $s.job.fail, $s.probe.state, $s.probe.woke
        # 只在状态变化时记日志，避免刷屏
        if ($line -ne $lastPhase) { Log $line; $lastPhase = $line }
        $samples += $s
        if (-not $s.job.active -and $s.probe.state -eq 'done') { break }
    }
    Start-Sleep -Milliseconds 250
}

# ---------------------------------------------------------------- 4. 等抓包结束
if ($capProc -and -not $capProc.HasExited) {
    Log "等待抓包结束…"
    $capProc.WaitForExit(($Seconds + 8) * 1000) | Out-Null
    if (-not $capProc.HasExited) { $capProc.Kill() }
}
Start-Sleep -Milliseconds 400

$capText = ""
if (Test-Path $capOut) {
    $capText = Get-Content $capOut -Raw -ErrorAction SilentlyContinue
    Add-Content -Path $logFile -Value "`n--- 抓包输出 ---`n$capText" -Encoding UTF8
    Remove-Item $capOut -ErrorAction SilentlyContinue
}

# ---------------------------------------------------------------- 5. 汇总
$after = Get-Stats

Clear-Host
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host " 结果" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host ""

# ESP32 自报
if ($after) {
    Log ""
    Log "=== ESP32 自报 ==="
    Log "  累计轮数 : $($after.count)"
    Log "  本轮发送 : $($after.last.sent)/$($after.last.total)  失败 $($after.last.fail)"
    Log "  触发来源 : $($after.last.src)"
    Log "  job 完成 : $($after.job.phase)"
    Log "  目标探测 : 已完成=$($after.probe.has)  在线=$($after.probe.woke)"
    Log ""
    Log "=== 设备端事件日志 ==="
    foreach ($l in $after.log) { Log "  $l" }
}

# 抓包统计
Write-Host ""
$captured = 0
$macCount = @{}
$portCount = @{}
if ($capText) {
    $lines = $capText -split "`n"
    foreach ($l in $lines) {
        if ($l -match 'MAGIC\s+port=(\d+)\s+from=(\S+)\s+mac=([0-9A-Fa-f:]+)') {
            $captured++
            $p = $matches[1]; $m = $matches[3].ToUpper()
            $portCount[$p] = 1 + $(if ($portCount.ContainsKey($p)) { $portCount[$p] } else { 0 })
            $macCount[$m] = 1 + $(if ($macCount.ContainsKey($m)) { $macCount[$m] } else { 0 })
        }
    }
}

$selfReported = if ($after) { $after.last.sent } else { 0 }

Log ""
Log "=== 汇总 ==="
Log "  ESP32 自报发出 : $selfReported 包"
Log "  网络实测捕获   : $captured 包"
if ($macCount.Count -gt 0) {
    foreach ($k in ($macCount.Keys | Sort-Object)) {
        Log "    MAC $k : $($macCount[$k]) 个"
    }
}
if ($portCount.Count -gt 0) {
    foreach ($k in ($portCount.Keys | Sort-Object)) {
        Log "    UDP $k : $($portCount[$k]) 个"
    }
}

Write-Host ""
Write-Host "============================================================" -ForegroundColor Cyan
if ($selfReported -gt 0 -and $captured -gt 0) {
    Write-Host " ✅ 魔术包确实发到了网络上" -ForegroundColor Green
    Write-Host "    ESP32 自报 $selfReported 包，抓包实测 $captured 包"
    if ($after -and $after.probe.woke) {
        Write-Host "    目标机已确认在线" -ForegroundColor Green
    } else {
        Write-Host "    目标机暂未响应（若它确实在睡眠，属正常：包已发出，等它启动）" -ForegroundColor Yellow
    }
} elseif ($selfReported -gt 0 -and $captured -eq 0) {
    Write-Host " ⚠️ ESP32 说发了，但网络上一个都没抓到" -ForegroundColor Yellow
    Write-Host "    可能原因：本机与 ESP32 之间有 AP 隔离；或抓包端口被占用"
    Write-Host "    换台设备（手机热点上的电脑）再抓一次确认"
} else {
    Write-Host " ❌ ESP32 没有发出任何包" -ForegroundColor Red
    Write-Host "    检查 /stats 里的 job 状态和 error，确认 WiFi 是否连接"
}
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host ""
Write-Host "日志已保存: $logFile" -ForegroundColor DarkGray
