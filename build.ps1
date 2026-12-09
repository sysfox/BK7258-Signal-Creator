[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [string]$Target = "bk7258",

    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ExtraArgs
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$DefaultSdkDir = (Resolve-Path (Join-Path $ProjectRoot "..\bk_avdk_smp_sdk")).Path -replace '\\', '/'

if (-not $env:SDK_DIR) {
    $SdkDir = $DefaultSdkDir
} else {
    $SdkDir = $env:SDK_DIR -replace '\\', '/'
}

if (-not $env:ARMINO_BASH_TOOLS_PATH) {
    $env:ARMINO_BASH_TOOLS_PATH = "C:/msys64/opt"
}

$PreferredPaths = @(
    "C:\msys64\opt\win_bin",
    "D:\software\miniconda",
    "D:\software\miniconda\Scripts",
    "C:\Program Files\CMake\bin",
    "$env:LOCALAPPDATA\Microsoft\WinGet\Links",
    "C:\msys64\opt\gcc-arm-none-eabi-10.3-2021.10\bin",
    "C:\msys64\usr\bin"
) | Where-Object { Test-Path $_ }

# Ensure MSYSTEM is unset so armino detects native Windows + Ninja
Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
$env:PYTHONDONTWRITEBYTECODE = "1"
$env:PATH = ($PreferredPaths -join ';') + ';' + $env:PATH

$BashExe = "C:/msys64/usr/bin/bash.exe"
$WrapperArg = "ARMINO_TOOL_WRAPPER=$BashExe $SdkDir/tools/build_tools/build.sh"

Push-Location $ProjectRoot
try {
    Write-Host "[BK7258-Signal-Creator] Target: $Target" -ForegroundColor Cyan
    Write-Host "[BK7258-Signal-Creator] SDK_DIR: $SdkDir" -ForegroundColor Cyan
    $ErrorActionPreference = "Continue"
    if ($Target -eq "clean") {
        & make $Target "SDK_DIR=$SdkDir" @ExtraArgs
    } else {
        & make $Target "SDK_DIR=$SdkDir" $WrapperArg @ExtraArgs
    }
    $exitCode = $LASTEXITCODE
} finally {
    Pop-Location
}

exit $exitCode
