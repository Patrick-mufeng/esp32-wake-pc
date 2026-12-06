# 从局域网另一台机器（或手机热点电脑）远程触发 ESP32 唤醒
# 用法：
#   .\send-wake.ps1 -EspIp 192.168.1.50            # 只发 UDP 触发 ESP32
#   .\send-wake.ps1 -EspIp 192.168.1.50 -WolMac AA-BB-CC-DD-EE-02   # 同时自己发 WoL
#
# 说明：ESP32 需要烧录 esp32dev-wifi 固件，且 config.h 里填好 WiFi。

param(
    [Parameter(Mandatory = $true)]
    [string]$EspIp,

    [int]$Port = 9329,

    [string]$WolMac = "",
    [string]$Broadcast = "255.255.255.255"
)

$ErrorActionPreference = "Stop"

function Send-UdpTrigger {
    param([string]$Target, [int]$TargetPort)

    $payload = [System.Text.Encoding]::ASCII.GetBytes("WAKE")
    $client = New-Object System.Net.Sockets.UdpClient
    $client.EnableBroadcast = $true
    try {
        $client.Send($payload, $payload.Length, $Target, $TargetPort) | Out-Null
        Write-Host "[udp] sent WAKE -> ${Target}:${TargetPort}" -ForegroundColor Green
    } finally {
        $client.Close()
    }
}

function Send-MagicPacket {
    param([string]$Mac, [string]$TargetBroadcast)

    $clean = $Mac -replace '[^0-9A-Fa-f]', ''
    if ($clean.Length -ne 12) {
        throw "MAC 地址格式不正确: $Mac"
    }

    $macBytes = for ($i = 0; $i -lt 12; $i += 2) {
        [Convert]::ToByte($clean.Substring($i, 2), 16)
    }

    $packet = New-Object byte[] (6 + 16 * 6)
    for ($i = 0; $i -lt 6; $i++) { $packet[$i] = 0xFF }
    for ($r = 0; $r -lt 16; $r++) {
        [Array]::Copy($macBytes, 0, $packet, 6 + $r * 6, 6)
    }

    $client = New-Object System.Net.Sockets.UdpClient
    $client.EnableBroadcast = $true
    try {
        $client.Send($packet, $packet.Length, $TargetBroadcast, 9) | Out-Null
        Write-Host "[wol] magic packet -> ${TargetBroadcast}:9 ($clean)" -ForegroundColor Green
    } finally {
        $client.Close()
    }
}

Send-UdpTrigger -Target $EspIp -TargetPort $Port

if ($WolMac -ne "") {
    Send-MagicPacket -Mac $WolMac -TargetBroadcast $Broadcast
}
