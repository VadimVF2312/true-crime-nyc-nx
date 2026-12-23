# Builds the Nintendo Switch NRO from your own disc's default.xbe, in three steps:
#   1. the host tools (xbe_recomp, grid_patch) with devkitPro's msys2 clang,
#   2. the x86 -> C++ recompilation of default.xbe into generated/<region>,
#   3. the AArch64 build with devkitA64 + libnx, packaged as an NRO.
# The disc is recognised from the XBE's SHA-1 (US NTSC, PAL, PAL Fr/Es/It or German PAL).
#
#   powershell -ExecutionPolicy Bypass -File platform\switch\build-switch.ps1 [-Xbe assets\default.xbe] [-Jobs 8]
param(
    [string]$Xbe = "",
    [int]$Jobs = 8,
    [string]$DevkitPro = "C:\devkitPro"
)
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
$bash = Join-Path $DevkitPro "msys2\usr\bin\bash.exe"
if (-not (Test-Path $bash)) { throw "devkitPro with msys2 was not found at $DevkitPro" }

if (-not $Xbe) {
    foreach ($candidate in "assets\default.xbe", "assets-pal-eu\default.xbe", "assets-pal\default.xbe", "assets-pal-de\default.xbe") {
        if (Test-Path (Join-Path $repo $candidate)) { $Xbe = Join-Path $repo $candidate; break }
    }
}
if (-not $Xbe -or -not (Test-Path $Xbe)) { throw "default.xbe not found: put your disc's files in assets\ or pass -Xbe" }
$Xbe = (Resolve-Path $Xbe).Path

$sha1 = (Get-FileHash $Xbe -Algorithm SHA1).Hash.ToLower()
$regions = @{
    "0ca011f37a49a6f372012c4a5103951ff955af66" = @{ Name = "US NTSC"; Config = "game.toml"; Gen = "game"; Patch = "ntsc"; Flag = "" }
    "bd30774d7048a9129b1776e626c75480658d84d8" = @{ Name = "PAL"; Config = "game-pal.toml"; Gen = "game-pal"; Patch = "pal"; Flag = "-DTCNYC_PAL=ON" }
    "569ddfb481d929f55a4e37f0322b4f6f59baadff" = @{ Name = "PAL Fr/Es/It"; Config = "game-pal-eu.toml"; Gen = "game-pal-eu"; Patch = "pal_eu"; Flag = "-DTCNYC_PAL_EU=ON" }
    "3b3e9ff60c8b0b8422c862b9c9bc352c4c6fe900" = @{ Name = "German PAL"; Config = "game-pal-de.toml"; Gen = "game-pal-de"; Patch = "pal_de"; Flag = "-DTCNYC_PAL_DE=ON" }
}
$r = $regions[$sha1]
if (-not $r) { throw "Unsupported default.xbe (SHA-1 $sha1)" }
Write-Host "Disc: $($r.Name)"

$partitions = [int]((Select-String -Path "$repo\config\$($r.Config)" -Pattern '^partitions\s*=\s*(\d+)').Matches[0].Groups[1].Value)

function Invoke-Msys([string]$command) {
    $env:DEVKITPRO = "/opt/devkitpro"
    & $bash -lc "cd '$($repo -replace '\\','/')' && $command"
    if ($LASTEXITCODE -ne 0) { throw "failed: $command" }
}
$xbeUnix = $Xbe -replace '\\', '/'

Write-Host "1/3 host tools"
Invoke-Msys "/usr/bin/cmake -S platform/switch/tools -B out/switch-tools -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang >/dev/null && /usr/bin/cmake --build out/switch-tools"

Write-Host "2/3 recompiling default.xbe ($partitions partitions)"
Invoke-Msys "out/switch-tools/xbe_recomp.exe config/$($r.Config) '$xbeUnix' generated/$($r.Gen) --xdk sdk/xdk && out/switch-tools/grid_patch_$($r.Patch).exe generated/$($r.Gen) $partitions"

Write-Host "3/3 AArch64 build (this takes a while)"
Invoke-Msys "/usr/bin/cmake -S platform/switch -B out/switch-$($r.Gen) -G Ninja -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release $($r.Flag) && /usr/bin/ninja -C out/switch-$($r.Gen) -j $Jobs"

Get-ChildItem "$repo\out\switch-$($r.Gen)\*.nro" | ForEach-Object { Write-Host "NRO: $($_.FullName)" }
