# 模拟"你在外面发一条 MQTT 消息" —— 用最小依赖的 MQTT 客户端发包
#
# 这个脚本不需要装任何库，直接手写 MQTT 3.1.1 的 CONNECT + PUBLISH 报文。
# 用它验证：消息到达 broker 后，ESP32 能立刻收到并执行唤醒。
#
# 用法：
#   powershell -ExecutionPolicy Bypass -File .\send-mqtt-wake.ps1
#   ... -Topic "wake/xxx" -Token "yyy" -Message "wake"

param(
    [string]$Broker  = "broker.emqx.io",
    [int]$Port       = 1883,
    [Parameter(Mandatory = $true)][string]$Topic,
    [string]$Token   = "",
    [string]$Body    = "wake"
)

$ErrorActionPreference = "Stop"

# ---- 最小 MQTT 编码器 ----
function Encode-RemainingLength([int]$len) {
    $bytes = @()
    do {
        $b = $len % 128
        $len = [Math]::Floor($len / 128)
        if ($len -gt 0) { $b = $b -bor 0x80 }
        $bytes += [byte]$b
    } while ($len -gt 0)
    return $bytes
}

function Encode-String([string]$s) {
    $utf8 = [System.Text.Encoding]::UTF8.GetBytes($s)
    return @([byte](($utf8.Length -shr 8) -band 0xFF), [byte]($utf8.Length -band 0xFF)) + $utf8
}

# ---- 消息内容 ----
if ($Token) { $payload = "$Body $Token" } else { $payload = $Body }
Write-Host "目标: $Broker`:$Port"
Write-Host "主题: $Topic"
Write-Host "内容: $payload"
Write-Host ""

# ---- 建立 TCP ----
$sw = [Diagnostics.Stopwatch]::StartNew()
$client = New-Object System.Net.Sockets.TcpClient
$client.Connect($Broker, $Port)
if (-not $client.Connected) { throw "连不上 $Broker`:$Port" }
$stream = $client.GetStream()
Write-Host ("TCP 已连接 {0}ms" -f $sw.ElapsedMilliseconds) -ForegroundColor Green

# ---- CONNECT ----
$clientId = "wake-test-" + (Get-Random -Maximum 999999)
$varHeader = (Encode-String "MQTT") + @([byte]4) + @([byte]2) + @([byte]0, [byte]60)
$payloadConnect = Encode-String $clientId
$bodyConnect = $varHeader + $payloadConnect
$fixed = @([byte]0x10) + (Encode-RemainingLength $bodyConnect.Count)
$stream.Write([byte[]]($fixed + $bodyConnect), 0, $fixed.Count + $bodyConnect.Count)
$stream.Flush()

# 等 CONNACK
$buf = New-Object byte[] 4
$stream.ReadTimeout = 5000
$n = $stream.Read($buf, 0, 4)
if ($n -lt 4 -or $buf[0] -ne 0x20) { throw "CONNACK 异常" }
if ($buf[3] -ne 0) { throw ("CONNACK 返回码 " + $buf[3]) }
Write-Host ("MQTT 已连接 {0}ms" -f $sw.ElapsedMilliseconds) -ForegroundColor Green

# ---- PUBLISH（QoS 0，无包标识）----
$topicBytes = Encode-String $Topic
$payloadBytes = [System.Text.Encoding]::UTF8.GetBytes($payload)
$bodyPub = $topicBytes + $payloadBytes
$fixedPub = @([byte]0x30) + (Encode-RemainingLength $bodyPub.Count)
$stream.Write([byte[]]($fixedPub + $bodyPub), 0, $fixedPub.Count + $bodyPub.Count)
$stream.Flush()
Write-Host ("消息已发布 {0}ms" -f $sw.ElapsedMilliseconds) -ForegroundColor Green

# 给 broker 一点时间投递，然后断开
Start-Sleep -Milliseconds 500

# ---- DISCONNECT ----
$stream.Write([byte[]]@(0xE0, 0x00), 0, 2)
$stream.Flush()
$client.Close()

Write-Host ""
Write-Host ("✅ 完成，总耗时 {0}ms" -f $sw.ElapsedMilliseconds) -ForegroundColor Green
