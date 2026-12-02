param(
    [string]$Version = "v1.0.0",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

$RepoDir    = Split-Path -Parent $PSScriptRoot
$ReleaseDir = Join-Path $RepoDir "release"
$StageDir   = Join-Path $ReleaseDir "KOF13_Accessibility_Mod_$Version"
$ZipPath    = Join-Path $ReleaseDir "KOF13_Accessibility_Mod_$Version.zip"

Write-Host "[1/4] Validating all 9 locale packs..."
& powershell -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "validate_locales.ps1")
if ($LASTEXITCODE -ne 0) { throw "Locale validation failed." }

if (-not $SkipBuild) {
    Write-Host "[2/4] Building dinput8.dll..."
    & powershell -ExecutionPolicy Bypass -File (Join-Path $RepoDir "build.ps1")
    if ($LASTEXITCODE -ne 0) { throw "Build failed." }
} else {
    Write-Host "[2/4] Using existing build\dinput8.dll..."
}

Write-Host "[3/4] Assembling release folder..."
if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir }
if (Test-Path $ZipPath)  { Remove-Item -Force $ZipPath }
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null

Copy-Item -Force (Join-Path $RepoDir "build\dinput8.dll")          (Join-Path $StageDir "dinput8.dll")
$RedistDir = Join-Path $RepoDir "redist\x86"
if (Test-Path $RedistDir) {
    Get-ChildItem -Path $RedistDir -Filter "*.dll" | ForEach-Object {
        Copy-Item -Force $_.FullName (Join-Path $StageDir $_.Name)
    }
}
Copy-Item -Force (Join-Path $RepoDir "docs\README_ES.md")          (Join-Path $StageDir "README_ES.md")
Copy-Item -Force (Join-Path $RepoDir "docs\README_EN.md")          (Join-Path $StageDir "README_EN.md")
Copy-Item -Force (Join-Path $RepoDir "CHANGELOG.md")               (Join-Path $StageDir "CHANGELOG.md")
Copy-Item -Force (Join-Path $RepoDir "LICENSE")                    (Join-Path $StageDir "LICENSE")
Copy-Item -Force (Join-Path $RepoDir "THIRD_PARTY_LICENSES.md")    (Join-Path $StageDir "THIRD_PARTY_LICENSES.md")

Write-Host "[4/4] Creating ZIP archive..."
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($StageDir, $ZipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)

Write-Host "`nRelease archive created: $ZipPath"
Get-Item $ZipPath | Format-Table Name, Length, LastWriteTime -AutoSize
