<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_r72_bounded_capture.ps1

    Purpose:

        Record the Terra headphone output while running one bounded loud
        Media Kit producer and collecting the post-test driver report.

    Responsibilities:

        - start a ten-second stereo DirectShow recording
        - run the one-second Haiku loud-tone helper through Telnet
        - preserve the Telnet transcript and capture diagnostics
        - stop locally if either bounded operation exceeds its timeout

    This file intentionally does NOT contain:

        - stored credentials
        - firmware loading
        - driver installation or reboot behavior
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
        'out/playback-evidence/20260727_r72_headphone_power_edge',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$ffmpeg = (Get-Command ffmpeg.exe -ErrorAction Stop).Source
$capturePath = Join-Path $evidencePath 'microphone-loud-stereo.wav'
$ffmpegOutput = Join-Path $evidencePath 'ffmpeg.stdout.txt'
$ffmpegError = Join-Path $evidencePath 'ffmpeg.stderr.txt'

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null

<#
    The DirectShow identifier is stable for the Realtek microphone jack used
    by the physical Chromebook headphone cable. It avoids selecting a display
    or USB microphone by a translated friendly name.
#>
$captureDevice =
    'audio=@device_cm_{33D9A762-90C8-11D0-BD43-00A0C911CE86}' +
    '\wave_{7A21A210-CDDD-46A4-BE7B-FF76A19DCFC2}'
$ffmpegArguments = @(
    '-hide_banner',
    '-nostdin',
    '-y',
    '-f', 'dshow',
    '-i', $captureDevice,
    '-t', '10',
    '-ar', '48000',
    '-ac', '2',
    '-c:a', 'pcm_s16le',
    $capturePath
)

$captureProcess = Start-Process -FilePath $ffmpeg `
    -ArgumentList $ffmpegArguments `
    -WindowStyle Hidden `
    -PassThru `
    -RedirectStandardOutput $ffmpegOutput `
    -RedirectStandardError $ffmpegError

try {
    Start-Sleep -Seconds 1

    $remoteCommand =
        'echo TERRA_R72_BOUNDED_LOUD_BEGIN; ' +
        'tone_helper=' +
        '/boot/home/config/non-packaged/bin/terra_media_tone_test; ' +
        'chmod 0755 $tone_helper; ' +
        'sha256sum $tone_helper; ' +
        'timeout 8 $tone_helper --loud; ' +
        'tone_status=$?; ' +
        'echo TERRA_R72_TONE_STATUS=$tone_status; ' +
        'echo TERRA_R72_POST_TONE_REPORT; ' +
        'cat /dev/audio/hmulti/terra_sound/0; ' +
        'echo TERRA_R72_BOOT_FAULTS; ' +
        "strings /boot/system/var/log/syslog | grep -E '" +
        "PANIC|ASSERT|page fault|entered the debugger|terra_sound:' " +
        '| tail -n 100; ' +
        'echo TERRA_R72_BOUNDED_LOUD_COMPLETE'

    $transcript = & $telnetScript `
        -HostName $HostName `
        -RemoteUser $RemoteUser `
        -Command $remoteCommand `
        -PasswordEnvironmentVariable $PasswordEnvironmentVariable `
        -CommandOverallTimeoutMilliseconds 90000 `
        -CommandQuietTimeoutMilliseconds 8000

    [System.IO.File]::WriteAllText(
        (Join-Path $evidencePath 'telnet.txt'),
        ($transcript -join "`n"))
    $transcript
} finally {
    if (-not $captureProcess.WaitForExit(20000)) {
        $captureProcess.Kill()
        $captureProcess.WaitForExit()
        throw 'The bounded microphone capture did not exit.'
    }
}

Get-Item -LiteralPath $capturePath |
    Select-Object FullName, Length, LastWriteTime
Get-FileHash -Algorithm SHA256 -LiteralPath $capturePath |
    Select-Object Algorithm, Hash, Path

<# end of run_haiku_r72_bounded_capture.ps1 #>
