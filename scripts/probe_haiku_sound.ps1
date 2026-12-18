#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: probe_haiku_sound.ps1
#
#     Purpose:
#
#         Collect read-only sound bring-up information from the Terra Haiku
#         target over telnet.
#
#     Responsibilities:
#
#         - perform enough telnet negotiation to log in to the target
#         - capture PCI device information
#         - capture audio-related kernel log lines
#         - capture currently published audio device nodes
#
#     This file intentionally does NOT contain:
#
#         - driver installation
#         - reboot commands
#         - destructive filesystem operations on the target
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
# Main                                                                        #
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
        "echo === uname ===",
        "uname -a",
        "echo === listdev ===",
        "listdev",
        "echo === audio nodes ===",
        "ls -l /dev/audio /dev/sound /dev/mixer 2>/dev/null",
        "echo === hda driver ===",
        "ls -l /boot/system/add-ons/kernel/drivers/bin/hda /boot/system/add-ons/kernel/drivers/dev/audio/hmulti 2>/dev/null",
        "echo === syslog audio ===",
        "grep -i -E 'audio|sound|hda|i2s|sst|sof|codec|realtek|rt56|alc|cras|2284' /boot/system/var/log/syslog",
        "exit"
    )

    foreach ($command in $commands) {
        Send-TelnetText $stream "$command`r`n"
        [void]$result.Append((Read-TelnetText $stream 2000))
    }

    $result.ToString()
} finally {
    $client.Close()
}

# end of probe_haiku_sound.ps1
