<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_bounded_playback_capture.ps1

    Purpose:

        Prove normal Media Kit playback at the physical headphone jack with a
        synchronized recording from the connected Windows microphone input.

    Responsibilities:

        - optionally perform the proven whole-image SST load once after reboot
        - record one bounded three-second 440 Hz Media Kit tone
        - capture driver state while playback is active and after it stops
        - reject driver, producer, or current-boot kernel failures
        - produce 440 Hz band statistics and a reviewable spectrogram

    This file intentionally does NOT contain:

        - stored credentials
        - driver installation or reboot behavior
        - codec-local signal generation
        - repeated playback attempts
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
        'out/playback-evidence/20260728_r74_media_kit_pass1',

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
$ffmpeg = (Get-Command ffmpeg.exe -ErrorAction Stop).Source
$capturePath = Join-Path $evidencePath 'microphone-media-kit.wav'
$ffmpegOutput = Join-Path $evidencePath 'ffmpeg.stdout.txt'
$ffmpegError = Join-Path $evidencePath 'ffmpeg.stderr.txt'
$analysisOutput = Join-Path $evidencePath '440hz-band.stdout.txt'
$analysisError = Join-Path $evidencePath '440hz-band.stderr.txt'
$spectrogramPath = Join-Path $evidencePath 'microphone-spectrogram.png'
$transcriptPath = Join-Path $evidencePath 'telnet.txt'

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null

<#
    This is the stable DirectShow endpoint for the Realtek microphone jack
    connected to the Chromebook's headphone cable.
#>
$captureDevice =
    'audio=@device_cm_{33D9A762-90C8-11D0-BD43-00A0C911CE86}' +
    '\wave_{7A21A210-CDDD-46A4-BE7B-FF76A19DCFC2}'
$captureArguments = @(
    '-hide_banner',
    '-nostdin',
    '-y',
    '-f', 'dshow',
    '-i', $captureDevice,
    '-t', '12',
    '-ar', '48000',
    '-ac', '2',
    '-c:a', 'pcm_s16le',
    $capturePath
)

$loadCommand = ''
if ($SafeLoadFirst) {
    <#
        safe-load is one bounded, guarded whole-image operation. It is used
        only because a clean reboot leaves the published driver at runtime
        zero. This script never retries it.
    #>
    $loadCommand =
        'loader=/boot/home/terra_sst_firmware_copy; ' +
        'firmware=/boot/home/config/non-packaged/data/firmware/' +
        'intel/fw_sst_22a8.bin; ' +
        'sha256sum "$loader" "$firmware"; ' +
        'timeout 30 "$loader" "$firmware" ' +
        '/dev/audio/hmulti/terra_sound/0 safe-load; ' +
        'load_status=$?; ' +
        'echo TERRA_PLAYBACK_SAFE_LOAD_STATUS=$load_status; ' +
        'if [ "$load_status" -ne 0 ]; then exit "$load_status"; fi; '
}

<#
    The producer runs in the background so the same Telnet shell can take an
    in-tone state snapshot. The codec insertion sequence is bounded at 700 ms;
    1.5 seconds therefore samples inside the three-second signal interval.
#>
$remoteCommand =
    'echo TERRA_PLAYBACK_CAPTURE_BEGIN; ' + $loadCommand +
    'tone_helper=' +
    '/boot/home/config/non-packaged/bin/terra_media_tone_test; ' +
    'chmod 0755 "$tone_helper"; ' +
    'sha256sum "$tone_helper"; ' +
    'timeout 10 "$tone_helper" --loud --seconds 3 & ' +
    'tone_pid=$!; ' +
    'sleep 1.5; ' +
    'echo TERRA_PLAYBACK_IN_TONE_REPORT; ' +
    'head -n 220 /dev/audio/hmulti/terra_sound/0; ' +
    'wait "$tone_pid"; ' +
    'tone_status=$?; ' +
    'echo TERRA_PLAYBACK_TONE_STATUS=$tone_status; ' +
    'echo TERRA_PLAYBACK_POST_TONE_REPORT; ' +
    'head -n 220 /dev/audio/hmulti/terra_sound/0; ' +
    'echo TERRA_PLAYBACK_CURRENT_BOOT_FAULTS; ' +
    "strings /boot/system/var/log/syslog | grep -E '" +
    "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 160; " +
    'echo TERRA_PLAYBACK_CAPTURE_COMPLETE'

$captureProcess = Start-Process -FilePath $ffmpeg `
    -ArgumentList $captureArguments `
    -WindowStyle Hidden `
    -PassThru `
    -RedirectStandardOutput $ffmpegOutput `
    -RedirectStandardError $ffmpegError

try {
    Start-Sleep -Seconds 1

    $transcript = & $telnetScript `
        -HostName $HostName `
        -RemoteUser $RemoteUser `
        -Command $remoteCommand `
        -PasswordEnvironmentVariable $PasswordEnvironmentVariable `
        -CommandOverallTimeoutMilliseconds 120000 `
        -CommandQuietTimeoutMilliseconds 10000

    $text = $transcript -join "`n"
    [System.IO.File]::WriteAllText($transcriptPath, $text)
    $transcript
} finally {
    if (-not $captureProcess.WaitForExit(20000)) {
        $captureProcess.Kill()
        $captureProcess.WaitForExit()
        throw 'The bounded microphone capture did not exit.'
    }
}

$plainText = [regex]::Replace(
    $text, "$([char]27)\[[0-9;?]*[ -/]*[@-~]", '')

if ($SafeLoadFirst -and
        $plainText -notmatch 'TERRA_PLAYBACK_SAFE_LOAD_STATUS=0') {
    throw "The guarded SST load failed. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_PLAYBACK_TONE_STATUS=0') {
    throw "The bounded Media Kit producer failed. See $transcriptPath"
}
if ($plainText -notmatch
        'driver_build_tag: 2026-07-30-r76-speaker-volume-clock-1') {
    throw "The expected driver was not active. See $transcriptPath"
}
if ($plainText -notmatch
        'codec_policy: automatic_jack_poll=yes poll_ms=250 codec_irq=no ' +
        'worker=running') {
    throw "The production jack worker was not active. See $transcriptPath"
}
if ($plainText -notmatch
        'codec_jack: known=yes present=yes[^\r\n]*prepare=complete ' +
        'jack_type=4 classification=headphone') {
    throw "The production driver did not prepare the connected jack. See $transcriptPath"
}
if ($plainText -notmatch
        'codec_state: initialized=yes playback=yes[\s\S]*' +
        'codec_output: route=headphone headphone_amp=active ' +
        'speaker_amp=stopped') {
    throw "The in-tone report did not show an active codec path. See $transcriptPath"
}
if ($plainText -notmatch
        'sst_stream: allocated=yes running=yes') {
    throw "The in-tone report did not show an active SST stream. See $transcriptPath"
}
if ($plainText -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

<#
    The narrow band measures the generated fundamental. Final proof also
    requires the spectrogram line to align with the bounded producer interval,
    which rejects unrelated steady noise or mains hum.
#>
$analysisArguments = @(
    '-hide_banner',
    '-nostdin',
    '-i', $capturePath,
    '-af', 'bandpass=f=440:w=30,volumedetect',
    '-f', 'null',
    'NUL'
)
$analysisProcess = Start-Process -FilePath $ffmpeg `
    -ArgumentList $analysisArguments `
    -WindowStyle Hidden `
    -PassThru `
    -Wait `
    -RedirectStandardOutput $analysisOutput `
    -RedirectStandardError $analysisError
if ($analysisProcess.ExitCode -ne 0) {
    throw "The 440 Hz analysis failed. See $analysisError"
}

$spectrogramArguments = @(
    '-hide_banner',
    '-nostdin',
    '-y',
    '-i', $capturePath,
    '-lavfi',
    ('showspectrumpic=s=1400x700:legend=1:color=channel:' +
        'scale=log:fscale=log:stop=0'),
    $spectrogramPath
)
$spectrogramProcess = Start-Process -FilePath $ffmpeg `
    -ArgumentList $spectrogramArguments `
    -WindowStyle Hidden `
    -PassThru `
    -Wait `
    -RedirectStandardOutput `
        (Join-Path $evidencePath 'spectrogram.stdout.txt') `
    -RedirectStandardError `
        (Join-Path $evidencePath 'spectrogram.stderr.txt')
if ($spectrogramProcess.ExitCode -ne 0) {
    throw "The spectrogram generation failed. See $evidencePath"
}

Get-Item -LiteralPath $capturePath, $spectrogramPath |
    Select-Object FullName, Length, LastWriteTime
Get-FileHash -Algorithm SHA256 -LiteralPath $capturePath |
    Select-Object Algorithm, Hash, Path
Get-Content -LiteralPath $analysisError |
    Select-String -Pattern 'mean_volume|max_volume'
Write-Output "Evidence: $transcriptPath"
Write-Output 'TERRA_PLAYBACK_CAPTURE_LOCAL_COMPLETE'

<# end of run_haiku_bounded_playback_capture.ps1 #>
