<#
    Project: Haiku Terra Sound
    File: run_powershell_lint.ps1
    Purpose: Fail on every unsuppressed PSScriptAnalyzer diagnostic.
    Responsibilities: Scan maintained scripts and retain structured findings.
    This file intentionally does NOT execute the scripts being analyzed.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ModulePath,
    [Parameter(Mandatory)][string]$ReportPath
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Import-Module $ModulePath -ErrorAction Stop
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$findings = @(
    foreach ($directory in @('scripts', 'tools', 'tests')) {
        Get-ChildItem (Join-Path $root $directory) -Filter *.ps1 -Recurse |
            Invoke-ScriptAnalyzer -Severity Error,Warning,Information
    }
)
ConvertTo-Json -InputObject @($findings | Select-Object ScriptPath,Line,Column,
    RuleName,Severity,Message) -Depth 3 | Set-Content -LiteralPath $ReportPath -Encoding UTF8
if ($findings.Count -ne 0) {
    $findings | Format-Table ScriptName,Line,RuleName -AutoSize | Out-String | Write-Output
    throw "PowerShell lint reported $($findings.Count) diagnostics."
}
Write-Output 'PowerShell: no diagnostics.'
# end of run_powershell_lint.ps1
