# Sends the NRO to the Switch over Wi-Fi and shows its log here, while the game runs.
# On the console: start hbmenu through title takeover (hold R while starting a game), then press Y (netloader).
# The NRO lands in sdmc:/switch/TrueCrimeNYC/, beside the assets folder, and the log also stays in logs/ there.
#
#   powershell -ExecutionPolicy Bypass -File platform\switch\send-nxlink.ps1 [-Address 192.168.x.y]
param(
    [string]$Address = "",
    [string]$Nro = "",
    [string]$DevkitPro = "C:\devkitPro"
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $Nro) {
    $Nro = Get-ChildItem "$repo\out\switch*\*.nro" | Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $Nro -or -not (Test-Path $Nro)) { throw "No NRO found; build it first (build-switch.ps1)" }
$name = Split-Path $Nro -Leaf
$nxlink = Join-Path $DevkitPro "tools\bin\nxlink.exe"
$args = @("-s", "-p", "TrueCrimeNYC/$name")
if ($Address) { $args += @("-a", $Address) }
$log = Join-Path $repo "out\nxlink-$(Get-Date -Format yyyyMMdd-HHmmss).log"
Write-Host "Sending $name; the log is also saved to $log (Ctrl+C to stop)"
& $nxlink @args $Nro 2>&1 | Tee-Object -FilePath $log
