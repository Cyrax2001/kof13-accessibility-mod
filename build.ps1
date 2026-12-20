<#
.SYNOPSIS
    Builds KOF XIII Accessibility Mod (32-bit x86 dinput8.dll) using LLVM (clang++ / lld-link / llvm-dlltool)
    and either Visual Studio Build Tools or an xwin Windows SDK.
#>
param(
    [string]$LlvmBin   = $env:LLVM_BIN,
    [string]$MsvcInc   = $env:MSVC_INCLUDE,
    [string]$KitInc    = $env:WINSDK_INCLUDE
)

$ErrorActionPreference = "Stop"

$Root     = Split-Path -Parent $MyInvocation.MyCommand.Path
$SrcDir   = Join-Path $Root "src"
$LibDir   = Join-Path $Root "libs"
$BuildDir = Join-Path $Root "build"

New-Item -ItemType Directory -Force -Path $LibDir, $BuildDir | Out-Null

function Resolve-LlvmTool([string]$toolName, [string]$hintDir) {
    $candidates = @()
    if ($hintDir) { $candidates += (Join-Path $hintDir $toolName) }
    $candidates += @(
        (Join-Path $env:LOCALAPPDATA "Programs\LLVM\bin\$toolName"),
        "C:\Program Files\LLVM\bin\$toolName",
        "C:\Program Files (x86)\LLVM\bin\$toolName"
    )
    foreach ($c in $candidates) {
        if ($c -and (Test-Path $c)) { return $c }
    }
    $cmd = Get-Command $toolName -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    throw "Could not find $toolName. Install LLVM or pass -LlvmBin <path> / set `$env:LLVM_BIN."
}

function Find-LatestSubdir([string[]]$globs) {
    foreach ($g in $globs) {
        $found = Get-Item $g -ErrorAction SilentlyContinue | Sort-Object Name -Descending | Select-Object -First 1
        if ($found) { return $found.FullName }
    }
    return $null
}

$Clang   = Resolve-LlvmTool "clang++.exe"      $LlvmBin
$DllTool = Resolve-LlvmTool "llvm-dlltool.exe" $LlvmBin
$LldLink = Resolve-LlvmTool "lld-link.exe"     $LlvmBin
$ReadObj = Resolve-LlvmTool "llvm-readobj.exe" $LlvmBin

$xwinRoots = @()
if ($env:XWIN_ROOT) { $xwinRoots += $env:XWIN_ROOT }
$xwinRoots += (Join-Path $env:LOCALAPPDATA "Programs\xwin-sdk")

if (-not $MsvcInc) {
    $globs = @()
    foreach ($xr in $xwinRoots) { $globs += "$xr\VC\Tools\MSVC\*\include" }
    $globs += @(
        "C:\Program Files\Microsoft Visual Studio\*\*\VC\Tools\MSVC\*\include",
        "C:\Program Files (x86)\Microsoft Visual Studio\*\*\VC\Tools\MSVC\*\include"
    )
    $MsvcInc = Find-LatestSubdir $globs
}
if (-not $KitInc) {
    $globs = @()
    foreach ($xr in $xwinRoots) { $globs += "$xr\Windows Kits\10\Include\*" }
    $globs += "C:\Program Files (x86)\Windows Kits\10\Include\*"
    $KitInc = Find-LatestSubdir $globs
}

if (-not $MsvcInc -or -not (Test-Path $MsvcInc)) {
    throw "Could not locate MSVC headers. Install VS C++ Build Tools / xwin-sdk or pass -MsvcInc <path>."
}
if (-not $KitInc -or -not (Test-Path "$KitInc\um")) {
    throw "Could not locate Windows 10/11 SDK headers. Install Windows SDK / xwin-sdk or pass -KitInc <path>."
}

# 1. Generate clean x86 import libraries (.lib) for standard Windows system DLLs
$defs = @{
    "kernel32" = @"
LIBRARY KERNEL32.dll
EXPORTS
    CloseHandle@4
    CreateEventW@16
    CreateFileW@28
    CreateThread@24
    DeleteCriticalSection@4
    DisableThreadLibraryCalls@4
    EnterCriticalSection@4
    FlushFileBuffers@4
    FlushInstructionCache@12
    FreeLibrary@4
    GetCurrentProcess@0
    GetCurrentProcessId@0
    GetCurrentThreadId@0
    GetFileAttributesW@4
    GetLocalTime@4
    GetModuleFileNameW@12
    GetModuleHandleExW@12
    GetModuleHandleW@4
    GetPrivateProfileIntW@16
    GetPrivateProfileStringW@24
    GetProcAddress@8
    GetSystemDirectoryW@8
    GetTickCount@0
    InitializeCriticalSection@4
    IsBadReadPtr@8
    LeaveCriticalSection@4
    LoadLibraryW@4
    MoveFileExW@12
    MultiByteToWideChar@24
    QueryPerformanceCounter@4
    QueryPerformanceFrequency@4
    SetEvent@4
    SetUnhandledExceptionFilter@4
    Sleep@4
    TryEnterCriticalSection@4
    VirtualAlloc@16
    VirtualFree@12
    VirtualProtect@16
    WaitForSingleObject@8
    WideCharToMultiByte@32
    WriteFile@20
    WritePrivateProfileStringW@16
"@
    "user32" = @"
LIBRARY USER32.dll
EXPORTS
    FindWindowW@8
    GetAsyncKeyState@4
"@
    "ole32" = @"
LIBRARY OLE32.dll
EXPORTS
    CLSIDFromProgID@8
    CoCreateInstance@20
    CoInitializeEx@8
    CoUninitialize@0
"@
    "oleaut32" = @"
LIBRARY OLEAUT32.dll
EXPORTS
    SysAllocString@4
    SysFreeString@4
    VariantInit@4
"@
    "msvcrt" = @"
LIBRARY msvcrt.dll
EXPORTS
    _snprintf
    _snwprintf
    _stricmp
    _strnicmp
    _vsnprintf
    memcmp
    memcpy
    memset
    strchr
    strcmp
    strcpy
    strlen
    strncmp
    strncpy
    strrchr
    strstr
    wcscat
    wcscmp
    wcscpy
    wcsncpy
    wcsrchr
"@
}

Write-Host "[1/3] Generating x86 import libraries..."
$importLibs = @()
foreach ($name in $defs.Keys) {
    $defPath = Join-Path $LibDir "$name.def"
    $libPath = Join-Path $LibDir "$name.lib"
    Set-Content -Path $defPath -Value $defs[$name] -Encoding ASCII
    if ($name -eq "msvcrt") {
        & $DllTool -m i386 -d $defPath -l $libPath
    } else {
        & $DllTool -m i386 -k -d $defPath -l $libPath
    }
    if ($LASTEXITCODE -ne 0) { throw "llvm-dlltool failed for $name" }
    $importLibs += $libPath
}

# 2. Compile C++ sources to 32-bit x86 COFF objects
Write-Host "[2/3] Compiling C++ sources (i686-pc-windows-msvc)..."
$sources = @(
    "crt_minimal.cpp",
    "config.cpp",
    "i18n.cpp",
    "locales\loc_ja.cpp",
    "locales\loc_en.cpp",
    "locales\loc_de.cpp",
    "locales\loc_it.cpp",
    "locales\loc_es.cpp",
    "locales\loc_fr.cpp",
    "locales\loc_zh_cn.cpp",
    "locales\loc_zh_tw.cpp",
    "locales\loc_ko.cpp",
    "logger.cpp",
    "hook.cpp",
    "speech.cpp",
    "audio_synth.cpp",
    "combat_radar.cpp",
    "audio_desc.cpp",
    "audio_desc_movies.cpp",
    "profile_icons.cpp",
    "phase7_screens.cpp",
    "command_formatter.cpp",
    "ui_reader.cpp",
    "kof_edition.cpp",
    "kof_hooks.cpp",
    "proxy_dinput8.cpp"
)

$cflags = @(
    "--target=i686-pc-windows-msvc",
    "-std=c++17",
    "-finput-charset=UTF-8",
    "-fexec-charset=UTF-8",
    "-O2",
    "-fno-exceptions",
    "-fno-rtti",
    "-fno-stack-protector",
    "-fms-extensions",
    "-fms-compatibility",
    "-DWIN32",
    "-D_WINDOWS",
    "-D_CRT_SECURE_NO_WARNINGS",
    "-D_NO_CRT_STDIO_INLINE",
    "-DWIN32_LEAN_AND_MEAN",
    "-I$SrcDir",
    "-isystem", $MsvcInc,
    "-isystem", "$KitInc\ucrt",
    "-isystem", "$KitInc\um",
    "-isystem", "$KitInc\shared",
    "-Wall", "-Wextra",
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers"
)

$objs = @()
foreach ($src in $sources) {
    $inFile  = Join-Path $SrcDir $src
    $objName = ($src -replace '[\\/]', '_') -replace '\.cpp$', '.obj'
    $objFile = Join-Path $BuildDir $objName
    Write-Host "  CC $src"
    & $Clang @cflags -c $inFile -o $objFile
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $src" }
    $objs += $objFile
}

# 3. Link into 32-bit x86 DLL
Write-Host "[3/3] Linking build\dinput8.dll..."
$outDll  = Join-Path $BuildDir "dinput8.dll"
$defFile = Join-Path $SrcDir "dinput8.def"

& $LldLink `
    /DLL `
    /MACHINE:X86 `
    /NODEFAULTLIB `
    /ENTRY:DllMain@12 `
    /SUBSYSTEM:WINDOWS `
    "/DEF:$defFile" `
    "/OUT:$outDll" `
    @objs `
    @importLibs

if ($LASTEXITCODE -ne 0) { throw "Linking failed" }

Write-Host "`nBuild succeeded: $outDll"
Get-Item $outDll | Select-Object Name, Length, LastWriteTime
Write-Host "`n--- Verifying DLL architecture & exports ---"
& $ReadObj --file-headers --coff-exports $outDll | Select-String -Pattern "Format:|Arch:|AddressSize:|Name:"
