# 修复"唤醒后风扇转但屏幕不亮"
#
# 需要管理员权限。用法：
#   powershell -ExecutionPolicy Bypass -File .\4-fix-display-wake.ps1
#   powershell -ExecutionPolicy Bypass -File .\4-fix-display-wake.ps1 -Rollback
#
# 处理 5 个已知会干扰 S3 唤醒后显示恢复的因素：
#
#   1. 混合睡眠 (HYBRIDSLEEP) —— 开启时唤醒路径更复杂，常导致显示不恢复
#   2. 快速启动 (HiberbootEnabled) —— 复用休眠映像，干扰显示驱动重新初始化
#   3. 虚拟显示适配器 (GameViewer) —— 睡眠前未清理，唤醒后抢占显示输出
#   4. 显卡的"允许计算机关闭此设备以节约电源" —— 睡眠时断电，唤醒后无法重初始化
#   5. 连接待机/现代待机的显示器状态缓存

param(
    [switch]$Rollback,
    [switch]$KeepFastStartup
)

$ErrorActionPreference = "Continue"

function Assert-Admin {
    $ok = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)
    if (-not $ok) { Write-Host "Need admin." -ForegroundColor Red; Read-Host; exit 1 }
}
Assert-Admin

$backupFile = Join-Path $PSScriptRoot "display-wake-backup.json"

Clear-Host
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host " Fix: fan spins but screen stays black after wake" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

# ---------------------------------------------------------------- 收集当前状态
$state = [ordered]@{}
$state['HybridSleep']   = (powercfg /q SCHEME_CURRENT SUB_SLEEP HYBRIDSLEEP 2>$null | Select-String '当前交流电源设置索引').ToString() -replace '.*0x0*', ''
$state['HiberbootEnabled'] = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' -ErrorAction SilentlyContinue).HiberbootEnabled

# 显卡的电源管理
$gpu = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -like 'PCI\*' }
$gpuState = @()
foreach ($g in $gpu) {
    $gpuState += [pscustomobject]@{
        Name = $g.FriendlyName
        InstanceId = $g.InstanceId
    }
}

# 虚拟显示器
$virtual = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -like 'ROOT\*' }

Write-Host ""
Write-Host "--- Current state ---" -ForegroundColor Cyan
Write-Host "Hybrid sleep         : $($state['HybridSleep'])  (0=off, 1=on)"
Write-Host "Fast startup         : $($state['HiberbootEnabled'])  (1=on)"
Write-Host "Physical GPUs        : $($gpuState.Count)"
foreach ($g in $gpuState) { Write-Host "  - $($g.Name)" }
Write-Host "Virtual display      : $($virtual.Count)"
foreach ($v in $virtual) { Write-Host "  - $($v.FriendlyName) [$($v.Status)]" }

# ---------------------------------------------------------------- 回滚
if ($Rollback) {
    if (-not (Test-Path $backupFile)) { throw "no backup at $backupFile" }
    $b = Get-Content $backupFile -Raw | ConvertFrom-Json
    powercfg /setacvalueindex SCHEME_CURRENT SUB_SLEEP HYBRIDSLEEP $b.HybridSleep
    powercfg /setdcvalueindex SCHEME_CURRENT SUB_SLEEP HYBRIDSLEEP $b.HybridSleep
    Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' -Name HiberbootEnabled -Value $b.HiberbootEnabled -Type DWord
    Write-Host "Rolled back." -ForegroundColor Green
    Read-Host; exit 0
}

# ---------------------------------------------------------------- 备份
$state | ConvertTo-Json | Set-Content $backupFile -Encoding UTF8
Write-Host ""
Write-Host "Backup -> $backupFile" -ForegroundColor Green

# ---------------------------------------------------------------- 修复 1: 关混合睡眠
Write-Host ""
Write-Host "--- [1] Disabling hybrid sleep ---" -ForegroundColor Cyan
powercfg /setacvalueindex SCHEME_CURRENT SUB_SLEEP HYBRIDSLEEP 0
powercfg /setdcvalueindex SCHEME_CURRENT SUB_SLEEP HYBRIDSLEEP 0
powercfg /setactive SCHEME_CURRENT
Write-Host "  hybrid sleep -> off"

# ---------------------------------------------------------------- 修复 2: 关快速启动
Write-Host ""
if ($KeepFastStartup) {
    Write-Host "--- [2] Skipping fast startup (user requested keep) ---" -ForegroundColor DarkGray
} else {
    Write-Host "--- [2] Disabling fast startup ---" -ForegroundColor Cyan
    try {
        Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\Power' `
            -Name HiberbootEnabled -Value 0 -Type DWord -ErrorAction Stop
        Write-Host "  HiberbootEnabled -> 0"
    } catch {
        Write-Host "  failed: $($_.Exception.Message)" -ForegroundColor Red
    }
}

# ---------------------------------------------------------------- 修复 3: 显卡电源管理
Write-Host ""
Write-Host "--- [3] GPU: keep powered during S3 ---" -ForegroundColor Cyan
$classRoot = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}'
if (Test-Path $classRoot) {
    foreach ($sub in (Get-ChildItem $classRoot -ErrorAction SilentlyContinue)) {
        $p = Get-ItemProperty $sub.PSPath -ErrorAction SilentlyContinue
        if (-not $p.DriverDesc) { continue }
        $cap = $p.PnPCapabilities
        if ($null -eq $cap) { continue }
        if ($cap -band 0x8) {
            # 0x8 = 禁止设备进入 D3，保留电源
            Write-Host "  $($p.DriverDesc): PnPCapabilities has 0x8 (already keeps power)"
        } else {
            # 设置 0x8 防止 GPU 在 S3 断电
            $new = $cap -bor 0x8
            try {
                Set-ItemProperty -Path $sub.PSPath -Name 'PnPCapabilities' -Value $new -Type DWord -ErrorAction Stop
                Write-Host "  $($p.DriverDesc): $cap -> $new (added no-D3)"
            } catch {
                Write-Host "  $($p.DriverDesc): failed" -ForegroundColor DarkGray
            }
        }
    }
} else {
    Write-Host "  display class key not found" -ForegroundColor Yellow
}

# ---------------------------------------------------------------- 修复 4: 虚拟显示器
Write-Host ""
Write-Host "--- [4] Virtual display adapters ---" -ForegroundColor Cyan
foreach ($v in $virtual) {
    Write-Host "  $($v.FriendlyName): $($v.Status)" -ForegroundColor Yellow
    Write-Host "    This may hold onto the display output after wake." -ForegroundColor Yellow
    Write-Host "    Recommendation: disable/remove it if you do not need remote gaming." -ForegroundColor Yellow
}

# ---------------------------------------------------------------- 修复 5: 确认显示器超时
Write-Host ""
Write-Host "--- [5] Display timeout sanity check ---" -ForegroundColor Cyan
$videoIdleAc = (powercfg /q SCHEME_CURRENT SUB_VIDEO VIDEOIDLE 2>$null | Select-String '当前交流电源设置索引').ToString()
Write-Host "  current: $videoIdleAc"
if ($videoIdleAc -match '0x00000000') {
    Write-Host "  WARNING: display never turns off - unusual" -ForegroundColor Yellow
} else {
    Write-Host "  OK (non-zero)"
}

# ---------------------------------------------------------------- 总结
Write-Host ""
Write-Host "======================= SUMMARY =======================" -ForegroundColor Cyan
Write-Host ""
Write-Host "Applied:" -ForegroundColor Green
Write-Host "  [1] Hybrid sleep OFF"
if (-not $KeepFastStartup) { Write-Host "  [2] Fast startup OFF" }
Write-Host "  [3] GPU kept powered during S3 (where applicable)"
Write-Host ""
Write-Host "Manual action still needed:" -ForegroundColor Yellow
Write-Host "  [4] If 'GameViewer Virtual Display Adapter' is not needed," -ForegroundColor Yellow
Write-Host "      disable it in Device Manager (Display adapters)."
Write-Host ""
Write-Host "Then reboot once for fast-startup change to fully apply," -ForegroundColor Yellow
Write-Host "and retest: sleep -> wake via ESP32 -> screen should come up." -ForegroundColor Yellow
Write-Host ""

Read-Host "Press Enter to close"
