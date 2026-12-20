param(
    [string]$GameDir = "",
    [switch]$GlobalMatch
)

$ErrorActionPreference = "Stop"
if ([string]::IsNullOrWhiteSpace($GameDir)) {
    if ($GlobalMatch) {
        $GameDir = "C:\Program Files (x86)\Steam\steamapps\common\THE KING OF FIGHTERS XIII GLOBAL MATCH"
    } else {
        $GameDir = "C:\Program Files (x86)\Steam\steamapps\common\King of Fighters XIII"
    }
}

$RepoDir = Split-Path -Parent $PSScriptRoot
$SrcDll  = Join-Path $RepoDir "build\dinput8.dll"
$DstDll  = Join-Path $GameDir "dinput8.dll"

if (-not (Test-Path $SrcDll)) {
    throw "Built DLL not found at $SrcDll. Run .\build.ps1 first."
}
$hasSe = Test-Path (Join-Path $GameDir "kofxiii.exe")
$hasGm = Test-Path (Join-Path $GameDir "game.exe")
if (-not $hasSe -and -not $hasGm) {
    throw "Neither kofxiii.exe nor game.exe found in $GameDir. Pass -GameDir '<path to KOF XIII>' or -GlobalMatch."
}

Copy-Item -Force $SrcDll $DstDll
Write-Host "Installed: $DstDll"

$RedistDir = Join-Path $RepoDir "redist\x86"
if (Test-Path $RedistDir) {
    Get-ChildItem -Path $RedistDir -Filter "*.dll" | ForEach-Object {
        $dst = Join-Path $GameDir $_.Name
        Copy-Item -Force $_.FullName $dst
        Write-Host "Installed: $dst"
    }
}
Write-Host "Launch KOF XIII normally — kof13_a11y.ini will be created automatically."
