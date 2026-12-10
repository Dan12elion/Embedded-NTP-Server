# Inject simulated $GNRMC sentences into the board USART3 (PC side, no extra packages).
#
# Wiring: USB-UART TXD -> board PB11 (USART3_RX)
#         USB-UART GND -> board GND (common ground required)
#         Do NOT connect 3.3V/5V (board has its own supply)
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\sim_nmea.ps1 -Port COM5 -Seconds 60
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\sim_nmea.ps1 -Port COM5 -Seconds 60 -Status A

param(
    [string]$Port = "COM5",
    [int]$Seconds = 60,
    [ValidateSet("A", "V")][string]$Status = "A",
    [int]$Baud = 38400
)

function Get-NmeaChecksum([string]$body) {
    $c = 0
    foreach ($ch in $body.ToCharArray()) { $c = $c -bxor [int][char]$ch }
    return ('{0:X2}' -f $c)
}

$sp = New-Object System.IO.Ports.SerialPort -ArgumentList @($Port, $Baud, 'None', 8, 'One')
try {
    $sp.Open()
} catch {
    Write-Host "Open $Port failed: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
Write-Host "Opened $Port @ $Baud, sending simulated GNRMC (status=$Status) for $Seconds s..."

$end = (Get-Date).AddSeconds($Seconds)
$n = 0
try {
    while ((Get-Date) -lt $end) {
        $utc = [DateTime]::UtcNow
        $tim = $utc.ToString("HHmmss") + ".000"
        $dat = $utc.ToString("ddMMyy")
        $body = "GNRMC,$tim,$Status,2236.9362,N,11402.3958,E,0.02,45.0,$dat,,,A"
        $line = '$' + $body + '*' + (Get-NmeaChecksum $body)
        $sp.Write($line + "`r`n")
        $n++
        if (($n % 10) -eq 0) { Write-Host ("  sent {0} frames, sample: {1}" -f $n, $line) }
        Start-Sleep -Milliseconds 1000
    }
} finally {
    $sp.Close()
    Write-Host "Done: $n frames sent"
}
