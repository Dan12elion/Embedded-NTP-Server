# WiFi P0 test, PC-as-MCU variant.
# Prereq: STM32 runs the UART bridge test firmware (TEST_WIFI_UART_BRIDGE=1),
#         ATK-MW8266D plugged in ATK MODULE socket (P2 jumpers installed).
# The PC:
#   1) talks AT commands to the module through COM8 (USB UART -> USART1 -> bridge -> USART3)
#   2) switches its WiFi to the module SoftAP, sends an NTP request over UDP,
#      reads +IPD from the module, answers with AT+CIPSEND, receives the UDP reply.
# ASCII only (PowerShell 5.1 safe).
param(
    [string]$Port = 'COM8',
    [int]$Baud = 115200,
    [string]$Ssid = 'GNSS_NTP',
    [string]$Pwd = '12345678',
    [string]$LogFile = (Join-Path $PSScriptRoot '..\Output\wifi_p0_log.txt')
)
$ErrorActionPreference = 'Continue'
$latin1 = [Text.Encoding]::GetEncoding(28591)

function Log([string]$s) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $s
    $line | Tee-Object -FilePath $LogFile -Append | Out-Null
    Write-Host $line
}
"=== WiFi P0 (bridge) start $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') ===" | Tee-Object -FilePath $LogFile | Out-Null
Log "port=$Port baud=$Baud ssid=$Ssid"

# ---------------- serial ----------------
$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 200
$sp.WriteTimeout = 1000
$sp.DtrEnable = $false
$sp.RtsEnable = $false
try { $sp.Open() } catch { Log "OPEN FAIL: $($_.Exception.Message)"; exit 1 }
$script:buf = New-Object 'System.Collections.Generic.List[byte]'

function Pump([int]$waitMs = 0) {
    $deadline = (Get-Date).AddMilliseconds($waitMs)
    do {
        $n = $sp.BytesToRead
        if ($n -gt 0) {
            $tmp = New-Object byte[] $n
            $got = $sp.Read($tmp, 0, $n)
            for ($i = 0; $i -lt $got; $i++) { [void]$script:buf.Add($tmp[$i]) }
        } else {
            Start-Sleep -Milliseconds 15
        }
    } while ((Get-Date) -lt $deadline)
}

function BufText { if ($script:buf.Count -eq 0) { return '' } else { return $latin1.GetString($script:buf.ToArray()) } }

function TakeText {
    $t = (BufText)
    $script:buf.Clear()
    return $t
}

function Send-Cmd([string]$cmd, [int]$waitMs = 800) {
    $sp.Write($cmd + "`r`n")
    Pump $waitMs
    $t = (TakeText)
    Log ">> $cmd"
    foreach ($ln in (($t -replace "`r", '') -split "`n")) { if ($ln.Trim()) { Log "   $($ln.Trim())" } }
    return $t
}

# ---------------- WiFi helpers ----------------
function Get-WlanSsid() {
    $out = netsh wlan show interfaces
    $m = [regex]::Match(($out -join "`n"), '^\s*SSID\s*:\s*(.+)$', 'Multiline')
    if ($m.Success) { return $m.Groups[1].Value.Trim() } else { return '' }
}

function Get-WlanIp() {
    if (Get-Command Get-NetIPAddress -ErrorAction SilentlyContinue) {
        $a = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
             Where-Object { $_.IPAddress -like '192.168.4.*' } | Select-Object -First 1
        if ($a) { return $a.IPAddress }
    }
    return ''
}

function Connect-Wlan([string]$targetSsid) {
    $xml = @"
<?xml version="1.0"?>
<WLANProfile xmlns="http://www.microsoft.com/networking/WLAN/profile/v1">
  <name>$targetSsid</name>
  <SSIDConfig><SSID><name>$targetSsid</name></SSID></SSIDConfig>
  <connectionType>ESS</connectionType>
  <connectionMode>manual</connectionMode>
  <MSM><security><authEncryption>
    <authentication>WPA2PSK</authentication><encryption>AES</encryption><useOneX>false</useOneX>
  </authEncryption><sharedKey><keyType>passPhrase</keyType><protected>false</protected>
    <keyMaterial>$Pwd</keyMaterial></sharedKey></security></MSM>
</WLANProfile>
"@
    $tmp = Join-Path $env:TEMP 'wifi_p0_profile.xml'
    [IO.File]::WriteAllText($tmp, $xml)
    netsh wlan add profile filename="$tmp" user=current | Out-Null
    netsh wlan connect name="$targetSsid" ssid="$targetSsid" | Out-Null
    for ($i = 0; $i -lt 30; $i++) {
        Start-Sleep -Milliseconds 800
        if ((Get-WlanSsid) -eq $targetSsid) { return $true }
    }
    return $false
}

# ---------------- NTP request packet ----------------
function New-NtpRequest([DateTime]$now) {
    $pkt = New-Object byte[] 48
    $pkt[0] = 0x1B                    # LI=0 VN=4 Mode=3 (client)
    $unix = [long](($now.ToUniversalTime() - [datetime]'1970-01-01').TotalSeconds)
    $ntpSec = [uint32](($unix + 2208988800) -band 0xFFFFFFFF)
    $frac = [uint32](($now.ToUniversalTime().Millisecond / 1000.0) * 4294967296.0)
    $secB = [BitConverter]::GetBytes($ntpSec); [Array]::Reverse($secB)
    $fracB = [BitConverter]::GetBytes($frac); [Array]::Reverse($fracB)
    [Array]::Copy($secB, 0, $pkt, 40, 4)
    [Array]::Copy($fracB, 0, $pkt, 44, 4)
    return $pkt
}

# ================= 1. AT probe =================
$origSsid = Get-WlanSsid
Log "current WiFi SSID = '$origSsid'"
Pump 1000                               # 捕获启动横幅/BOOTLOG
Start-Sleep -Milliseconds 4500          # 等探测结束
Pump 600
$banner = (TakeText)
if ($banner) {
    foreach ($ln in (((($banner -replace "`r", '')) -split "`n"))) { if ($ln.Trim()) { Log "   $($ln.Trim())" } }
}
if ($banner -match 'NO RESPONSE') {
    Log "RESULT: FAIL (module did not answer AT at any baud; check socket/jumpers/power)"
    $sp.Close(); exit 1
}
[void](Send-Cmd 'AT' 600)
[void](Send-Cmd 'AT+GMR' 1200)
[void](Send-Cmd 'AT+CIPMUX=0' 600)
[void](Send-Cmd 'AT+CWMODE=2' 2500)
Start-Sleep -Milliseconds 1200
[void](Send-Cmd 'AT+CWMODE?' 600)
[void](Send-Cmd ('AT+CWSAP="' + $Ssid + '","' + $Pwd + '",5,3') 3000)
Start-Sleep -Milliseconds 1000
[void](Send-Cmd 'AT+CIPAP?' 600)

# ================= 2. join SoftAP from PC =================
Log "connecting PC WiFi to SoftAP '$Ssid' ..."
$joined = Connect-Wlan $Ssid
Log "wifi joined = $joined"
if (-not $joined) {
    Log "RESULT: FAIL (PC could not join SoftAP -- is the module AP up?)"
    $sp.Close(); exit 1
}
$pcIp = ''
for ($i = 0; $i -lt 20; $i++) {
    $pcIp = Get-WlanIp
    if ($pcIp) { break }
    Start-Sleep -Milliseconds 600
}
Log "PC WLAN IP = '$pcIp'"
if (-not $pcIp) {
    Log "RESULT: FAIL (PC joined '$Ssid' but got no 192.168.4.x address -- DHCP?)"
    $sp.Close(); exit 1
}

# ================= 3. UDP local port 123, remote-changeable =================
$cipStarted = $false
for ($i = 0; $i -lt 3; $i++) {
    Start-Sleep -Milliseconds 400
    $r = Send-Cmd ('AT+CIPSTART="UDP","' + $pcIp + '",123,123,2') 2500
    if ($r -match 'OK|CONNECT') { $cipStarted = $true; break }
    Log "CIPSTART retry $($i+1) ..."
}
if (-not $cipStarted) {
    Log "RESULT: FAIL (AT+CIPSTART UDP local port 123 rejected)"
    $sp.Close(); exit 1
}

# ================= 4. send UDP NTP request, answer +IPD via AT+CIPSEND =========
$udp = New-Object System.Net.Sockets.UdpClient
$udp.Client.ReceiveTimeout = 150
$bound123 = $false
try {
    $udp.Client.Bind((New-Object System.Net.IPEndPoint ([System.Net.IPAddress]::Any, 123)))
    $bound123 = $true
    Log "UDP socket bound to local port 123"
} catch {
    $udp.Client.Bind((New-Object System.Net.IPEndPoint ([System.Net.IPAddress]::Any, 0)))
    Log "UDP port 123 busy; bound to random port (mode 2 must update remote)"
}
$target = New-Object System.Net.IPEndPoint ([System.Net.IPAddress]::Parse('192.168.4.1'), 123)
$req = New-NtpRequest (Get-Date)
Start-Sleep -Milliseconds 400
[void]$udp.Send($req, $req.Length, $target)
Log "UDP NTP request sent to 192.168.4.1:123 (48 bytes)"

$reply = $null
$deadline = (Get-Date).AddSeconds(8)
$ipdCount = 0
while ((Get-Date) -lt $deadline) {
    Pump 60
    $t = (BufText)
    $m = [regex]::Match($t, '\+IPD,(\d+):', 'IgnoreCase')
    if ($m.Success) {
        $need = [int]$m.Groups[1].Value
        $start = $m.Index + $m.Length
        if ($script:buf.Count -ge ($start + $need)) {
            $payload = New-Object byte[] $need
            for ($i = 0; $i -lt $need; $i++) { $payload[$i] = $script:buf[$start + $i] }
            $script:buf.RemoveRange(0, $start + $need)
            $ipdCount++
            $hex = ($payload | ForEach-Object { $_.ToString('X2') }) -join ' '
            Log "[+IPD #$ipdCount len=$need] $hex"
            if ($need -ge 48 -and $payload[0] -eq 0x1B) {
                $sp.Write("AT+CIPSEND=$need`r`n")
                Pump 400
                $t2 = (TakeText)
                foreach ($ln in (($t2 -replace "`r", '') -split "`n")) { if ($ln.Trim()) { Log "   $($ln.Trim())" } }
                $resp = New-Object byte[] 48
                $resp[0] = 0x24; $resp[1] = 2; $resp[2] = 6; $resp[3] = 0xEC
                $resp[10] = 1
                [byte[]]$rid = @(0x57, 0x49, 0x46, 0x49)
                [Array]::Copy($rid, 0, $resp, 12, 4)
                [Array]::Copy($payload, 40, $resp, 24, 8)
                $now = Get-Date
                $unix = [long](($now.ToUniversalTime() - [datetime]'1970-01-01').TotalSeconds)
                $sec = [uint32](($unix + 2208988800) -band 0xFFFFFFFF)
                $fr = [uint32](($now.ToUniversalTime().Millisecond / 1000.0) * 4294967296.0)
                $sb = [BitConverter]::GetBytes($sec); [Array]::Reverse($sb)
                $fb = [BitConverter]::GetBytes($fr); [Array]::Reverse($fb)
                [Array]::Copy($sb, 0, $resp, 32, 4); [Array]::Copy($fb, 0, $resp, 36, 4)
                [Array]::Copy($sb, 0, $resp, 40, 4); [Array]::Copy($fb, 0, $resp, 44, 4)
                $sp.Write($resp, 0, $resp.Length)
                Log "   -> NTP reply sent via AT+CIPSEND"
            }
        }
    } else {
        Start-Sleep -Milliseconds 40
    }
    try {
        $ep = New-Object System.Net.IPEndPoint ([System.Net.IPAddress]::Any, 0)
        $reply = $udp.Receive([ref]$ep)
        Log "UDP reply from $($ep.Address):$($ep.Port) len=$($reply.Length)"
        break
    } catch [System.Net.Sockets.SocketException] { }
}

if ($reply -and $reply.Length -ge 48) {
    $b = $reply
    $li = ($b[0] -shr 6) -band 3
    $vn = ($b[0] -shr 3) -band 7
    $mode = $b[0] -band 7
    $stratum = $b[1]
    $refid = [Text.Encoding]::ASCII.GetString($b, 12, 4)
    Log ("RESULT: PASS  reply LI=$li VN=$vn Mode=$mode stratum=$stratum refid='$refid'")
} else {
    Log "RESULT: FAIL  no UDP reply received (see +IPD above)"
}

# ================= 5. restore WiFi =================
if ($origSsid) {
    Log "restoring WiFi to '$origSsid' ..."
    netsh wlan connect name="$origSsid" ssid="$origSsid" | Out-Null
}
[void](Send-Cmd 'AT+CIPCLOSE' 600)
$sp.Close()
$udp.Close()
Log "=== done ==="
