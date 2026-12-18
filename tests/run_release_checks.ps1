<#
    Project: Haiku Terra Sound
    File: run_release_checks.ps1
    Purpose: Run the offline lint and regression release gate on Windows.
    Responsibilities: Preserve native failure status and stop on failed checks.
    This file intentionally does NOT build native drivers, install or reboot.
#>
[CmdletBinding()]
param()
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    & (Join-Path $PSScriptRoot 'run_host_tests.ps1')
    foreach ($script in @('run_pch_i2c_tests.py', 'run_r52_reference_tests.py',
            'run_r52_codec_sequence_tests.py', 'test_firmware_parsers.py',
            'run_startup_tests.py', 'run_beta6_compile.py',
            'run_release_lint.py')) {
        & python (Join-Path $PSScriptRoot $script)
        if ($LASTEXITCODE -ne 0) { throw "$script failed with status $LASTEXITCODE" }
    }
} finally {
    Pop-Location
}
Write-Output 'All offline release checks passed.'
# end of run_release_checks.ps1
