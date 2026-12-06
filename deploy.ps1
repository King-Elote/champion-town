# Upload the project to the DE10-Nano over the serial console and build it.
# Usage:  .\deploy.ps1 [-Port COM17]
# The board has no network here, so the source goes over as base64 text.
param([string]$Port = "COM17", [string]$Dest = "/home/root/Final_Project")

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$tgz = Join-Path $env:TEMP "champion_town_src.tar.gz"
Push-Location $root
tar -czf $tgz Makefile src README.md fpga/load_fpga.sh
Pop-Location
$b64 = [Convert]::ToBase64String([IO.File]::ReadAllBytes($tgz))
$lines = for ($i = 0; $i -lt $b64.Length; $i += 76) { $b64.Substring($i, [Math]::Min(76, $b64.Length - $i)) }

$p = New-Object System.IO.Ports.SerialPort $Port, 115200, "None", 8, "One"
$p.Encoding = [Text.Encoding]::ASCII
$p.Open()
function Send([string]$s) { $p.Write($s + "`n") }
function Drain([int]$ms) { Start-Sleep -Milliseconds $ms; $p.ReadExisting() }
try {
    $null = Drain 200
    Send "stty -echo; mkdir -p $Dest; cat > /tmp/ct.b64 <<'EOF_CT'"
    $null = Drain 300
    $n = 0
    foreach ($l in $lines) {
        Send $l
        $n++
        if ($n % 20 -eq 0) { $null = Drain 60 }
    }
    Send "EOF_CT"
    $null = Drain 500
    Send "stty echo; base64 -d /tmp/ct.b64 | tar -xzmf - -C $Dest && cd $Dest && make -B 2>&1 | tail -20; echo BUILD_DONE_`$((40+2))"
    $out = ""
    $deadline = (Get-Date).AddSeconds(120)
    while ((Get-Date) -lt $deadline -and -not $out.Contains("BUILD_DONE_42")) {
        $out += Drain 300
    }
    $i = $out.LastIndexOf("EOF_CT")
    if ($i -ge 0) { $out.Substring($i) } else { $out }
} finally { $p.Close() }
