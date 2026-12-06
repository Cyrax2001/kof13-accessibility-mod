param(
    [string]$SrcDir = (Join-Path (Split-Path -Parent $PSScriptRoot) "src"),
    [string[]]$Langs = @("ja", "en", "de", "it", "es", "fr", "zh_cn", "zh_tw", "ko")
)

$ErrorActionPreference = "Stop"

function Parse-LocaleFile($path) {
    $utf8Strict = New-Object System.Text.UTF8Encoding($false, $true)
    $bytes = [System.IO.File]::ReadAllBytes($path)
    $raw = $utf8Strict.GetString($bytes)

    $lines = $raw -split "`r?`n"
    $sb = New-Object System.Text.StringBuilder
    foreach ($line in $lines) {
        $inStr = $false; $esc = $false; $out = New-Object System.Text.StringBuilder
        for ($i = 0; $i -lt $line.Length; $i++) {
            $c = $line[$i]
            if ($esc) { [void]$out.Append($c); $esc = $false; continue }
            if ($c -eq '\') { [void]$out.Append($c); if ($inStr) { $esc = $true }; continue }
            if ($c -eq '"') { $inStr = -not $inStr; [void]$out.Append($c); continue }
            if (-not $inStr -and $c -eq '/' -and ($i + 1) -lt $line.Length -and $line[$i + 1] -eq '/') { break }
            [void]$out.Append($c)
        }
        [void]$sb.AppendLine($out.ToString())
    }
    $clean = $sb.ToString()
    while ($clean -match '"\s+"') { $clean = [regex]::Replace($clean, '"\s+"', '') }

    $m = [regex]::Match($clean, 'g_locale_[a-z_]+\s*=\s*\{([\s\S]*?)\};')
    if (-not $m.Success) { throw "Could not locate g_locale_* struct in $path" }
    $body = $m.Groups[1].Value
    $blocks = [regex]::Matches($body, '\{([^{}]*)\}')
    if ($blocks.Count -ne 7) { throw "$path has $($blocks.Count) array blocks (expected 7)" }

    $res = @()
    foreach ($b in $blocks) {
        $items = @()
        foreach ($sm in [regex]::Matches($b.Groups[1].Value, '"((?:\\.|[^"\\])*)"')) {
            $items += $sm.Groups[1].Value
        }
        $res += ,$items
    }
    return $res
}

function Get-FormatSpecs($s) {
    $specs = @()
    foreach ($m in [regex]::Matches($s, '%(?:%|[-+0 #]*\d*(?:\.\d+)?[hlL]?[sdifuxXc])')) {
        if ($m.Value -ne '%%') { $specs += $m.Value }
    }
    return ($specs -join "|")
}

$h = Get-Content (Join-Path $SrcDir "i18n.h") -Raw
$enumBody = ([regex]::Match($h, 'enum StrId\s*:\s*int\s*\{([\s\S]*?)\bSTR_COUNT\b')).Groups[1].Value
$enumIds = @([regex]::Matches($enumBody, '\b(STR_[A-Z0-9_]+)\b') | ForEach-Object { $_.Groups[1].Value })

$expected = @($enumIds.Count, 53, 53, 183, 38, 23, 153)
$totalPerLocale = ($expected | Measure-Object -Sum).Sum
$blockNames = @("ui", "cmdDesc", "cmdNumpad", "profileIcons", "charAd", "stageAd", "movieCues")

$esBlocks = Parse-LocaleFile (Join-Path $SrcDir "locales\loc_es.cpp")
Write-Host "Validating locales against master ES pack (STR_COUNT=$($enumIds.Count), $totalPerLocale strings/locale)..."

$errors = 0
foreach ($lang in $Langs) {
    $p = Join-Path $SrcDir "locales\loc_$lang.cpp"
    if (-not (Test-Path $p)) { Write-Host "ERROR: Missing $p"; $errors++; continue }
    try {
        $blocks = Parse-LocaleFile $p
    } catch {
        Write-Host "ERROR parsing $lang : $_"
        $errors++
        continue
    }
    $langErrs = 0
    for ($b = 0; $b -lt 7; $b++) {
        if ($blocks[$b].Count -ne $expected[$b]) {
            Write-Host "ERROR [$lang] $($blockNames[$b]): count=$($blocks[$b].Count), expected=$($expected[$b])"
            $langErrs++
            continue
        }
        for ($i = 0; $i -lt $blocks[$b].Count; $i++) {
            $val = $blocks[$b][$i]
            if ($val.Length -eq 0) {
                $idLabel = if ($b -eq 0) { $enumIds[$i] } else { "$($blockNames[$b])[$i]" }
                Write-Host "ERROR [$lang] Empty string at $idLabel"
                $langErrs++
            }
            if ($lang -ne "es" -and $b -eq 0) {
                $esSpec = Get-FormatSpecs $esBlocks[0][$i]
                $mySpec = Get-FormatSpecs $val
                if ($esSpec -ne $mySpec) {
                    Write-Host "ERROR [$lang] Format mismatch at $($enumIds[$i]): ES='$esSpec' vs $lang='$mySpec'"
                    $langErrs++
                }
            }
        }
    }
    if ($langErrs -eq 0) {
        Write-Host "  PASS [$lang]: $totalPerLocale/$totalPerLocale strings valid UTF-8, exact counts, 100% printf parity"
    } else {
        Write-Host "  FAIL [$lang]: $langErrs errors."
        $errors += $langErrs
    }
}

if ($errors -gt 0) { exit 1 }
exit 0
