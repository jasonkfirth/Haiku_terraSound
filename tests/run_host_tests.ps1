<#
    Project: Haiku Terra Sound
    File: run_host_tests.ps1

    Purpose: Build and execute the offline driver regression tests on Windows.
    Responsibilities: Use strict compiler checks and check each native exit code.
    This file intentionally does NOT connect to Haiku or build deployable drivers.
#>

[CmdletBinding()]
param([string]$Compiler = 'g++')

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$compilerPath = (Get-Command $Compiler -CommandType Application -ErrorAction Stop).Source
$repoRoot = Split-Path -Parent $PSScriptRoot
$sourceDir = Join-Path $repoRoot 'haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound'
$outputDir = Join-Path $repoRoot 'build/tests/source-review'
New-Item -ItemType Directory -Path $outputDir -Force | Out-Null

$flags = @(
    '-std=gnu++17', '-O2', '-Wall', '-Wextra', '-Wpedantic', '-Wconversion',
    '-Wsign-conversion', '-Wshadow', '-Wcast-align=strict', '-Wold-style-cast',
    '-Wzero-as-null-pointer-constant', '-Wformat=2', '-Wformat-overflow=2',
    '-Wformat-truncation=2', '-Wduplicated-cond', '-Wduplicated-branches',
    '-Wlogical-op', '-Wnull-dereference', '-Wuseless-cast', '-Werror',
    "-I$PSScriptRoot/haiku_stubs", "-I$sourceDir"
)

foreach ($testName in @('terra_rt5650_codec_test', 'terra_user_copy_test', 'terra_pcm_analysis_test')) {
    $sources = @(Join-Path $PSScriptRoot "$testName.cpp")
    if ($testName -eq 'terra_rt5650_codec_test') {
        $sources += Join-Path $sourceDir 'TerraRt5650Codec.cpp'
    }
    $binary = Join-Path $outputDir "$testName.exe"
    & $compilerPath @flags @sources -o $binary
    if ($LASTEXITCODE -ne 0) { throw "$testName compilation failed" }
    & $binary
    if ($LASTEXITCODE -ne 0) { throw "$testName failed" }
}

$firmwareFlags = $flags + @("-I$PSScriptRoot/firmware_stubs")
$firmwareObject = Join-Path $outputDir 'TerraFirmwareFile.o'
& $compilerPath @firmwareFlags '-DTERRA_TEST_REDIRECT_ALLOCATOR' '-include' `
    "$PSScriptRoot/firmware_stubs/firmware_test_allocator.h" `
    '-c' "$sourceDir/TerraFirmwareFile.cpp" '-o' $firmwareObject
if ($LASTEXITCODE -ne 0) { throw 'Firmware reader compilation failed' }
$firmwareBinary = Join-Path $outputDir 'terra_firmware_file_test.exe'
& $compilerPath @firmwareFlags "$PSScriptRoot/terra_firmware_file_test.cpp" `
    $firmwareObject '-o' $firmwareBinary
if ($LASTEXITCODE -ne 0) { throw 'Firmware reader test compilation failed' }
& $firmwareBinary
if ($LASTEXITCODE -ne 0) { throw 'Firmware reader tests failed' }

# end of run_host_tests.ps1
