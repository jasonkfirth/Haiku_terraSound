<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_dac_capture_loopback_test.ps1

    Purpose:

        Observe whether active RT5650 DAC samples return on physical SSP2 RXD
        through Linux's documented DAC MIX filter or direct DAC_REF route.

    Responsibilities:

        - upload and strictly compile the guarded codec loopback helper
        - run one bounded Media Kit tone through the loaded playback pipeline
        - inspect RXD while the verified loopback route is active
        - require exact restoration and preserve one evidence transcript

    This file intentionally does NOT contain:

        - stored credentials
        - firmware loading, driver installation, or reboot behavior
        - headphone amplifier or volume changes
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
        'out/playback-evidence/20260728_dac_capture_loopback_pass1',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD',

    [Parameter()]
    [ValidateSet('Filter', 'DacReference')]
    [string]$Route = 'Filter'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$sourcePath =
    Join-Path $repoRoot 'tools/haiku/terra_rt5650_dac_capture_loopback.cpp'
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$remoteSource = '/boot/home/terra_rt5650_dac_capture_loopback.cpp'
$remoteHelper = '/boot/home/terra_rt5650_dac_capture_loopback'
$remoteToneHelper =
    '/boot/home/config/non-packaged/bin/terra_media_tone_test'
$helperArgument = if ($Route -eq 'DacReference') {
    ' --dac-reference'
} else {
    ''
}

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null
Copy-Item -LiteralPath $sourcePath `
    -Destination (Join-Path $evidencePath `
        'terra_rt5650_dac_capture_loopback.cpp')


function Get-HaikuPassword
{
    $password = [Environment]::GetEnvironmentVariable(
        $PasswordEnvironmentVariable, 'Process')
    if ([string]::IsNullOrEmpty($password)) {
        throw "The $PasswordEnvironmentVariable process variable is not set."
    }

    return $password
}


function Send-HaikuFtpFile
{
    param(
        [Parameter(Mandatory)]
        [string]$LocalPath,

        [Parameter(Mandatory)]
        [string]$RemotePath
    )

    $password = Get-HaikuPassword
    $ftpPath = $RemotePath.Substring('/boot/home'.Length)
    $uri = [Uri]("ftp://{0}{1}" -f $HostName, $ftpPath)
    $request = [System.Net.FtpWebRequest]::Create($uri)
    $request.Method = [System.Net.WebRequestMethods+Ftp]::UploadFile
    $request.Credentials = [System.Net.NetworkCredential]::new(
        $RemoteUser, $password)
    $request.UseBinary = $true
    $request.UsePassive = $true
    $request.KeepAlive = $false
    $request.Timeout = 30000

    $text = [System.IO.File]::ReadAllText($LocalPath).Replace("`r`n", "`n")
    $bytes = [System.Text.UTF8Encoding]::new($false).GetBytes($text)
    $request.ContentLength = $bytes.Length

    $stream = $request.GetRequestStream()
    try {
        $stream.Write($bytes, 0, $bytes.Length)
    } finally {
        $stream.Dispose()
        [Array]::Clear($bytes, 0, $bytes.Length)
        $password = $null
    }

    $response = $request.GetResponse()
    $response.Dispose()
}


Send-HaikuFtpFile -LocalPath $sourcePath -RemotePath $remoteSource

$strictFlags =
    '-std=gnu++17 -Wall -Wextra -Wpedantic -Wconversion ' +
    '-Wsign-conversion -Wshadow -Wcast-align=strict -Wold-style-cast ' +
    '-Wzero-as-null-pointer-constant -Wformat=2 -Werror'
$compileCommand =
    'g++ ' + $strictFlags + ' "' + $remoteSource + '" -o "' +
    $remoteHelper + '"; ' +
    'if [ "$?" -ne 0 ]; then exit 1; fi; ' +
    'chmod 0755 "' + $remoteHelper + '"; ' +
    'sha256sum "' + $remoteSource + '" "' + $remoteHelper + '" "' +
    $remoteToneHelper + '"; ' +
    'echo TERRA_DAC_CAPTURE_BUILD_COMPLETE'

$compileTranscript = & $telnetScript `
    -HostName $HostName `
    -RemoteUser $RemoteUser `
    -Command $compileCommand `
    -PasswordEnvironmentVariable $PasswordEnvironmentVariable `
    -CommandOverallTimeoutMilliseconds 90000 `
    -CommandQuietTimeoutMilliseconds 8000

$compileText = $compileTranscript -join "`n"
[System.IO.File]::WriteAllText(
    (Join-Path $evidencePath 'compile.txt'), $compileText)
if ($compileText -notmatch 'TERRA_DAC_CAPTURE_BUILD_COMPLETE') {
    throw "The codec loopback helper did not compile. See $evidencePath"
}

<#
    The helper starts 200 ms into the one-second tone. The report starts
    100 ms later, leaving 650 ms for codec reads and the 1,024-sample physical
    GPIO observation before the helper restores the saved state.
#>
$remoteCommand =
    'echo TERRA_DAC_CAPTURE_TEST_BEGIN; ' +
    'sha256sum "' + $remoteToneHelper + '" "' + $remoteHelper + '"; ' +
    'timeout 8 "' + $remoteToneHelper + '" --loud & ' +
    'tone_pid=$!; ' +
    'sleep 0.20; ' +
    '"' + $remoteHelper + '"' + $helperArgument + ' & ' +
    'loop_pid=$!; ' +
    'sleep 0.10; ' +
    'echo TERRA_DAC_CAPTURE_IN_PULSE_REPORT; ' +
    'head -n 220 /dev/audio/hmulti/terra_sound/0; ' +
    'wait "$loop_pid"; ' +
    'loop_status=$?; ' +
    'echo TERRA_DAC_CAPTURE_HELPER_STATUS=$loop_status; ' +
    'wait "$tone_pid"; ' +
    'tone_status=$?; ' +
    'echo TERRA_DAC_CAPTURE_TONE_STATUS=$tone_status; ' +
    'echo TERRA_DAC_CAPTURE_POST_RESTORE; ' +
    'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
    "grep -E 'codec_register_power|codec_register_digital|" +
    "codec_register_serial|sst_pipeline|sst_interrupt_counts|" +
    "lpe_audio_gpio_activity'; " +
    'echo TERRA_DAC_CAPTURE_CURRENT_BOOT_FAULTS; ' +
    "strings /boot/system/var/log/syslog | grep -E '" +
    "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
    'echo TERRA_DAC_CAPTURE_TEST_COMPLETE'

$transcript = & $telnetScript `
    -HostName $HostName `
    -RemoteUser $RemoteUser `
    -Command $remoteCommand `
    -PasswordEnvironmentVariable $PasswordEnvironmentVariable `
    -CommandOverallTimeoutMilliseconds 90000 `
    -CommandQuietTimeoutMilliseconds 8000

$transcriptPath = Join-Path $evidencePath 'telnet.txt'
$text = $transcript -join "`n"
[System.IO.File]::WriteAllText($transcriptPath, $text)
$transcript

$plainText = [regex]::Replace(
    $text, "$([char]27)\[[0-9;?]*[ -/]*[@-~]", '')
if ($plainText -notmatch 'TERRA_DAC_CAPTURE_ENABLED') {
    throw "The codec did not enter the capture loopback. See $transcriptPath"
}
if ($Route -eq 'DacReference' -and $plainText -notmatch
        'TERRA_DAC_CAPTURE_ENABLED.*tdm2=0x000c.*' +
        'serial=dac_reference_first') {
    throw "The codec did not select the DAC_REF return path. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_DAC_CAPTURE_RESTORED.*dig2=0x0800') {
    throw "The helper did not confirm exact restoration. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_DAC_CAPTURE_HELPER_STATUS=0') {
    throw "The codec loopback helper failed. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_DAC_CAPTURE_TONE_STATUS=0') {
    throw "The bounded tone helper failed. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_DAC_CAPTURE_IN_PULSE_REPORT[\s\S]*' +
        'codec_register_power:.*dig2=0x8800') {
    throw "The in-pulse report missed ADC filter power. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_DAC_CAPTURE_POST_RESTORE[\s\S]*' +
        'codec_register_power:.*dig2=0x0800') {
    throw "The post-pulse report missed restored power. See $transcriptPath"
}
if ($plainText -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

Write-Output "Evidence: $transcriptPath"
Write-Output 'TERRA_DAC_CAPTURE_LOCAL_COMPLETE'

<# end of run_haiku_dac_capture_loopback_test.ps1 #>
