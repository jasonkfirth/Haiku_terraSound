<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_clocked_codec_restart_test.ps1

    Purpose:

        Test whether restarting the RT5650 playback path while the previously
        configured SSP clocks remain active produces audible headphone output.

    Responsibilities:

        - upload and strictly compile the one-shot multi_audio force-stop helper
        - record the physical headphone cable through the local microphone jack
        - force-stop once and run one bounded Media Kit tone
        - preserve build hashes, driver reports, faults, and the recording

    This file intentionally does NOT contain:

        - stored credentials
        - driver installation, firmware loading, or reboot behavior
        - direct codec or SST register writes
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
        'out/playback-evidence/20260728_clocked_codec_restart_pass1',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$sourcePath =
    Join-Path $repoRoot 'tools/haiku/terra_multi_audio_force_stop.cpp'
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$remoteSource = '/boot/home/terra_multi_audio_force_stop.cpp'
$remoteHelper = '/boot/home/terra_multi_audio_force_stop'
$remoteToneHelper =
    '/boot/home/config/non-packaged/bin/terra_media_tone_test'
$capturePath = Join-Path $evidencePath 'microphone-clocked-restart.wav'
$ffmpegOutput = Join-Path $evidencePath 'ffmpeg.stdout.txt'
$ffmpegError = Join-Path $evidencePath 'ffmpeg.stderr.txt'
$ffmpeg = (Get-Command ffmpeg.exe -ErrorAction Stop).Source

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null
Copy-Item -LiteralPath $sourcePath `
    -Destination (Join-Path $evidencePath `
        'terra_multi_audio_force_stop.cpp')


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
    '-std=gnu++17 -isystem /boot/system/develop/headers/private/audio ' +
    '-Wall -Wextra -Wpedantic -Wconversion ' +
    '-Wsign-conversion -Wshadow -Wcast-align=strict -Wold-style-cast ' +
    '-Wzero-as-null-pointer-constant -Wformat=2 -Werror'
$compileCommand =
    'g++ ' + $strictFlags + ' "' + $remoteSource + '" -o "' +
    $remoteHelper + '"; ' +
    'if [ "$?" -ne 0 ]; then exit 1; fi; ' +
    'chmod 0755 "' + $remoteHelper + '"; ' +
    'sha256sum "' + $remoteSource + '" "' + $remoteHelper + '" "' +
    $remoteToneHelper + '"; ' +
    'echo TERRA_CLOCKED_RESTART_BUILD_COMPLETE'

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
if ($compileText -notmatch 'TERRA_CLOCKED_RESTART_BUILD_COMPLETE') {
    throw "The force-stop helper did not compile. See $evidencePath"
}

<#
    The DirectShow identifier is the stable Realtek microphone jack connected
    to the Chromebook headphone output.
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
        'echo TERRA_CLOCKED_RESTART_TEST_BEGIN; ' +
        'echo TERRA_CLOCKED_RESTART_PRE_REPORT; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'codec_playback|sst_pipeline|sst_stream_state|" +
        "sst_interrupt_counts|lpe_audio_gpio_activity'; " +
        '"' + $remoteHelper + '"; ' +
        'stop_status=$?; ' +
        'echo TERRA_CLOCKED_RESTART_FORCE_STOP_STATUS=$stop_status; ' +
        'if [ "$stop_status" -ne 0 ]; then ' +
        'echo TERRA_CLOCKED_RESTART_ABORTED; exit 1; fi; ' +
        'echo TERRA_CLOCKED_RESTART_AFTER_STOP_REPORT; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'codec_playback|sst_pipeline|sst_stream_state|" +
        "sst_interrupt_counts|lpe_audio_gpio_activity'; " +
        'timeout 8 "' + $remoteToneHelper + '" --loud & ' +
        'tone_pid=$!; ' +
        'sleep 0.35; ' +
        'echo TERRA_CLOCKED_RESTART_DURING_TONE_REPORT; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'codec_playback|sst_pipeline|sst_stream_state|" +
        "sst_interrupt_counts|lpe_audio_gpio_activity'; " +
        'wait "$tone_pid"; ' +
        'tone_status=$?; ' +
        'echo TERRA_CLOCKED_RESTART_TONE_STATUS=$tone_status; ' +
        'echo TERRA_CLOCKED_RESTART_POST_REPORT; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'codec_playback|sst_pipeline|sst_stream_state|" +
        "sst_interrupt_counts|lpe_audio_gpio_activity'; " +
        'echo TERRA_CLOCKED_RESTART_CURRENT_BOOT_FAULTS; ' +
        "strings /boot/system/var/log/syslog | grep -E '" +
        "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
        'echo TERRA_CLOCKED_RESTART_TEST_COMPLETE'

    $transcript = & $telnetScript `
        -HostName $HostName `
        -RemoteUser $RemoteUser `
        -Command $remoteCommand `
        -PasswordEnvironmentVariable $PasswordEnvironmentVariable `
        -CommandOverallTimeoutMilliseconds 90000 `
        -CommandQuietTimeoutMilliseconds 8000

    $transcriptPath = Join-Path $evidencePath 'telnet.txt'
    $transcriptText = $transcript -join "`n"
    [System.IO.File]::WriteAllText($transcriptPath, $transcriptText)
    $transcript

    if ($transcriptText -notmatch 'TERRA_CLOCKED_RESTART_TEST_COMPLETE') {
        throw "The bounded restart test did not complete. See $evidencePath"
    }
    if ($transcriptText -notmatch
        'TERRA_CLOCKED_RESTART_FORCE_STOP_STATUS=0') {
        throw "The normal force-stop failed. See $evidencePath"
    }
    if ($transcriptText -notmatch 'TERRA_CLOCKED_RESTART_TONE_STATUS=0') {
        throw "The bounded tone helper failed. See $evidencePath"
    }
} finally {
    if (-not $captureProcess.WaitForExit(20000)) {
        $captureProcess.Kill()
        $captureProcess.WaitForExit()
        throw 'The bounded microphone capture did not exit.'
    }
}

$hashes = Get-FileHash -Algorithm SHA256 -LiteralPath $sourcePath, $capturePath
$hashes | Format-Table -AutoSize | Out-String |
    Set-Content -LiteralPath (Join-Path $evidencePath 'local-hashes.txt')

Get-Item -LiteralPath $capturePath |
    Select-Object FullName, Length, LastWriteTime
$hashes

<# end of run_haiku_clocked_codec_restart_test.ps1 #>
