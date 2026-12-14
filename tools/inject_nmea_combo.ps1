<#
.SYNOPSIS
    单一 COM 口同时注入模拟 NMEA 并抓取板端日志（CH340 的 TX 接 PC7、RX 接 PA9 的临时接法）。
.DESCRIPTION
    每秒发送 $GNRMC + $GNGGA（status=A，正确校验和），同时把收到的板端日志按时间戳写入文件。
.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\inject_nmea_combo.ps1 -Com COM9 -Baud 115200 -Seconds 120 -OutFile "$env:TEMP\nmea_combo.log"
#>
param(
    [string]$Com = 'COM9',
    [int]$Baud = 115200,
    [int]$Seconds = 120,
    [string]$OutFile = "$env:TEMP\nmea_combo.log"
)

$ErrorActionPreference = 'Stop'

function Get-NmeaChecksum([string]$body) {
    $x = 0
    foreach ($ch in $body.ToCharArray()) { $x = $x -bxor [int][char]$ch }
    return ('{0:X2}' -f $x)
}

function New-NmeaSentence([string]$body) {
    return '$' + $body + '*' + (Get-NmeaChecksum $body) + "`r`n"
}

$sp = New-Object System.IO.Ports.SerialPort $Com, $Baud, 'None', 8, 'One'
$sp.ReadTimeout = 50
$sp.WriteTimeout = 1000
$sp.DtrEnable = $false
$sp.RtsEnable = $false

$log = New-Object System.Text.StringBuilder
[void]$log.AppendLine("# inject start $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss.fff') com=$Com baud=$Baud seconds=$Seconds")

$sp.Open()
$start = Get-Date
$deadline = $start.AddSeconds($Seconds)
$next = $start
$rx = New-Object System.Text.StringBuilder
$lastFlush = Get-Date

try {
    while ((Get-Date) -lt $deadline) {
        $now = Get-Date
        if ($now -ge $next) {
            $utc = $now.ToUniversalTime()
            $hhmmss = $utc.ToString('HHmmss') + '.00'
            $ddmmyy = $utc.ToString('ddMMyy')
            $rmc = 'GNRMC,' + $hhmmss + ',A,3958.0000,N,11618.0000,E,0.0,0.0,' + $ddmmyy + ',,,A'
            $gga = 'GNGGA,' + $hhmmss + ',3958.0000,N,11618.0000,E,1,12,0.8,50.0,M,0.0,M,,'
            if ($sp.IsOpen) {
                $sp.Write((New-NmeaSentence $rmc))
                $sp.Write((New-NmeaSentence $gga))
            }
            $next = $next.AddSeconds(1)
        }

        $n = $sp.BytesToRead
        if ($n -gt 0) {
            $buf = New-Object byte[] $n
            [void]$sp.Read($buf, 0, $n)
            [void]$rx.Append([System.Text.Encoding]::ASCII.GetString($buf))
        }

        if (((Get-Date) - $lastFlush).TotalMilliseconds -ge 300) {
            if ($rx.Length -gt 0) {
                $chunk = $rx.ToString()
                [void]$rx.Clear()
                foreach ($line in ($chunk -split "`r?`n")) {
                    if ($line.Trim().Length -gt 0) {
                        [void]$log.AppendLine((Get-Date -Format 'HH:mm:ss.fff') + ' ' + $line.TrimEnd())
                    }
                }
                [System.IO.File]::WriteAllText($OutFile, $log.ToString(), (New-Object System.Text.UTF8Encoding($false)))
            }
            $lastFlush = Get-Date
        }
        Start-Sleep -Milliseconds 20
    }
} finally {
    if ($sp.IsOpen) { $sp.Close() }
    [void]$log.AppendLine("# inject end $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss.fff')")
    [System.IO.File]::WriteAllText($OutFile, $log.ToString(), (New-Object System.Text.UTF8Encoding($false)))
}
Write-Output "done: $OutFile"
