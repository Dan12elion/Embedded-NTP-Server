# WiFi P0 feasibility test: talk to ATK-MW8266D over a USB-TTL (CH343) port.
# 1) probes AT, enters SoftAP, opens UDP local port 123 in remote-changeable mode
# 2) waits for +IPD; if the payload is an NTP request, replies with a valid NTP packet
# ASCII only (PowerShell 5.1 safe).
param(
    [string]$Port = 'COM5',
    [int]$Baud = 115200,
    [int]$ListenSeconds = 180,
    [string]$Ssid = 'GNSS_NTP',
    [string]$Pwd = '12345678'
)
$ErrorActionPreference = 'Continue'
$log = Join-Path $PSScriptRoot 'wifi_p0_log.txt'
function Log([string]$s) { $s | Tee-Object -FilePath $log -Append | Out-Null; Write-Host $s }

"=== WiFi P0 test port=$Port baud=$Baud $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') ===" | Tee-Object -FilePath $log | Out-Null
Write-Host "=== WiFi P0 test port=$Port baud=$Baud ==="

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 300
$sp.WriteTimeout = 1000
$sp.DtrEnable = $true
$sp.RtsEnable = $true
try { $sp.Open() } catch { Log "OPEN FAIL: $($_.Exception.Message)"; exit 1 }
Start-Sleep -Milliseconds 400
$sp.DiscardInBuffer()

function Read-Until([int]$idleMs = 300, [int]$maxMs = 2500) {
    $sb = New-Object System.Text.StringBuilder
    $last = Get-Date
    $start = Get-Date
    while ((((Get-Date) - $last).TotalMilliseconds -lt $idleMs) -and (((Get-Date) - $start).TotalMilliseconds -lt $maxMs)) {
        try {
            $ch = $sp.ReadExisting()
            if ($ch) { [void]$sb.Append($ch); $last = Get-Date } else { Start-Sleep -Milliseconds 20 }
        } catch { Start-Sleep -Milliseconds 20 }
    }
    return $sb.ToString()
}

function Send-Cmd([string]$cmd, [int]$idleMs = 300, [int]$maxMs = 2500) {
    $sp.Write($cmd + "`r`n")
    Start-Sleep -Milliseconds 80
    $r = Read-Until $idleMs $maxMs
    Log ">> $cmd"
    if ($r) {
        $lines = ($r -replace "`r", "") -split "`n"
        foreach ($ln in $lines) {
            $t = $ln.Trim()
            if ($t) { Log "   $t" }
        }
    } else { Log "   (no response)" }
    return $r
}

function Get-NtpReply([byte[]]$req, [DateTime]$now) {
    $resp = New-Object byte[] 48
    $resp[0] = 0x24            # LI=0 VN=4 Mode=4 (server)
    $resp[1] = 2               # stratum 2
    $resp[2] = 6               # poll
    $resp[3] = 0xEC            # precision ~ -20
    $resp[10] = 0x01           # root dispersion 1/65536 s
    [byte[]]$refid = @(0x57, 0x49, 0x46, 0x49)   # "WIFI"
    [Array]::Copy($refid, 0, $resp, 12, 4)
    [Array]::Copy($req, 40, $resp, 24, 8)        # origin = client transmit ts
    $unix = [long](($now.ToUniversalTime() - [datetime]'1970-01-01').TotalSeconds)
    $ntpSec = [uint32](($unix + 2208988800) -band 0xFFFFFFFF)
    $frac = [uint32]((($now.ToUniversalTime().Millisecond) / 1000.0) * 4294967296.0)
    $secBytes = [BitConverter]::GetBytes($ntpSec)
    [Array]::Reverse($secBytes)
    $fracBytes = [BitConverter]::GetBytes($frac)
    [Array]::Reverse($fracBytes)
    [Array]::Copy($secBytes, 0, $resp, 32, 4)
    [Array]::Copy($fracBytes, 0, $resp, 36, 4)
    [Array]::Copy($secBytes, 0, $resp, 40, 4)
    [Array]::Copy($fracBytes, 0, $resp, 44, 4)
    return $resp
}

function Send-Bytes([byte[]]$data) {
    $sp.Write($data, 0, $data.Length)
    Start-Sleep -Milliseconds 100
}

# --- 1. probe ---
[void](Send-Cmd 'AT' 300 1500)
[void](Send-Cmd 'AT' 300 1500)
[void](Send-Cmd 'AT+GMR' 400 3000)

# --- 2. SoftAP ---
[void](Send-Cmd 'AT+CIPMUX=0' 300 2000)
[void](Send-Cmd 'AT+CWMODE=2' 800 4000)
Start-Sleep -Milliseconds 1500
[void](Send-Cmd 'AT+CWMODE?' 300 2000)
$cwsap = 'AT+CWSAP="' + $Ssid + '","' + $Pwd + '",5,3'
[void](Send-Cmd $cwsap 800 6000)
Start-Sleep -Milliseconds 800
[void](Send-Cmd 'AT+CIPSTAMAC?' 300 2000)
[void](Send-Cmd 'AT+CIPAP?' 300 2000)

# --- 3. UDP local 123, remote-changeable (mode 2) ---
[void](Send-Cmd 'AT+CIPSTART="UDP","192.168.4.2",123,123,2' 800 6000)

# --- 4. listen for +IPD ---
Log "=== listening for +IPD for $ListenSeconds s ==="
$deadline = (Get-Date).AddSeconds($ListenSeconds)
$rxBuffer = ''
$ipdCount = 0
while ((Get-Date) -lt $deadline) {
    try { $rxBuffer += $sp.ReadExisting() } catch { }
    if (-not $rxBuffer) { Start-Sleep -Milliseconds 40; continue }
    # find a complete +IPD record:  +IPD,<len>:<len bytes>
    $m = [regex]::Match($rxBuffer, '(\+IPD,(\d+):)', 'IgnoreCase')
    if (-not $m.Success) { Start-Sleep -Milliseconds 40; continue }
    $prefixLen = $m.Length
    $need = $m.Groups[2].Value -as [int]
    if ($rxBuffer.Length -lt ($m.Index + $prefixLen + $need)) { Start-Sleep -Milliseconds 40; continue }
    $head = $rxBuffer.Substring(0, $m.Index)
    if ($head.Trim()) { foreach ($ln in ($head -replace "`r", '') -split "`n") { if ($ln.Trim()) { Log "   $($ln.Trim())" } } }
    $dataStart = $m.Index + $prefixLen
    $payload = New-Object byte[] $need
    for ($i = 0; $i -lt $need; $i++) { $payload[$i] = [byte][char]$rxBuffer[$dataStart + $i] }
    $rxBuffer = $rxBuffer.Substring($dataStart + $need)
    $ipdCount++
    $hex = ($payload | ForEach-Object { $_.ToString('X2') }) -join ' '
    Log "[+IPD #$ipdCount len=$need] $hex"
    if ($payload.Length -ge 48 -and $payload[0] -eq 0x1B) {
        Log "   -> NTP request detected, sending reply via AT+CIPSEND"
        $sp.Write("AT+CIPSEND=$need`r`n")
        $r = Read-Until 250 2000
        foreach ($ln in (($r -replace "`r", '') -split "`n")) { if ($ln.Trim()) { Log "   $($ln.Trim())" } }
        $reply = Get-NtpReply $payload (Get-Date)
        Send-Bytes $reply
        $r2 = Read-Until 300 2000
        foreach ($ln in (($r2 -replace "`r", '') -split "`n")) { if ($ln.Trim()) { Log "   $($ln.Trim())" } }
        Log "   -> reply sent (48 bytes)"
    }
    Start-Sleep -Milliseconds 20
}

Log "=== done, +IPD count=$ipdCount ==="
try { [void](Send-Cmd 'AT+CIPCLOSE' 250 1500) } catch { }
$sp.Close()
