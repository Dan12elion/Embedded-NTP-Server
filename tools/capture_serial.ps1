# Capture serial output from the board (e.g. USART1 via CH340) and print with timestamps.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\capture_serial.ps1 -Port COM6 -Baud 115200 -Seconds 90
#   ... -OutFile "$env:TEMP\com6_capture.txt"    # also save to file

param(
    [string]$Port = "COM6",
    [int]$Baud = 115200,
    [int]$Seconds = 60,
    [string]$OutFile = "",
    [switch]$Hex
)

$sp = New-Object System.IO.Ports.SerialPort -ArgumentList @($Port, $Baud, 'None', 8, 'One')
$sp.ReadTimeout = 200
try {
    $sp.Open()
} catch {
    Write-Host "Open $Port failed: $($_.Exception.Message)" -ForegroundColor Red
    exit 1
}
Write-Host "Capturing $Port @ $Baud for $Seconds s ..."
if ($OutFile -ne "") { "capture start: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') port=$Port baud=$Baud" | Add-Content -Path $OutFile -Encoding UTF8 }

$end = (Get-Date).AddSeconds($Seconds)
$buffer = ""
try {
    while ((Get-Date) -lt $end) {
        $chunk = $sp.ReadExisting()
        if ($chunk.Length -gt 0) {
            $buffer += $chunk
            while ($buffer.Contains("`n")) {
                $idx = $buffer.IndexOf("`n")
                $line = $buffer.Substring(0, $idx).TrimEnd("`r")
                $buffer = $buffer.Substring($idx + 1)
                if ($Hex) {
                    $bytes = [System.Text.Encoding]::ASCII.GetBytes($line)
                    $line = ($bytes | ForEach-Object { '{0:X2}' -f $_ }) -join ' '
                }
                $out = "[{0}] {1}" -f (Get-Date).ToString('HH:mm:ss.fff'), $line
                Write-Output $out
                if ($OutFile -ne "") { Add-Content -Path $OutFile -Value $out -Encoding UTF8 }
            }
        } else {
            Start-Sleep -Milliseconds 50
        }
    }
    if ($buffer.Trim().Length -gt 0) {
        $out = "[{0}] {1}" -f (Get-Date).ToString('HH:mm:ss.fff'), $buffer.TrimEnd("`r")
        Write-Output $out
        if ($OutFile -ne "") { Add-Content -Path $OutFile -Value $out -Encoding UTF8 }
    }
} finally {
    $sp.Close()
    if ($OutFile -ne "") { "capture end: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')" | Add-Content -Path $OutFile -Encoding UTF8 }
}
