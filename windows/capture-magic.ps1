# 在本机监听 ESP32 发来的魔术包，验证格式正确性
# 用法：powershell -ExecutionPolicy Bypass -File .\capture-magic.ps1
# 不需要管理员权限。监听 UDP 9 和 7 端口。

param(
    [int]$Seconds = 40
)

$ErrorActionPreference = "Continue"

function Show-HexDump {
    param([byte[]]$Data, [int]$Max = 48)
    $n = [Math]::Min($Data.Length, $Max)
    $hex = ($Data[0..($n-1)] | ForEach-Object { $_.ToString("X2") }) -join ' '
    return $hex
}

function Test-MagicPacket {
    param([byte[]]$Data)

    if ($Data.Length -lt 102) {
        return $null
    }

    # 前 6 字节必须是 FF
    for ($i = 0; $i -lt 6; $i++) {
        if ($Data[$i] -ne 0xFF) { return $null }
    }

    # 后面 16 组必须完全相同
    $mac = $Data[6..11]
    for ($r = 0; $r -lt 16; $r++) {
        $off = 6 + $r * 6
        for ($i = 0; $i -lt 6; $i++) {
            if ($Data[$off + $i] -ne $mac[$i]) { return $null }
        }
    }

    return ($mac | ForEach-Object { $_.ToString("X2") }) -join ':'
}

$listeners = @()
$results = @()
$deadline = (Get-Date).AddSeconds($Seconds)

Write-Host "监听 UDP 9 / 7 端口，共 $Seconds 秒..." -ForegroundColor Cyan
Write-Host "现在按 ESP32 的 BOOT 键（或串口发 wake）" -ForegroundColor Yellow
Write-Host ""

foreach ($port in @(9, 7)) {
    try {
        $ep = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, $port)
        $udp = New-Object System.Net.Sockets.UdpClient
        $udp.ExclusiveAddressUse = $false
        $udp.Client.SetSocketOption([System.Net.Sockets.SocketOptionLevel]::Socket,
                                    [System.Net.Sockets.SocketOptionName]::ReuseAddress, $true)
        $udp.Client.Bind($ep)
        $udp.Client.ReceiveTimeout = 500
        $listeners += [pscustomobject]@{ Port = $port; Client = $udp }
    } catch {
        Write-Host "端口 $port 监听失败: $($_.Exception.Message)" -ForegroundColor DarkGray
    }
}

if ($listeners.Count -eq 0) {
    Write-Host "所有端口都监听失败" -ForegroundColor Red
    exit 1
}

while ((Get-Date) -lt $deadline) {
    foreach ($l in $listeners) {
        try {
            if ($l.Client.Available -gt 0) {
                $remote = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
                $data = $l.Client.Receive([ref]$remote)
                $mac = Test-MagicPacket -Data $data

                if ($mac) {
                    Write-Host ("✅ 收到魔术包  来自 {0}:{1}  ->  {2}  (端口 {3}, {4} 字节)" -f `
                        $remote.Address, $remote.Port, $mac, $l.Port, $data.Length) -ForegroundColor Green
                    $results += $mac
                } else {
                    Write-Host ("   收到普通 UDP 来自 {0}:{1}  (端口 {2}, {3} 字节)" -f `
                        $remote.Address, $remote.Port, $l.Port, $data.Length) -ForegroundColor DarkGray
                    Write-Host ("   " + (Show-HexDump -Data $data)) -ForegroundColor DarkGray
                }
            }
        } catch { }
    }
    Start-Sleep -Milliseconds 80
}

foreach ($l in $listeners) { $l.Client.Close() }

Write-Host ""
if ($results.Count -gt 0) {
    Write-Host "=== 验证通过 ===" -ForegroundColor Green
    Write-Host "共收到 $($results.Count) 个魔术包，目标 MAC:"
    $results | Group-Object | ForEach-Object { Write-Host "  $($_.Name)  x$($_.Count)" }
} else {
    Write-Host "=== 没有收到魔术包 ===" -ForegroundColor Yellow
    Write-Host "检查：ESP32 是否连上 WiFi？BOOT 键是否按到？串口是否打印 [wake] STORM？"
}
