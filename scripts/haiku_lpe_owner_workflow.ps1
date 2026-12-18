<#
    Project: Haiku Terra Sound
    --------------------------

    File: haiku_lpe_owner_workflow.ps1

    Purpose:

        Orchestrate the evidence, build, install, reboot, and verification
        phases for the Intel SST/LPE owner and Terra multi_audio driver.

    Responsibilities:

        - wait for the Terra Chromebook's Telnet service
        - preserve target transcripts and kernel logs locally
        - transfer source and scripts without putting credentials in commands
        - keep capture, installation, reboot, and verification separate

    This file intentionally does NOT contain:

        - stored credentials
        - automatic firmware-copy or MMIO tests
        - automatic progression from one mutating phase to the next
#>

[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSAvoidUsingPlainTextForPassword', 'PasswordEnvironmentVariable',
    Justification = 'This parameter names an environment variable; it is not a credential.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'RemoteUser',
    Justification = 'Read by the nested transport helpers in this script.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'WaitForHostSeconds',
    Justification = 'Read by the nested transport helpers in this script.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'PasswordEnvironmentVariable',
    Justification = 'Read by the nested transport helpers in this script.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'SshHostKey',
    Justification = 'Read by the nested transport helpers in this script.') ]
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('Capture', 'Pack', 'Stage', 'Build', 'Install', 'Reboot', 'Verify')]
    [string]$Phase,

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$HostName = '192.168.250.182',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$RemoteUser = 'user',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$RemoteStage = '/boot/home/terra_sound_stage_20260727_kernel_abi1',

    [Parameter()]
    [ValidateRange(5, 600)]
    [int]$WaitForHostSeconds = 180,

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD',

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$SshHostKey =
        'ssh-ed25519 255 SHA256:4nhpaQSGX3ivXi5yeA7ry81FCAbO+SJokBoF90ukq9E'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..')
$telnetScript = Join-Path $PSScriptRoot 'haiku_telnet.ps1'
$runStamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$outputRoot = Join-Path $repoRoot "out/haiku-lpe-owner5/$runStamp-$Phase"


function Get-HaikuPassword
{
    $password = [Environment]::GetEnvironmentVariable(
        $PasswordEnvironmentVariable, 'Process')
    if ([string]::IsNullOrEmpty($password)) {
        throw "The $PasswordEnvironmentVariable process variable is not set."
    }

    return $password
}


function Wait-HaikuTelnet
{
    $deadline = [DateTime]::UtcNow.AddSeconds($WaitForHostSeconds)

    while ([DateTime]::UtcNow -lt $deadline) {
        $client = [System.Net.Sockets.TcpClient]::new()
        try {
            $result = $client.BeginConnect($HostName, 23, $null, $null)
            if ($result.AsyncWaitHandle.WaitOne(1000)) {
                $client.EndConnect($result)
                return
            }
        } catch {
            # The machine may still be in firmware or early boot.
            Write-Verbose 'Haiku Telnet is not ready; retrying.'
        } finally {
            $client.Dispose()
        }

        Start-Sleep -Seconds 2
    }

    throw "Haiku Telnet did not become reachable within $WaitForHostSeconds seconds."
}


function Invoke-HaikuTelnet
{
    param(
        [Parameter(Mandatory)]
        [string]$RemoteCommand,

        [Parameter(Mandatory)]
        [string]$TranscriptName,

        [Parameter()]
        [int]$TimeoutMilliseconds = 120000,

        [Parameter()]
        [int]$QuietTimeoutMilliseconds = 5000
    )

    if ($RemoteCommand.Contains("`n")) {
        $wrappedCommand = "{`n" + $RemoteCommand + "`n}`n" +
            'terra_status=$?; printf "__TERRA_REMOTE_STATUS__=%s\n" "$terra_status"'
    } else {
        $wrappedCommand = $RemoteCommand + '; terra_status=$?; ' +
            'printf "__TERRA_REMOTE_STATUS__=%s\n" "$terra_status"'
    }

    $telnetArguments = @{
        HostName = $HostName
        RemoteUser = $RemoteUser
        Command = $wrappedCommand
        PasswordEnvironmentVariable = $PasswordEnvironmentVariable
        LoginTimeoutMilliseconds = 30000
        CommandOverallTimeoutMilliseconds = $TimeoutMilliseconds
        CommandQuietTimeoutMilliseconds = $QuietTimeoutMilliseconds
    }
    if ($RemoteCommand.Contains("`n")) {
        $telnetArguments.StreamCommandLines = $true
    } else {
        # Compilation can remain quiet between files. Wait for its explicit
        # status, not a gap in output that could close the session mid-build.
        $telnetArguments.CommandCompletionPattern =
            '__TERRA_REMOTE_STATUS__=[0-9]+'
    }

    $transcript = & $telnetScript @telnetArguments

    $transcriptPath = Join-Path $outputRoot $TranscriptName
    $transcriptText = $transcript -join "`n"
    [System.IO.File]::WriteAllText($transcriptPath, $transcriptText)

    $statusMatch = [regex]::Match(
        $transcriptText, '__TERRA_REMOTE_STATUS__=([0-9]+)')
    if (-not $statusMatch.Success) {
        throw "Remote command status was not returned. See $transcriptPath"
    }

    $remoteStatus = [int]$statusMatch.Groups[1].Value
    if ($remoteStatus -ne 0) {
        throw "Remote command failed with status $remoteStatus. See $transcriptPath"
    }

    $transcript
}


function Get-HaikuFtpRemotePath
{
    param(
        [Parameter(Mandatory)]
        [string]$RemotePath
    )

    $normalizedPath = $RemotePath.Replace('\', '/')

    <#
        The FTP client starts in this account's /boot/home directory. Keep
        transfer URLs relative to that login directory; shell commands still
        use the full filesystem path.
    #>
    if ($normalizedPath -eq '/boot/home') {
        return '/'
    }

    if ($normalizedPath.StartsWith(
            '/boot/home/', [StringComparison]::Ordinal)) {
        return $normalizedPath.Substring('/boot/home'.Length)
    }

    return $normalizedPath
}


function Convert-HaikuUploadFile
{
    param(
        [Parameter(Mandatory)]
        [string]$LocalPath,

        [Parameter(Mandatory)]
        [string]$DestinationPath
    )

    if (-not (Test-Path -LiteralPath $LocalPath -PathType Leaf)) {
        throw "Upload source does not exist: $LocalPath"
    }

    $normalizedDirectory = Split-Path -Parent $DestinationPath
    New-Item -ItemType Directory -Force -Path $normalizedDirectory | Out-Null
    $text = [System.IO.File]::ReadAllText($LocalPath).Replace("`r`n", "`n")
    [System.IO.File]::WriteAllText($DestinationPath, $text,
        [System.Text.UTF8Encoding]::new($false))
}


function Invoke-HaikuFtp
{
    param([Parameter(Mandatory)][string[]]$TransferArguments)

    <#
        FtpWebRequest intermittently rejects Haiku's control replies as a
        protocol violation. curl accepts them and bounds the whole transfer.
        Send credentials through stdin configuration, never argv or a file.
    #>
    $curl = Get-Command curl.exe -ErrorAction Stop
    $password = Get-HaikuPassword
    $credential = $RemoteUser + ':' + $password
    if ($credential.Contains("`r") -or $credential.Contains("`n")) {
        throw 'FTP credentials must not contain line breaks.'
    }
    $configuration = 'user = "' +
        $credential.Replace('\', '\\').Replace('"', '\"') + '"'
    try {
        $configuration | & $curl.Source --config - --silent --show-error `
            --connect-timeout 8 --max-time 90 --disable-epsv --noproxy '*' `
            @TransferArguments
        if ($LASTEXITCODE -ne 0) {
            throw "FTP transfer failed with status $LASTEXITCODE."
        }
    } finally {
        $configuration = $null
        $credential = $null
        $password = $null
    }
}


function Send-HaikuScpUpload
{
    param(
        [Parameter(Mandatory)]
        [System.Collections.IDictionary]$Uploads
    )

    $pscp = Get-Command pscp.exe -ErrorAction Stop
    $passwordFile = Join-Path ([System.IO.Path]::GetTempPath()) (
        'terra-pscp-{0}.pw' -f [System.Guid]::NewGuid().ToString('N'))

    try {
        $utf8WithoutBom = [System.Text.UTF8Encoding]::new($false)
        [System.IO.File]::WriteAllText(
            $passwordFile, (Get-HaikuPassword), $utf8WithoutBom)

        $groups = @{}
        foreach ($entry in $Uploads.GetEnumerator()) {
            $localPath = [string]$entry.Key
            $remotePath = [string]$entry.Value
            $remoteDirectory = $remotePath.Substring(
                0, $remotePath.LastIndexOf('/'))

            if ((Split-Path -Leaf $localPath) -ne
                    $remotePath.Substring($remotePath.LastIndexOf('/') + 1)) {
                throw "SCP upload requires matching file names: $remotePath"
            }

            if (-not $groups.ContainsKey($remoteDirectory)) {
                $groups[$remoteDirectory] =
                    [System.Collections.Generic.List[string]]::new()
            }
            $groups[$remoteDirectory].Add(
                (Resolve-Path -LiteralPath $localPath).Path)
        }

        foreach ($remoteDirectory in $groups.Keys) {
            $arguments = [System.Collections.Generic.List[string]]::new()
            foreach ($argument in @(
                    '-q', '-scp', '-batch', '-P', '22', '-hostkey',
                    $SshHostKey, '-pwfile', $passwordFile)) {
                $arguments.Add($argument)
            }
            foreach ($localPath in $groups[$remoteDirectory]) {
                $arguments.Add($localPath)
            }
            $arguments.Add(
                "${RemoteUser}@${HostName}:$remoteDirectory/")

            & $pscp.Source @arguments
            if ($LASTEXITCODE -ne 0) {
                throw "PSCP upload failed with status $LASTEXITCODE."
            }
        }
    } finally {
        if (Test-Path -LiteralPath $passwordFile) {
            Remove-Item -LiteralPath $passwordFile -Force
        }
    }
}


function Receive-HaikuFtpFile
{
    param(
        [Parameter(Mandatory)]
        [string]$RemotePath,

        [Parameter(Mandatory)]
        [string]$LocalPath
    )

    $ftpPath = Get-HaikuFtpRemotePath -RemotePath $RemotePath
    Invoke-HaikuFtp -TransferArguments @('--output', $LocalPath,
        ("ftp://{0}{1}" -f $HostName, $ftpPath))
}


function Receive-HaikuLogThroughTelnet
{
    param(
        [Parameter(Mandatory)]
        [string]$RemotePath,

        [Parameter(Mandatory)]
        [string]$LocalPath
    )

    $startMarker = '__TERRA_GZIP_BASE64_START__'
    $endMarker = '__TERRA_GZIP_BASE64_END__'
    $remoteCommand = "printf '$startMarker\n'; " +
        "gzip -c '$RemotePath' | base64; " +
        "printf '$endMarker\n'"

    $transcript = & $telnetScript `
        -HostName $HostName `
        -RemoteUser $RemoteUser `
        -Command $remoteCommand `
        -PasswordEnvironmentVariable $PasswordEnvironmentVariable `
        -CommandOverallTimeoutMilliseconds 180000 `
        -CommandQuietTimeoutMilliseconds 3000
    $transcriptText = $transcript -join "`n"

    $pattern = [regex]::Escape($startMarker) +
        '(?<payload>.*?)' + [regex]::Escape($endMarker)
    $match = [regex]::Match(
        $transcriptText, $pattern,
        [System.Text.RegularExpressions.RegexOptions]::Singleline)
    if (-not $match.Success) {
        throw "Compressed log markers were not returned for $RemotePath"
    }

    $base64 = [regex]::Replace(
        $match.Groups['payload'].Value, '[^A-Za-z0-9+/=]', '')
    $compressedBytes = [Convert]::FromBase64String($base64)
    $compressedStream = [System.IO.MemoryStream]::new($compressedBytes)
    $gzipStream = [System.IO.Compression.GZipStream]::new(
        $compressedStream,
        [System.IO.Compression.CompressionMode]::Decompress)
    $destination = [System.IO.File]::Create($LocalPath)
    try {
        $gzipStream.CopyTo($destination)
    } finally {
        $destination.Dispose()
        $gzipStream.Dispose()
        $compressedStream.Dispose()
        [Array]::Clear($compressedBytes, 0, $compressedBytes.Length)
    }
}


New-Item -ItemType Directory -Force -Path $outputRoot | Out-Null
# Only post-reboot verification needs a boot wait. Other phases use the
# bounded authenticated connection directly, avoiding a spare telnetd team.
if ($Phase -eq 'Verify') {
    Wait-HaikuTelnet
}

$driverSource = Join-Path $repoRoot `
    'haiku_overlay/src/add-ons/kernel/drivers/audio/terra_sound'
$toolSource = Join-Path $repoRoot 'tools/haiku'

switch ($Phase) {
    'Capture' {
        $captureCommand = Get-Content -LiteralPath `
            (Join-Path $toolSource 'terra_lpe_owner_capture.sh') -Raw
        Invoke-HaikuTelnet -RemoteCommand $captureCommand `
            -TranscriptName 'capture.txt' -TimeoutMilliseconds 180000 `
            -QuietTimeoutMilliseconds 3000

        $logCandidates = @(
            '/boot/system/var/log/previous_syslog',
            '/boot/system/var/log/syslog'
        )
        foreach ($remoteLog in $logCandidates) {
            $localName = Split-Path -Leaf $remoteLog
            try {
                Receive-HaikuFtpFile -RemotePath $remoteLog `
                    -LocalPath (Join-Path $outputRoot $localName)
            } catch {
                Receive-HaikuLogThroughTelnet -RemotePath $remoteLog `
                    -LocalPath (Join-Path $outputRoot $localName)
            }
        }
    }

    { $_ -eq 'Stage' -or $_ -eq 'Pack' } {
        $uploads = [ordered]@{
            (Join-Path $driverSource 'TerraSound.cpp') =
                "$RemoteStage/src/TerraSound.cpp"
            (Join-Path $driverSource 'TerraFirmwareFile.cpp') =
                "$RemoteStage/src/TerraFirmwareFile.cpp"
            (Join-Path $driverSource 'TerraFirmwareFile.h') =
                "$RemoteStage/src/TerraFirmwareFile.h"
            (Join-Path $repoRoot 'third_party/linux_firmware/intel/fw_sst_22a8.bin') =
                "$RemoteStage/src/fw_sst_22a8.bin"
            (Join-Path $repoRoot 'third_party/linux_firmware/LICENCE.fw_sst_0f28') =
                "$RemoteStage/src/LICENCE.fw_sst_0f28"
            (Join-Path $driverSource 'TerraRt5650Codec.cpp') =
                "$RemoteStage/src/TerraRt5650Codec.cpp"
            (Join-Path $driverSource 'TerraRt5650Codec.h') =
                "$RemoteStage/src/TerraRt5650Codec.h"
            (Join-Path $driverSource 'TerraSoundDiagnostic.h') =
                "$RemoteStage/src/TerraSoundDiagnostic.h"
            (Join-Path $driverSource 'TerraUserCopy.h') =
                "$RemoteStage/src/TerraUserCopy.h"
            (Join-Path $driverSource 'TerraPcmAnalysis.h') =
                "$RemoteStage/src/TerraPcmAnalysis.h"
            (Join-Path $driverSource 'TerraSstLpeClient.cpp') =
                "$RemoteStage/src/TerraSstLpeClient.cpp"
            (Join-Path $driverSource 'TerraSstLpe.cpp') =
                "$RemoteStage/src/TerraSstLpe.cpp"
            (Join-Path $driverSource 'TerraSstLpeModule.cpp') =
                "$RemoteStage/src/TerraSstLpeModule.cpp"
            (Join-Path $driverSource 'TerraSstLpe.h') =
                "$RemoteStage/src/TerraSstLpe.h"
            (Join-Path $driverSource 'TerraSstRegisters.h') =
                "$RemoteStage/src/TerraSstRegisters.h"
            (Join-Path $repoRoot 'tests/terra_rt5650_codec_test.cpp') =
                "$RemoteStage/src/terra_rt5650_codec_test.cpp"
            (Join-Path $repoRoot 'tests/terra_user_copy_test.cpp') =
                "$RemoteStage/src/terra_user_copy_test.cpp"
            (Join-Path $repoRoot 'tests/terra_pcm_analysis_test.cpp') =
                "$RemoteStage/src/terra_pcm_analysis_test.cpp"
            (Join-Path $toolSource 'terra_sst_firmware_copy.cpp') =
                "$RemoteStage/src/terra_sst_firmware_copy.cpp"
            (Join-Path $toolSource 'terra_media_tone_test.cpp') =
                "$RemoteStage/src/terra_media_tone_test.cpp"
            (Join-Path $toolSource 'terra_speaker_self_test.cpp') =
                "$RemoteStage/src/terra_speaker_self_test.cpp"
            (Join-Path $toolSource 'terra_rt5650_haptic_headphone.cpp') =
                "$RemoteStage/src/terra_rt5650_haptic_headphone.cpp"
            (Join-Path $toolSource 'terra_lpe_owner_build.sh') =
                "$RemoteStage/scripts/terra_lpe_owner_build.sh"
            (Join-Path $toolSource 'terra_lpe_owner_install.sh') =
                "$RemoteStage/scripts/terra_lpe_owner_install.sh"
            (Join-Path $toolSource 'terra_lpe_owner_verify.sh') =
                "$RemoteStage/scripts/terra_lpe_owner_verify.sh"
        }

        # One archive avoids a separate short-lived FTP team for every source.
        # Normalize before hashing so CRLF conversion cannot mask a mismatch.
        $payloadRoot = Join-Path $outputRoot 'upload-sources'
        $normalizedFiles = @{}
        foreach ($entry in $uploads.GetEnumerator()) {
            $relativePath = ([string]$entry.Value).Substring($RemoteStage.Length + 1)
            $normalizedFile = Join-Path $payloadRoot $relativePath
            if ([IO.Path]::GetExtension([string]$entry.Key) -eq '.bin') {
                New-Item -ItemType Directory -Path (Split-Path -Parent $normalizedFile) `
                    -Force | Out-Null
                Copy-Item -LiteralPath ([string]$entry.Key) -Destination $normalizedFile
            } else {
                Convert-HaikuUploadFile -LocalPath ([string]$entry.Key) `
                    -DestinationPath $normalizedFile
            }
            $normalizedFiles[[string]$entry.Value] = $normalizedFile
        }
        $archivePath = Join-Path $outputRoot 'source-bundle.tar.gz'
        $tar = Get-Command tar.exe -ErrorAction Stop
        & $tar.Source -czf $archivePath -C $payloadRoot src scripts
        if ($LASTEXITCODE -ne 0) {
            throw "Source archive creation failed with status $LASTEXITCODE."
        }
        $archiveHash = (Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash
        if ($Phase -eq 'Pack') {
            Write-Information -InformationAction Continue -MessageData "Source archive: $archivePath"
            Write-Information -InformationAction Continue -MessageData "SHA256: $archiveHash"
            break
        }
        $prepare = "terra_stage='$RemoteStage'; " +
            'mkdir -p "$terra_stage/src" "$terra_stage/scripts" ' +
            '"$terra_stage/out" "$terra_stage/backups"; ' +
            'ls -ld "$terra_stage" "$terra_stage/src" "$terra_stage/scripts"'
        Invoke-HaikuTelnet -RemoteCommand $prepare `
            -TranscriptName 'prepare-stage.txt'
        $remoteArchive = "$RemoteStage/source-bundle.tar.gz"
        $ftpPath = Get-HaikuFtpRemotePath -RemotePath $remoteArchive
        Invoke-HaikuFtp -TransferArguments @('--upload-file', $archivePath,
            ("ftp://{0}{1}" -f $HostName, $ftpPath))

        $hashCommand = "printf '%s  %s\n' '$archiveHash' '$remoteArchive' " +
            "| sha256sum -c - && tar -xzf '$remoteArchive' -C '$RemoteStage' " +
            "&& sha256sum '$RemoteStage/src/'* " +
            "'$RemoteStage/scripts/'* && echo TERRA_STAGE_COMPLETE"
        $hashTranscript = Invoke-HaikuTelnet -RemoteCommand $hashCommand `
            -TranscriptName 'stage-hashes.txt'
        $hashTranscript
        $remoteHashes = @{}
        foreach ($match in [regex]::Matches(($hashTranscript -join "`n"),
                '([0-9a-fA-F]{64})\s+(/boot/home/[^\r\n]+)')) {
            $remoteHashes[$match.Groups[2].Value.Trim()] =
                $match.Groups[1].Value
        }
        foreach ($entry in $uploads.GetEnumerator()) {
            $normalizedFile = $normalizedFiles[[string]$entry.Value]
            $localHash = (Get-FileHash -LiteralPath $normalizedFile `
                -Algorithm SHA256).Hash
            if ($remoteHashes[[string]$entry.Value] -ne $localHash) {
                throw "Staged source hash mismatch: $($entry.Value)"
            }
        }
        Write-Information -InformationAction Continue -MessageData "Verified $($uploads.Count) staged source/script hashes."
    }

    'Build' {
        $buildCommand = "/bin/sh '$RemoteStage/scripts/terra_lpe_owner_build.sh' " +
            "'$RemoteStage'"
        Invoke-HaikuTelnet -RemoteCommand $buildCommand `
            -TranscriptName 'build.txt' -TimeoutMilliseconds 300000 `
            -QuietTimeoutMilliseconds 30000

        Receive-HaikuFtpFile -RemotePath "$RemoteStage/out/terra_sound" `
            -LocalPath (Join-Path $outputRoot 'terra_sound')
        Receive-HaikuFtpFile -RemotePath "$RemoteStage/out/terra_sst_lpe" `
            -LocalPath (Join-Path $outputRoot 'terra_sst_lpe')
        Receive-HaikuFtpFile `
            -RemotePath "$RemoteStage/out/terra_sst_firmware_copy" `
            -LocalPath (Join-Path $outputRoot 'terra_sst_firmware_copy')
        Receive-HaikuFtpFile `
            -RemotePath "$RemoteStage/out/terra_media_tone_test" `
            -LocalPath (Join-Path $outputRoot 'terra_media_tone_test')
        Receive-HaikuFtpFile `
            -RemotePath "$RemoteStage/out/terra_speaker_self_test" `
            -LocalPath (Join-Path $outputRoot 'terra_speaker_self_test')
        Receive-HaikuFtpFile -RemotePath "$RemoteStage/out/SHA256SUMS" `
            -LocalPath (Join-Path $outputRoot 'SHA256SUMS')

        $manifestLines = Get-Content -LiteralPath `
            (Join-Path $outputRoot 'SHA256SUMS')
        foreach ($line in $manifestLines) {
            if ($line -notmatch '^([0-9a-fA-F]{64})\s+(.+)$') {
                throw "Malformed target hash manifest line: $line"
            }

            $expectedHash = $Matches[1]
            $artifactName = Split-Path -Leaf $Matches[2]
            $artifactPath = Join-Path $outputRoot $artifactName
            if (-not (Test-Path -LiteralPath $artifactPath -PathType Leaf)) {
                throw "Downloaded artifact is missing: $artifactPath"
            }

            $actualHash = (Get-FileHash -LiteralPath $artifactPath `
                -Algorithm SHA256).Hash
            if ($actualHash -ne $expectedHash) {
                throw "Hash mismatch for downloaded artifact: $artifactName"
            }
        }
    }

    'Install' {
        $installCommand = "/bin/sh '$RemoteStage/scripts/terra_lpe_owner_install.sh' " +
            "'$RemoteStage'"
        Invoke-HaikuTelnet -RemoteCommand $installCommand `
            -TranscriptName 'install.txt' -TimeoutMilliseconds 120000 `
            -QuietTimeoutMilliseconds 30000
    }

    'Reboot' {
        try {
            <#
                hrev59869 can panic while deleting a process address space if
                its page cache contains a page in PAGE_STATE_MODIFIED.  A
                roster-driven shutdown deletes every application team and
                greatly widens that known kernel VM failure window.

                The quick path deliberately bypasses application teardown.
                Use it only after the phase has left the SST stream stopped;
                it is the safer reboot mechanism for this specific kernel.
            #>
            Invoke-HaikuTelnet -RemoteCommand 'shutdown -rq' `
                -TranscriptName 'reboot.txt' -TimeoutMilliseconds 30000 `
                -QuietTimeoutMilliseconds 1000
        } catch {
            [System.IO.File]::WriteAllText(
                (Join-Path $outputRoot 'reboot-disconnect.txt'),
                $_.Exception.Message)
        }

        $offlineDeadline = [DateTime]::UtcNow.AddSeconds(45)
        $wentOffline = $false
        while ([DateTime]::UtcNow -lt $offlineDeadline) {
            $client = [System.Net.Sockets.TcpClient]::new()
            try {
                $result = $client.BeginConnect($HostName, 23, $null, $null)
                if (-not $result.AsyncWaitHandle.WaitOne(1000)) {
                    $wentOffline = $true
                    break
                }
                $client.EndConnect($result)
            } catch {
                $wentOffline = $true
                break
            } finally {
                $client.Dispose()
            }
            Start-Sleep -Seconds 1
        }

        if (-not $wentOffline) {
            throw 'The target did not go offline after the reboot request.'
        }
    }

    'Verify' {
        $verifyCommand = "/bin/sh '$RemoteStage/scripts/terra_lpe_owner_verify.sh'"
        Invoke-HaikuTelnet -RemoteCommand $verifyCommand `
            -TranscriptName 'verify.txt' -TimeoutMilliseconds 180000 `
            -QuietTimeoutMilliseconds 30000
    }
}

Write-Information -InformationAction Continue -MessageData "Completed $Phase phase. Evidence: $outputRoot"

<# end of haiku_lpe_owner_workflow.ps1 #>
