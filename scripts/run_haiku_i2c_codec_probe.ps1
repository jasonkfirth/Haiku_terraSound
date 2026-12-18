#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: run_haiku_i2c_codec_probe.ps1
#
#     Purpose:
#
#         Upload, build, and run the Terra userland I2C codec probe on the
#         Haiku target.
#
#     Responsibilities:
#
#         - copy `tools/haiku/terra_i2c_codec_probe.cpp` to the target
#         - compile it with the target's native `g++`
#         - run the probe against the ACPI-visible I2C5 controller
#
#     This file intentionally does NOT contain:
#
#         - codec register writes
#         - kernel driver installation
#         - reboot commands
#

param(
    [string]$HostName = "192.168.250.182",
    [string]$UserName = "user",
    [Security.SecureString]$Password
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Accept SecureString at the public boundary; legacy FTP/Telnet requires
# plaintext only when constructing the transport input. The environment
# variable remains the default for unattended local sessions.
$plainPassword = if ($null -ne $Password) {
    [Net.NetworkCredential]::new("", $Password).Password
} else {
    $env:HAIKU_TELNET_PASSWORD
}

if ([string]::IsNullOrEmpty($plainPassword)) {
    throw "Set HAIKU_TELNET_PASSWORD for the target session."
}


# --------------------------------------------------------------------------- #
# Upload source                                                              #
# --------------------------------------------------------------------------- #

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$source = Resolve-Path (Join-Path $repoRoot "tools/haiku/terra_i2c_codec_probe.cpp")

$ftpScript = @"
open $HostName
user $UserName $plainPassword
binary
put "$source" /boot/home/terra_i2c_codec_probe.cpp
quit
"@

$ftpScript | ftp -n | Out-Host
if ($LASTEXITCODE -ne 0) { throw "Target transport failed: $LASTEXITCODE" }


# --------------------------------------------------------------------------- #
# Telnet helpers                                                              #
# --------------------------------------------------------------------------- #

function Send-TelnetText {
    param(
        [System.Net.Sockets.NetworkStream]$Stream,
        [string]$Text
    )

    $bytes = [Text.Encoding]::ASCII.GetBytes($Text)
    $Stream.Write($bytes, 0, $bytes.Length)
}


function Read-TelnetText {
    param(
        [System.Net.Sockets.NetworkStream]$Stream,
        [int]$Milliseconds
    )

    $deadline = (Get-Date).AddMilliseconds($Milliseconds)
    $output = [Text.StringBuilder]::new()
    $buffer = New-Object byte[] 1

    while ((Get-Date) -lt $deadline) {
        if (-not $Stream.DataAvailable) {
            Start-Sleep -Milliseconds 50
            continue
        }

        try {
            $count = $Stream.Read($buffer, 0, 1)
        } catch {
            continue
        }

        if ($count -le 0) {
            continue
        }

        $byte = $buffer[0]
        if ($byte -eq 255) {
            $commandBuffer = New-Object byte[] 2
            try {
                [void]$Stream.Read($commandBuffer, 0, 2)
            } catch {
                continue
            }

            $command = $commandBuffer[0]
            $option = $commandBuffer[1]
            if (($command -eq 251) -or ($command -eq 252)) {
                $reply = [byte[]](255, 254, $option)
            } else {
                $reply = [byte[]](255, 252, $option)
            }

            try {
                $Stream.Write($reply, 0, $reply.Length)
            } catch {
                Write-Verbose "Telnet negotiation reply failed."
            }
        } elseif ($byte -ne 0) {
            [void]$output.Append([char]$byte)
        }
    }

    $output.ToString()
}


# --------------------------------------------------------------------------- #
# Build and run                                                              #
# --------------------------------------------------------------------------- #

$client = [System.Net.Sockets.TcpClient]::new($HostName, 23)
$stream = $client.GetStream()
$stream.ReadTimeout = 500
$stream.WriteTimeout = 1000

try {
    $result = [Text.StringBuilder]::new()

    [void]$result.Append((Read-TelnetText $stream 1200))
    Send-TelnetText $stream "$UserName`r`n"
    [void]$result.Append((Read-TelnetText $stream 800))
    Send-TelnetText $stream "$plainPassword`r`n"
    [void]$result.Append((Read-TelnetText $stream 1500))

    $commands = @(
        "ls -l /dev/bus/i2c",
        "g++ -fdiagnostics-color=never -Wall -Wextra /boot/home/terra_i2c_codec_probe.cpp -o /boot/home/terra_i2c_codec_probe",
        'for bus in /dev/bus/i2c/*/bus_raw; do echo ==== $bus ====; /boot/home/terra_i2c_codec_probe "$bus"; done',
        "/boot/home/terra_i2c_codec_probe /dev/bus/i2c/1/bus_raw --dump",
        "exit"
    )

    foreach ($command in $commands) {
        Send-TelnetText $stream "$command`r`n"
        [void]$result.Append((Read-TelnetText $stream 8000))
    }

    $result.ToString()
} finally {
    $client.Close()
}

# end of run_haiku_i2c_codec_probe.ps1
