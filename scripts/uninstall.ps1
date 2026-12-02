param(
    [string]$GameDir = "C:\Program Files (x86)\Steam\steamapps\common\King of Fighters XIII",
    [switch]$KeepConfig
)

$ErrorActionPreference = "Stop"
$files = @("dinput8.dll", "Tolk.dll", "nvdaControllerClient32.dll", "SAAPI32.dll", "dolapi32.dll", "kof13_a11y.log", "kof13_a11y.prev.log")
if (-not $KeepConfig) { $files += "kof13_a11y.ini" }

foreach ($f in $files) {
    $p = Join-Path $GameDir $f
    if (Test-Path $p) {
        Remove-Item -Force $p
        Write-Host "Removed: $p"
    }
}
Write-Host "KOF XIII Accessibility Mod uninstalled cleanly. Original game files remain untouched."
