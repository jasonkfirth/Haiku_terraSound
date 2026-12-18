<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_dac_reference_test.ps1

    Purpose:

        Determine whether the active RT5650 playback data is visible through
        Linux's documented DAC_REF return path.

    Responsibilities:

        - run one bounded Media Kit tone through the loaded R72 SST pipeline
        - pulse the RT5650 DAC_REF source for 750 ms
        - capture the physical SSP2 RXD report while the pulse is active
        - verify the codec helper restored the complete TDM Control 2 register
        - preserve one Telnet transcript as local evidence

    This file intentionally does NOT contain:

        - stored credentials
        - firmware loading
        - driver installation or reboot behavior
        - retries or unbounded playback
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
        'out/playback-evidence/20260727_dac_reference_pass1',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null

<#
    The helper starts 200 ms into the one-second tone. The report begins
    another 100 ms later, leaving 650 ms of the guarded pulse for the codec
    snapshot and 1,024-sample GPIO observation.
#>
$remoteCommand =
    'echo TERRA_DAC_REFERENCE_TEST_BEGIN; ' +
    'tone_helper=' +
    '/boot/home/config/non-packaged/bin/terra_media_tone_test; ' +
    'dac_helper=' +
    '/boot/home/terra_sound_stage_20260727_kernel_abi1/out/' +
    'terra_rt5650_dac_reference; ' +
    'sha256sum "$tone_helper" "$dac_helper"; ' +
    'timeout 8 "$tone_helper" --loud & ' +
    'tone_pid=$!; ' +
    'sleep 0.20; ' +
    '"$dac_helper" & ' +
    'dac_pid=$!; ' +
    'sleep 0.10; ' +
    'echo TERRA_DAC_REFERENCE_IN_PULSE_REPORT; ' +
    'head -n 220 /dev/audio/hmulti/terra_sound/0; ' +
    'wait "$dac_pid"; ' +
    'dac_status=$?; ' +
    'echo TERRA_DAC_REFERENCE_HELPER_STATUS=$dac_status; ' +
    'wait "$tone_pid"; ' +
    'tone_status=$?; ' +
    'echo TERRA_DAC_REFERENCE_TONE_STATUS=$tone_status; ' +
    'echo TERRA_DAC_REFERENCE_POST_RESTORE; ' +
    'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
    "grep -E 'codec_register_digital|sst_pipeline|sst_interrupt_counts|" +
    "lpe_audio_gpio_activity'; " +
    'echo TERRA_DAC_REFERENCE_CURRENT_BOOT_FAULTS; ' +
    "strings /boot/system/var/log/syslog | grep -E '" +
    "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
    'echo TERRA_DAC_REFERENCE_TEST_COMPLETE'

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
$plainText = [regex]::Replace(
    $text, "$([char]27)\[[0-9;?]*[ -/]*[@-~]", '')
if ($plainText -notmatch 'TERRA_DAC_REFERENCE_ENABLED') {
    throw "The codec did not enter the DAC_REF diagnostic. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_DAC_REFERENCE_RESTORED value=0x0000') {
    throw "The codec did not confirm exact TDM_CTRL2 restoration. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_DAC_REFERENCE_HELPER_STATUS=0') {
    throw "The DAC_REF helper did not return success. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_DAC_REFERENCE_TONE_STATUS=0') {
    throw "The bounded tone did not return success. See $transcriptPath"
}
if ($plainText -notmatch 'codec_register_digital:.*tdm2=0x000c') {
    throw "The in-pulse report did not observe TDM_CTRL2=0x000c. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_DAC_REFERENCE_POST_RESTORE[\s\S]*' +
        'codec_register_digital:.*tdm2=0x0000') {
    throw "The post-pulse report did not observe TDM_CTRL2=0x0000. See $transcriptPath"
}
if ($plainText -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

Write-Output "Evidence: $transcriptPath"
Write-Output 'TERRA_DAC_REFERENCE_LOCAL_COMPLETE'

<# end of run_haiku_dac_reference_test.ps1 #>
