<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_r52_pll_test.ps1

    Purpose:

        Record the Terra headphone output while briefly selecting either the
        pinned ChromiumOS R52 MCLK coefficients or an exact BCLK1 reference.

    Responsibilities:

        - upload and strictly compile the bounded PLL-reference helper
        - start one ten-second stereo DirectShow microphone recording
        - run one bounded Media Kit tone while the R52 coefficients are active
        - require exact codec-register restoration and healthy driver status
        - preserve the source, build hash, transcript, and recording

    This file intentionally does NOT contain:

        - stored credentials
        - driver installation, firmware loading, or reboot behavior
        - repeated playback attempts
        - permanent codec configuration changes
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
        'out/playback-evidence/20260728_r52_pll_reference_pass1',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD',

    [Parameter()]
    [ValidateSet('R52', 'Bclk')]
    [string]$Reference = 'R52'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$evidencePath = Join-Path $repoRoot $EvidenceDirectory
$sourcePath = Join-Path $repoRoot 'tools/haiku/terra_rt5650_r52_pll.cpp'
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$remoteSource = '/boot/home/terra_rt5650_r52_pll.cpp'
$remoteHelper = '/boot/home/terra_rt5650_r52_pll'
$captureName = if ($Reference -eq 'Bclk') {
    'microphone-bclk-pll.wav'
} else {
    'microphone-r52-pll.wav'
}
$capturePath = Join-Path $evidencePath $captureName
$ffmpegOutput = Join-Path $evidencePath 'ffmpeg.stdout.txt'
$ffmpegError = Join-Path $evidencePath 'ffmpeg.stderr.txt'
$ffmpeg = (Get-Command ffmpeg.exe -ErrorAction Stop).Source

New-Item -ItemType Directory -Force -Path $evidencePath | Out-Null
Copy-Item -LiteralPath $sourcePath `
    -Destination (Join-Path $evidencePath 'terra_rt5650_r52_pll.cpp')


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

$compileCommand =
    'g++ -std=gnu++17 -Wall -Wextra -Wpedantic -Wconversion ' +
    '-Wsign-conversion -Wshadow -Wcast-align=strict -Wold-style-cast ' +
    '-Wzero-as-null-pointer-constant -Wformat=2 -Werror ' +
    '"' + $remoteSource + '" -o "' + $remoteHelper + '"; ' +
    'chmod 0755 "' + $remoteHelper + '"; ' +
    'sha256sum "' + $remoteSource + '" "' + $remoteHelper + '"; ' +
    'echo TERRA_R52_PLL_BUILD_COMPLETE'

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
if ($compileText -notmatch 'TERRA_R52_PLL_BUILD_COMPLETE') {
    throw "The R52 PLL helper did not compile. See $evidencePath"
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
        'echo TERRA_R52_PLL_TEST_BEGIN; ' +
        'tone_helper=' +
        '/boot/home/config/non-packaged/bin/terra_media_tone_test; ' +
        'sha256sum "$tone_helper" "' + $remoteHelper + '"; ' +
        'timeout 8 "$tone_helper" --loud --seconds 3 & ' +
        'tone_pid=$!; ' +
        'sleep 0.40; ' +
        '"' + $remoteHelper + '"' +
        $(if ($Reference -eq 'Bclk') { ' --bclk' } else { '' }) + '; ' +
        'pll_status=$?; ' +
        'wait "$tone_pid"; ' +
        'tone_status=$?; ' +
        'echo TERRA_R52_PLL_HELPER_STATUS=$pll_status; ' +
        'echo TERRA_R52_PLL_TONE_STATUS=$tone_status; ' +
        'echo TERRA_R52_PLL_POST_REPORT; ' +
        'head -n 220 /dev/audio/hmulti/terra_sound/0 | ' +
        "grep -E 'codec_register_serial|sst_pipeline|" +
        "sst_interrupt_counts|lpe_audio_gpio_activity'; " +
        'echo TERRA_R52_PLL_CURRENT_BOOT_FAULTS; ' +
        "strings /boot/system/var/log/syslog | grep -E '" +
        "PANIC:|page fault|ASSERT FAILED|terra_sound:' | tail -n 120; " +
        'echo TERRA_R52_PLL_TEST_COMPLETE'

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
$enabledPattern = if ($Reference -eq 'Bclk') {
    'TERRA_BCLK_PLL_ENABLED clock=0x4800 pll1=0x1f02 pll2=0x1000'
} else {
    'TERRA_R52_PLL_ENABLED pll1=0x2a82 pll2=0xf000'
}
if ($plainText -notmatch $enabledPattern) {
    throw "The helper did not select the requested PLL reference. See $transcriptPath"
}
if ($plainText -notmatch
        'TERRA_R52_PLL_RESTORED clock=0x4000 pll1=0x0f03 pll2=0x3000') {
    throw "The helper did not restore the saved PLL state. See $transcriptPath"
}
$remoteOperationFailed =
    ($plainText -notmatch 'TERRA_R52_PLL_HELPER_STATUS=0') -or
    ($plainText -notmatch 'TERRA_R52_PLL_TONE_STATUS=0')
if ($remoteOperationFailed) {
    throw "A bounded remote operation failed. See $transcriptPath"
}
if ($plainText -notmatch
        'codec_register_serial:.*pll1=0x0f03 pll2=0x3000') {
    throw "The post-test report did not retain the saved PLL state. See $transcriptPath"
}
if ($plainText -match 'PANIC:|page fault|ASSERT FAILED') {
    throw "The current boot log contains a kernel fault. See $transcriptPath"
}

Get-Item -LiteralPath $capturePath |
    Select-Object FullName, Length, LastWriteTime
Get-FileHash -Algorithm SHA256 -LiteralPath $capturePath |
    Select-Object Algorithm, Hash, Path
Write-Output "Evidence: $evidencePath"
Write-Output 'TERRA_R52_PLL_LOCAL_COMPLETE'

<# end of run_haiku_r52_pll_test.ps1 #>
