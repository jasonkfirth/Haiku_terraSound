<#
    Project: Haiku Terra Sound
    --------------------------

    File: run_haiku_sst_firmware_probe.ps1

    Purpose:

        Build and run the Terra SST firmware parser on the Haiku target.

    Responsibilities:

        - upload the userland firmware parser to the target
        - compile it with the target compiler
        - inspect the staged Intel SST firmware image read-only

    This file intentionally does NOT contain:

        - kernel driver installation
        - LPE MMIO access
        - DSP reset or firmware boot commands
#>

$ErrorActionPreference = 'Stop'

$TargetHost = '192.168.250.182'
$TargetUser = 'user'
$TargetPassword = $env:HAIKU_TELNET_PASSWORD

if ([string]::IsNullOrEmpty($TargetPassword)) {
    throw 'Set HAIKU_TELNET_PASSWORD for the target session.'
}

$LocalProbe = Join-Path (Split-Path -Parent $PSScriptRoot) `
    'tools\haiku\terra_sst_firmware_probe.cpp'
if (-not (Test-Path -LiteralPath $LocalProbe -PathType Leaf)) {
    throw "Terra SST firmware probe source is missing: $LocalProbe"
}
$RemoteProbe = '/boot/home/terra_sst_firmware_probe.cpp'
$RemoteBinary = '/boot/home/terra_sst_firmware_probe'
$RemoteFirmware = '/boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin'


function Invoke-TerraFtpUpload
{
    $scriptPath = Join-Path $env:TEMP 'terra_sst_firmware_probe_ftp.txt'

@"
open $TargetHost
user $TargetUser $TargetPassword
binary
put "$LocalProbe" $RemoteProbe
quit
"@ | Set-Content -Path $scriptPath -Encoding ASCII

    ftp -n -s:$scriptPath
}


function Invoke-TerraTelnetCommand
{
    param([string[]]$Commands)

    $client = [System.Net.Sockets.TcpClient]::new($TargetHost, 23)
    $stream = $client.GetStream()
    $stream.ReadTimeout = 200
    $encoding = [System.Text.Encoding]::ASCII
    $output = [System.Text.StringBuilder]::new()

    function Write-TelnetLine([string]$line)
    {
        $bytes = $encoding.GetBytes($line + "`r`n")
        $stream.Write($bytes, 0, $bytes.Length)
        $stream.Flush()
    }

    function Read-TelnetSome([int]$milliseconds)
    {
        $deadline = (Get-Date).AddMilliseconds($milliseconds)
        $buffer = New-Object byte[] 4096

        while ((Get-Date) -lt $deadline) {
            if (-not $stream.DataAvailable) {
                Start-Sleep -Milliseconds 50
                continue
            }

            $count = $stream.Read($buffer, 0, $buffer.Length)
            $index = 0

            while ($index -lt $count) {
                $byte = $buffer[$index]

                if ($byte -eq 255 -and ($index + 2) -lt $count) {
                    $command = $buffer[$index + 1]
                    $option = $buffer[$index + 2]
                    $replyCommand = 252

                    if ($command -eq 251 -or $command -eq 252) {
                        $replyCommand = 254
                    }

                    $reply = [byte[]](255, $replyCommand, $option)
                    $stream.Write($reply, 0, $reply.Length)
                    $index += 3
                    continue
                }

                [void]$output.Append([char]$byte)
                $index++
            }
        }
    }

    Read-TelnetSome 2500
    Write-TelnetLine $TargetUser
    Read-TelnetSome 1200
    Write-TelnetLine $TargetPassword
    Read-TelnetSome 2500

    foreach ($command in $Commands) {
        Write-TelnetLine $command
        Read-TelnetSome 10000
    }

    Write-TelnetLine 'exit'
    Read-TelnetSome 1000
    $client.Close()

    $output.ToString()
}


Invoke-TerraFtpUpload

Invoke-TerraTelnetCommand @(
    "g++ -Wall -Wextra -o $RemoteBinary $RemoteProbe",
    "$RemoteBinary $RemoteFirmware"
)

<# end of run_haiku_sst_firmware_probe.ps1 #>
