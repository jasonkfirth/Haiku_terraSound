<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_slot_probe.ps1

    Purpose:

        Record the Terra headphone output while the RT5650 tests one bounded
        DAC1 routing or serial-interface diagnostic.

    Responsibilities:

        - upload and strictly compile the bounded slot helper
        - start one twelve-second stereo DirectShow microphone recording
        - run the installed bounded tone once during each diagnostic selection
        - require exact codec-register restoration and healthy driver status
        - preserve source, build hashes, transcript, and recording

    This file intentionally does NOT contain:

        - stored credentials
        - driver installation, firmware loading, or reboot behavior
        - codec clock, power, digital gain, or depop changes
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
        'out/playback-evidence/20260728_slot_probe_pass1',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD',

    [Parameter()]
    [ValidateSet('Slots', 'Format', 'Length', 'Direct', 'Volume')]
    [string]$Probe = 'Slots'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$slotSourcePath =
    Join-Path $repoRoot 'tools/haiku/terra_rt5650_slot_probe.cpp'
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$remoteSlotSource = '/boot/home/terra_rt5650_slot_probe.cpp'
$remoteSlotHelper = '/boot/home/terra_rt5650_slot_probe'
$remoteToneHelper =
    '/boot/home/config/non-packaged/bin/terra_media_tone_test'
$captureName = switch ($Probe) {
    'Format' { 'microphone-format-probe.wav' }
    'Length' { 'microphone-length-probe.wav' }
    'Direct' { 'microphone-direct-probe.wav' }
    'Volume' { 'microphone-volume-probe.wav' }
    default { 'microphone-slot-probe.wav' }
}
$capturePath = Join-Path $evidencePath $captureName
$ffmpegOutput = Join-Path $evidencePath 'ffmpeg.stdout.txt'
$ffmpegError = Join-Path $evidencePath 'ffmpeg.stderr.txt'
$ffmpeg = (Get-Command ffmpeg.exe -ErrorAction Stop).Source

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null
Copy-Item -LiteralPath $slotSourcePath `
    -Destination (Join-Path $evidencePath 'terra_rt5650_slot_probe.cpp')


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


Send-HaikuFtpFile -LocalPath $slotSourcePath `
    -RemotePath $remoteSlotSource

$strictFlags =
    '-std=gnu++17 -Wall -Wextra -Wpedantic -Wconversion ' +
    '-Wsign-conversion -Wshadow -Wcast-align=strict -Wold-style-cast ' +
    '-Wzero-as-null-pointer-constant -Wformat=2 -Werror'
$compileCommand =
    'g++ ' + $strictFlags + ' "' + $remoteSlotSource + '" -o "' +
    $remoteSlotHelper + '"; ' +
    'if [ "$?" -ne 0 ]; then exit 1; fi; ' +
    'chmod 0755 "' + $remoteSlotHelper + '"; ' +
    'sha256sum "' + $remoteSlotSource + '" "' + $remoteSlotHelper + '" "' +
    $remoteToneHelper + '"; ' +
    'echo TERRA_SLOT_PROBE_BUILD_COMPLETE'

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
if ($compileText -notmatch 'TERRA_SLOT_PROBE_BUILD_COMPLETE') {
    throw "The bounded slot helpers did not compile. See $evidencePath"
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
    '-t', '12',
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

    $probeArgument = switch ($Probe) {
        'Format' { ' --format' }
        'Length' { ' --length' }
        'Direct' { ' --direct' }
        'Volume' { ' --volume' }
        default { '' }
    }
    $stageCount = switch ($Probe) {
        'Format' { 4 }
        'Length' { 4 }
        'Direct' { 1 }
        'Volume' { 1 }
        default { 6 }
    }
    $remoteCommand =
        'echo TERRA_SLOT_PROBE_TEST_BEGIN; ' +
        '"' + $remoteSlotHelper + '"' + $probeArgument + ' & ' +
        'slot_pid=$!; ' +
        'sleep 0.15; ' +
        'tone_status=0; ' +
        'tone_stage=0; ' +
        'while [ "$tone_stage" -lt ' + $stageCount + ' ]; do ' +
        'echo TERRA_SLOT_PROBE_TONE_STAGE=$tone_stage; ' +
        'timeout 5 "' + $remoteToneHelper + '" --loud || tone_status=1; ' +
        'sleep 0.40; ' +
        'tone_stage=$((tone_stage + 1)); ' +
        'done; ' +
        'wait "$slot_pid"; ' +
        'slot_status=$?; ' +
        'echo TERRA_SLOT_PROBE_HELPER_STATUS=$slot_status; ' +
        'echo TERRA_SLOT_PROBE_TONE_STATUS=$tone_status; ' +
        'echo TERRA_SLOT_PROBE_POST_REPORT; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'codec_register_route|codec_register_serial|sst_pipeline|" +
        "sst_interrupt_counts|lpe_audio_gpio_activity'; " +
        'echo TERRA_SLOT_PROBE_CURRENT_BOOT_FAULTS; ' +
        "strings /boot/system/var/log/syslog | grep -E '" +
        "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
        'echo TERRA_SLOT_PROBE_TEST_COMPLETE'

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
} finally {
    if (-not $captureProcess.WaitForExit(20000)) {
        $captureProcess.Kill()
        $captureProcess.WaitForExit()
        throw 'The bounded microphone capture did not exit.'
    }
}

$plainText = [regex]::Replace(
    $transcriptText, "$([char]27)\[[0-9;?]*[ -/]*[@-~]", '')
$stagePrefix = switch ($Probe) {
    'Format' { 'TERRA_FORMAT_PROBE_STAGE' }
    'Length' { 'TERRA_LENGTH_PROBE_STAGE' }
    'Direct' { 'TERRA_DIRECT_PROBE_STAGE' }
    default { 'TERRA_SLOT_PROBE_STAGE' }
}
$restorePattern = switch ($Probe) {
    'Format' { 'TERRA_FORMAT_PROBE_RESTORED value=0x8123' }
    'Length' { 'TERRA_LENGTH_PROBE_RESTORED value=0x8123' }
    'Direct' { 'TERRA_DIRECT_PROBE_RESTORED value=0x4000' }
    default { 'TERRA_SLOT_PROBE_RESTORED value=0x0123' }
}
for ($index = 0; $index -lt $stageCount; $index++) {
    if ($plainText -notmatch
            "$stagePrefix index=$index ") {
        throw "Diagnostic stage $index did not complete. See $transcriptPath"
    }
}
if ($plainText -notmatch $restorePattern) {
    throw "The helper did not restore the codec register. See $transcriptPath"
}
$remoteOperationFailed =
    ($plainText -notmatch 'TERRA_SLOT_PROBE_HELPER_STATUS=0') -or
    ($plainText -notmatch 'TERRA_SLOT_PROBE_TONE_STATUS=0')
if ($remoteOperationFailed) {
    throw "A bounded remote operation failed. See $transcriptPath"
}
if ($plainText -notmatch 'codec_register_serial:.*tdm4=0x0123') {
    throw "The post-test report did not retain TDM_CTRL4. See $transcriptPath"
}
if ($plainText -notmatch 'codec_register_route:.*hpo=0x4000') {
    throw "The post-test report did not retain HPO_MIXER. See $transcriptPath"
}
if ($plainText -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

Get-Item -LiteralPath $capturePath |
    Select-Object FullName, Length, LastWriteTime
Get-FileHash -Algorithm SHA256 -LiteralPath $capturePath |
    Select-Object Algorithm, Hash, Path
Write-Output "Evidence: $evidencePath"
Write-Output 'TERRA_SLOT_PROBE_LOCAL_COMPLETE'

<# end of run_haiku_slot_probe.ps1 #>
