<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_rxd_activity_test.ps1

    Purpose:

        Observe both directions of Terra's physical SSP2 link during one
        bounded Media Kit playback request.

    Responsibilities:

        - optionally perform the proven safe firmware load once after reboot
        - run the existing one-second loud tone helper exactly once
        - read the driver report 350 ms after playback starts
        - preserve the Telnet transcript as local evidence
        - report the bounded producer status and current-boot kernel faults

    This file intentionally does NOT contain:

        - stored credentials
        - codec register writes
        - raw MMIO or partial firmware operations
        - driver installation, reboot, or retry behavior
#>

[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSAvoidUsingPlainTextForPassword', 'PasswordEnvironmentVariable',
    Justification = 'This parameter names an environment variable; it is not a credential.') ]
[CmdletBinding()]
param(
    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$HostName = '192.168.250.3',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$RemoteUser = 'user',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$EvidenceDirectory =
        'out/playback-evidence/20260727_rxd_activity_pass1',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD',

    [Parameter()]
    [switch]$SafeLoadFirst
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null

$loadCommand = ''
if ($SafeLoadFirst) {
    <#
        safe-load is the single guarded whole-image transaction already proven
        on this driver line. It is used only after a reboot leaves runtime at
        zero; the script never retries it.
    #>
    $loadCommand =
        'loader=/boot/home/terra_sst_firmware_copy; ' +
        'firmware=/boot/home/config/non-packaged/data/firmware/' +
        'intel/fw_sst_22a8.bin; ' +
        'sha256sum "$loader" "$firmware"; ' +
        'timeout 30 "$loader" "$firmware" ' +
        '/dev/audio/hmulti/terra_sound/0 safe-load; ' +
        'load_status=$?; ' +
        'echo TERRA_RXD_ACTIVITY_SAFE_LOAD_STATUS=$load_status; ' +
        'if [ "$load_status" -ne 0 ]; then exit "$load_status"; fi; '
}

<#
    The report sampler performs only bounded GPIO reads. Keeping the tone in
    the background lets the same Telnet shell read the report while nonzero
    samples are crossing SSP2, without creating a second remote session.
#>
$remoteCommand =
    'echo TERRA_RXD_ACTIVITY_TEST_BEGIN; ' + $loadCommand +
    'tone_helper=' +
    '/boot/home/config/non-packaged/bin/terra_media_tone_test; ' +
    'chmod 0755 "$tone_helper"; ' +
    'sha256sum "$tone_helper"; ' +
    'timeout 8 "$tone_helper" --loud & ' +
    'tone_pid=$!; ' +
    'sleep 0.35; ' +
    'echo TERRA_RXD_ACTIVITY_IN_TONE_REPORT; ' +
    'head -n 220 /dev/audio/hmulti/terra_sound/0; ' +
    'wait "$tone_pid"; ' +
    'tone_status=$?; ' +
    'echo TERRA_RXD_ACTIVITY_TONE_STATUS=$tone_status; ' +
    'echo TERRA_RXD_ACTIVITY_CURRENT_BOOT_FAULTS; ' +
    "strings /boot/system/var/log/syslog | grep -E '" +
    "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
    'echo TERRA_RXD_ACTIVITY_TEST_COMPLETE'

$transcript = & $telnetScript `
    -HostName $HostName `
    -RemoteUser $RemoteUser `
    -Command $remoteCommand `
    -PasswordEnvironmentVariable $PasswordEnvironmentVariable `
    -CommandOverallTimeoutMilliseconds 90000 `
    -CommandQuietTimeoutMilliseconds 8000

$transcriptPath = Join-Path $evidencePath 'telnet.txt'
[System.IO.File]::WriteAllText($transcriptPath, ($transcript -join "`n"))
$transcript

$text = $transcript -join "`n"
if ($SafeLoadFirst -and
        $text -notmatch 'TERRA_RXD_ACTIVITY_SAFE_LOAD_STATUS=0') {
    throw "The guarded firmware load did not return success. See $transcriptPath"
}
if ($text -notmatch 'TERRA_RXD_ACTIVITY_TONE_STATUS=0') {
    throw "The bounded tone did not return success. See $transcriptPath"
}
if ($text -notmatch
        'lpe_audio_gpio_activity: status=0x00000000 samples=1024.*rxd=') {
    throw "The in-tone report did not include RXD activity. See $transcriptPath"
}
if ($text -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

Write-Output "Evidence: $transcriptPath"
Write-Output 'TERRA_RXD_ACTIVITY_LOCAL_COMPLETE'

<# end of run_haiku_rxd_activity_test.ps1 #>
