<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_haptic_headphone_diagnostic.ps1

    Purpose:

        Record a bounded RT5650 codec-local tone from Terra's headphone jack
        through the connected Windows microphone jack.

    Responsibilities:

        - upload and strictly compile the guarded haptic route helper
        - capture both Windows microphone channels around a jack-prepared test
        - require verified entry and exact restoration of the codec route
        - create band-limited statistics and a spectrogram for review
        - preserve all source, compile, Telnet, and microphone evidence

    This file intentionally does NOT contain:

        - stored credentials
        - SST firmware loading, driver installation, or reboot behavior
        - raw MMIO writes or repeated tests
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
        'out/playback-evidence/20260728_haptic_headphone_jack_prepared_pass8',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$sourcePath = Join-Path $repoRoot `
    'tools/haiku/terra_rt5650_haptic_headphone.cpp'
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$remoteSource = '/boot/home/terra_rt5650_haptic_headphone.cpp'
$remoteHelper = '/boot/home/terra_rt5650_haptic_headphone'
$ffmpeg = (Get-Command ffmpeg.exe -ErrorAction Stop).Source
$capturePath = Join-Path $evidencePath 'microphone-haptic-headphone.wav'
$ffmpegOutput = Join-Path $evidencePath 'ffmpeg.stdout.txt'
$ffmpegError = Join-Path $evidencePath 'ffmpeg.stderr.txt'
$analysisOutput = Join-Path $evidencePath '800hz-band.stdout.txt'
$analysisError = Join-Path $evidencePath '800hz-band.stderr.txt'
$spectrogramPath = Join-Path $evidencePath 'microphone-spectrogram.png'

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null
Copy-Item -LiteralPath $sourcePath `
    -Destination (Join-Path $evidencePath `
        'terra_rt5650_haptic_headphone.cpp')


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

<#
    The recording begins before the compile and codec changes and runs beyond
    the helper's bounded tone. Compile and test share one Telnet process so
    hrev59869 does not tear down an extra telnetd team.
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
    '-t', '15',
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
        'echo TERRA_HAPTIC_HP_TEST_BEGIN; ' +
        'g++ ' + $strictFlags + ' "' + $remoteSource + '" -o "' +
        $remoteHelper + '"; ' +
        'if [ "$?" -ne 0 ]; then exit 1; fi; ' +
        'chmod 0755 "' + $remoteHelper + '"; ' +
        'sha256sum "' + $remoteSource + '" "' + $remoteHelper + '"; ' +
        'echo TERRA_HAPTIC_HP_BUILD_COMPLETE; ' +
        'sha256sum "' + $remoteHelper + '"; ' +
        '"' + $remoteHelper + '" --jack-prepared-right; ' +
        'helper_status=$?; ' +
        'echo TERRA_HAPTIC_HP_HELPER_STATUS=$helper_status; ' +
        'if [ "$helper_status" -ne 0 ]; then exit "$helper_status"; fi; ' +
        'echo TERRA_HAPTIC_HP_POST_RESTORE; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'driver_build_tag|codec_register_route|" +
        "codec_register_power|codec_register_digital|" +
        "codec_register_serial|sst_pipeline|sst_interrupt_counts'; " +
        'echo TERRA_HAPTIC_HP_CURRENT_BOOT_FAULTS; ' +
        "strings /boot/system/var/log/syslog | grep -E '" +
        "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
        'echo TERRA_HAPTIC_HP_TEST_COMPLETE'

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
    [System.IO.File]::WriteAllText(
        (Join-Path $evidencePath 'compile-and-test.txt'), $text)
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

if ($plainText -notmatch 'TERRA_HAPTIC_HP_BUILD_COMPLETE') {
    throw "The codec-local haptic helper did not compile. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_HAPTIC_HP_JACK_PREPARED cbj=0x0[08]06/0x2827 ' +
        'jd3=0x00f0 cp=0x0e06 type=0x000[0-7]') {
    throw "The codec did not classify the wired jack. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_HAPTIC_HP_ENABLED channel=jack-prepared-right ' +
        'frequency_hz=800 ' +
        'duration_ms=2000.*dacctrl=0x0004.*monomix=0x5454.*' +
        'stodac=0x1606.*adac=0x0004.*hpomix=0x001e/0x001e.*' +
        'hpo=0x4000.*haptic=0x1888/0x4c80.*' +
        'cbj=0x0[08]06/0x2827.*jack_type=0x000[0-7].*' +
        'dig1=0x9840.*dig2=0x0a00') {
    throw "The codec did not enter the jack-prepared route. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_HAPTIC_HP_TRIGGERED write=0x9888 read=0x[19]888 ' +
        'busy=0x4c80') {
    throw "The codec did not accept the haptic trigger. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_HAPTIC_HP_RESTORED.*hp=0x1111.*dacctrl=0x0001.*' +
        'stodac=0x1616.*adac=0x0000.*hpomix=0x001e/0x001e.*' +
        'hpo=0x4000.*haptic=0x0111.*/0x0064.*' +
        'cbj=0x0002/0x2827.*jd3=0xf000.*cp=0x0e06.*' +
        'dig1=0x9800.*dig2=0x0800') {
    throw "The helper did not confirm exact restoration. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_HAPTIC_HP_HELPER_STATUS=0') {
    throw "The codec-local DAC1-path test failed. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_HAPTIC_HP_POST_RESTORE[\s\S]*' +
        'codec_register_power:.*dig1=0x9800 dig2=0x0800') {
    throw "The post-test report missed restored codec power. See $transcriptPath"
}
if ($plainText -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

<#
    A 40 Hz-wide bandpass isolates the documented 800 Hz generator. The
    statistics are evidence, not an automatic pass condition: cable hum can
    exist near this band, so coherent spectrogram timing is also reviewed.
#>
$analysisArguments = @(
    '-hide_banner',
    '-nostdin',
    '-i', $capturePath,
    '-af', 'bandpass=f=800:w=40,volumedetect',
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
    throw "The 800 Hz analysis failed. See $analysisError"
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
Write-Output 'TERRA_HAPTIC_HP_LOCAL_COMPLETE'

<# end of run_haiku_haptic_headphone_diagnostic.ps1 #>
