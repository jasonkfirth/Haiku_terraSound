<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_dmic_headphone_diagnostic.ps1

    Purpose:

        Record the physical Terra headphone cable while the RT5650 routes its
        internal DMIC2 source to the already powered headphone output.

    Responsibilities:

        - upload and strictly compile the guarded codec-local route helper
        - make one bounded recording from the connected Windows microphone jack
        - optionally select Linux's direct-DAC HPO route and +36 dB ADC boost
        - require exact codec restoration and preserve the test evidence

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
        'out/playback-evidence/20260728_dmic_direct_headphone_pass1',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD',

    [Parameter()]
    [ValidateSet('Normal', 'Direct')]
    [string]$Route = 'Direct',

    [Parameter()]
    [switch]$HighGain,

    [Parameter()]
    [switch]$AcousticStimulus
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$sourcePath = Join-Path $repoRoot `
    'tools/haiku/terra_rt5650_dmic_headphone_loopback.cpp'
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$remoteSource = '/boot/home/terra_rt5650_dmic_headphone_loopback.cpp'
$remoteHelper = '/boot/home/terra_rt5650_dmic_headphone_loopback'
$ffmpeg = (Get-Command ffmpeg.exe -ErrorAction Stop).Source
$capturePath = Join-Path $evidencePath 'microphone-dmic-headphone.wav'
$ffmpegOutput = Join-Path $evidencePath 'ffmpeg.stdout.txt'
$ffmpegError = Join-Path $evidencePath 'ffmpeg.stderr.txt'
$ffplayOutput = Join-Path $evidencePath 'ffplay.stdout.txt'
$ffplayError = Join-Path $evidencePath 'ffplay.stderr.txt'
$ffplay = if ($AcousticStimulus) {
    (Get-Command ffplay.exe -ErrorAction Stop).Source
} else {
    $null
}

$helperArguments = ''
if ($Route -eq 'Direct') {
    $helperArguments += ' --direct'
}
if ($HighGain) {
    $helperArguments += ' --high-gain'
}

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null
Copy-Item -LiteralPath $sourcePath `
    -Destination (Join-Path $evidencePath `
        'terra_rt5650_dmic_headphone_loopback.cpp')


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
    'sha256sum "' + $remoteSource + '" "' + $remoteHelper + '"; ' +
    'echo TERRA_DMIC_HP_BUILD_COMPLETE'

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
if ($compileText -notmatch 'TERRA_DMIC_HP_BUILD_COMPLETE') {
    throw "The codec-local route helper did not compile. See $evidencePath"
}

<#
    The DirectShow identifier is the Realtek microphone jack connected to the
    Chromebook headphone output. The recording starts before any codec change,
    leaving quiet intervals on both sides of the seven-second diagnostic.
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
    '-t', '11',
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

$stimulusProcess = $null
try {
    Start-Sleep -Seconds 1

    if ($AcousticStimulus) {
        <#
            Start the local speaker before opening Telnet. Its eight-second
            duration overlaps the remote seven-second route despite normal
            network and login latency. The codec-local route remains the only
            electrical path into the cabled Windows microphone input.
        #>
        $stimulusArguments = @(
            '-hide_banner',
            '-f', 'lavfi',
            '-i', 'sine=frequency=1000:sample_rate=48000:duration=8',
            '-nodisp',
            '-autoexit',
            '-volume', '100'
        )
        $stimulusProcess = Start-Process -FilePath $ffplay `
            -ArgumentList $stimulusArguments `
            -WindowStyle Hidden `
            -PassThru `
            -RedirectStandardOutput $ffplayOutput `
            -RedirectStandardError $ffplayError
    }

    $remoteCommand =
        'echo TERRA_DMIC_HP_TEST_BEGIN; ' +
        'sha256sum "' + $remoteHelper + '"; ' +
        '"' + $remoteHelper + '"' + $helperArguments + ' & ' +
        'helper_pid=$!; ' +
        'sleep 0.35; ' +
        'echo TERRA_DMIC_HP_IN_ROUTE_REPORT; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0; ' +
        'wait "$helper_pid"; ' +
        'helper_status=$?; ' +
        'echo TERRA_DMIC_HP_HELPER_STATUS=$helper_status; ' +
        'echo TERRA_DMIC_HP_POST_RESTORE; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'codec_register_route|codec_register_power|" +
        "codec_register_digital|codec_register_serial|" +
        "lpe_audio_gpio_activity'; " +
        'echo TERRA_DMIC_HP_CURRENT_BOOT_FAULTS; ' +
        "strings /boot/system/var/log/syslog | grep -E '" +
        "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
        'echo TERRA_DMIC_HP_TEST_COMPLETE'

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
} finally {
    if ($null -ne $stimulusProcess -and
            -not $stimulusProcess.WaitForExit(12000)) {
        $stimulusProcess.Kill()
        $stimulusProcess.WaitForExit()
    }
    if (-not $captureProcess.WaitForExit(20000)) {
        $captureProcess.Kill()
        $captureProcess.WaitForExit()
        throw 'The bounded microphone capture did not exit.'
    }
}

if ($AcousticStimulus -and $stimulusProcess.ExitCode -ne 0) {
    throw "The acoustic stimulus failed. See $ffplayError"
}

$plainText = [regex]::Replace(
    $text, "$([char]27)\[[0-9;?]*[ -/]*[@-~]", '')
$expectedRoute = if ($Route -eq 'Direct') {
    'direct_dac1'
} else {
    'normal_hpvol'
}
$expectedGain = if ($HighGain) {
    'adc_plus_36_hp_zero'
} else {
    'saved'
}

if ($plainText -notmatch
        "TERRA_DMIC_HP_ENABLED route=$expectedRoute gain=$expectedGain") {
    throw "The codec did not enter the selected route. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_DMIC_HP_RESTORED.*hp=0x1111.*adcboost=0x0000.*' +
        'dig2=0x0800.*ad_da=0x8080.*hpo=0x4000') {
    throw "The helper did not confirm exact restoration. See $transcriptPath"
}
if ($plainText -notmatch 'TERRA_DMIC_HP_HELPER_STATUS=0') {
    throw "The codec-local route helper failed. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_DMIC_HP_IN_ROUTE_REPORT[\s\S]*' +
        'codec_register_power:.*dig2=0x8800') {
    throw "The in-route report missed ADC filter power. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_DMIC_HP_POST_RESTORE[\s\S]*' +
        'codec_register_power:.*dig2=0x0800') {
    throw "The post-route report missed restored power. See $transcriptPath"
}
if ($plainText -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

Get-Item -LiteralPath $capturePath |
    Select-Object FullName, Length, LastWriteTime
Get-FileHash -Algorithm SHA256 -LiteralPath $capturePath |
    Select-Object Algorithm, Hash, Path
Write-Output "Evidence: $transcriptPath"
Write-Output 'TERRA_DMIC_HP_LOCAL_COMPLETE'

<# end of run_haiku_dmic_headphone_diagnostic.ps1 #>
