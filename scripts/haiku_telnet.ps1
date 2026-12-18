<#
    Project: Haiku Terra Sound
    --------------------------

    File: haiku_telnet.ps1

    Purpose:

        Run a bounded command through the Terra Chromebook's Telnet service.

    Responsibilities:

        - handle Telnet negotiation without an interactive client
        - wait for login output before sending each credential
        - accept complex remote commands from a literal command file
        - optionally pace remote shell input one line at a time
        - optionally wait for an explicit remote completion marker
        - keep credentials out of repository files and command output

    This file intentionally does NOT contain:

        - stored passwords
        - driver deployment policy
        - automatic reboot behavior

    hrev59869 process-teardown constraint:

        Every connection creates a short-lived telnetd team.  That kernel can
        panic while deleting a temporary cache containing a modified page
        during page pressure.  Callers should therefore bundle related remote
        checks into one command instead of opening one connection per check.
#>

[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSAvoidUsingPlainTextForPassword', 'PasswordEnvironmentVariable',
    Justification = 'This parameter names an environment variable; it is not a credential.') ]
[CmdletBinding(DefaultParameterSetName = 'Command')]
param(
    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$HostName = '192.168.250.182',

    [Parameter()]
    [ValidateRange(1, 65535)]
    [int]$Port = 23,

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$RemoteUser = 'user',

    [Parameter(Mandatory, ParameterSetName = 'Command')]
    [ValidateNotNullOrEmpty()]
    [string]$Command,

    [Parameter(Mandatory, ParameterSetName = 'CommandFile')]
    [ValidateScript({ Test-Path -LiteralPath $_ -PathType Leaf })]
    [string]$CommandFile,

    [Parameter()]
    [ValidateRange(1000, 60000)]
    [int]$ConnectTimeoutMilliseconds = 5000,

    [Parameter()]
    [ValidateRange(1000, 60000)]
    [int]$LoginTimeoutMilliseconds = 10000,

    [Parameter()]
    [ValidateRange(1000, 1800000)]
    [int]$CommandOverallTimeoutMilliseconds = 30000,

    [Parameter()]
    [ValidateRange(100, 1800000)]
    [int]$CommandQuietTimeoutMilliseconds = 5000,

    [Parameter()]
    [string]$CommandCompletionPattern,

    [Parameter()]
    [switch]$StreamCommandLines,

    [Parameter()]
    [ValidateNotNullOrEmpty()]
    [string]$PasswordEnvironmentVariable = 'HAIKU_TELNET_PASSWORD'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'


function Send-TelnetLine
{
    param(
        [Parameter(Mandatory)]
        [System.Net.Sockets.NetworkStream]$Stream,

        [Parameter(Mandatory)]
        [AllowEmptyString()]
        [string]$Text
    )

    $line = $Text + [char]13 + [char]10
    $bytes = [System.Text.Encoding]::ASCII.GetBytes($line)
    $Stream.Write($bytes, 0, $bytes.Length)
    $Stream.Flush()
}


function Read-TelnetText
{
    param(
        [Parameter(Mandatory)]
        [System.Net.Sockets.NetworkStream]$Stream,

    [Parameter()]
        [ValidateRange(1, 1800000)]
        [int]$OverallTimeoutMilliseconds = 6000,

    [Parameter()]
        [ValidateRange(1, 1800000)]
        [int]$QuietTimeoutMilliseconds = 500
    )

    $stopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    $lastByteAt = 0
    $receivedAny = $false
    $text = [System.Text.StringBuilder]::new()

    while ($stopwatch.ElapsedMilliseconds -lt $OverallTimeoutMilliseconds) {
        if (-not $Stream.DataAvailable) {
            if ($receivedAny -and
                ($stopwatch.ElapsedMilliseconds - $lastByteAt) -ge
                    $QuietTimeoutMilliseconds) {
                break
            }

            Start-Sleep -Milliseconds 20
            continue
        }

        $value = $Stream.ReadByte()
        if ($value -lt 0) {
            break
        }

        $receivedAny = $true
        $lastByteAt = $stopwatch.ElapsedMilliseconds

        if ($value -eq 255) {
            $verb = $Stream.ReadByte()
            if ($verb -lt 0) {
                break
            }

            if ($verb -eq 250) {
                $previous = -1
                while ($stopwatch.ElapsedMilliseconds -lt
                    $OverallTimeoutMilliseconds) {
                    $current = $Stream.ReadByte()
                    if ($current -lt 0) {
                        break
                    }
                    if ($previous -eq 255 -and $current -eq 240) {
                        break
                    }
                    $previous = $current
                }
                continue
            }

            if ($verb -ge 251 -and $verb -le 254) {
                $option = $Stream.ReadByte()
                if ($option -lt 0) {
                    break
                }

                if ($verb -eq 251) {
                    $reply = [byte[]](255, 254, $option)
                    $Stream.Write($reply, 0, $reply.Length)
                } elseif ($verb -eq 253) {
                    $reply = [byte[]](255, 252, $option)
                    $Stream.Write($reply, 0, $reply.Length)
                }
            }

            continue
        }

        if ($value -ne 0) {
            [void]$text.Append([char]$value)
        }
    }

    return $text.ToString()
}


function Read-TelnetTextUntil
{
    param(
        [Parameter(Mandatory)]
        [System.Net.Sockets.NetworkStream]$Stream,

        [Parameter(Mandatory)]
        [ValidateNotNullOrEmpty()]
        [string]$SuccessPattern,

        [Parameter()]
        [string]$FailurePattern,

    [Parameter()]
        [ValidateRange(1000, 1800000)]
        [int]$OverallTimeoutMilliseconds = 10000
    )

    $stopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    $text = [System.Text.StringBuilder]::new()

    while ($stopwatch.ElapsedMilliseconds -lt $OverallTimeoutMilliseconds) {
        $remaining = $OverallTimeoutMilliseconds -
            [int]$stopwatch.ElapsedMilliseconds
        $readWindow = [Math]::Min(1000, [Math]::Max(1, $remaining))
        $chunk = Read-TelnetText -Stream $Stream `
            -OverallTimeoutMilliseconds $readWindow `
            -QuietTimeoutMilliseconds 150

        if (-not [string]::IsNullOrEmpty($chunk)) {
            [void]$text.Append($chunk)
            $currentText = $text.ToString()

            if (-not [string]::IsNullOrEmpty($FailurePattern) -and
                $currentText -match $FailurePattern) {
                return $currentText
            }

            if ($currentText -match $SuccessPattern) {
                return $currentText
            }
        }
    }

    throw "Timed out waiting for Telnet text matching $SuccessPattern."
}


if ($PSCmdlet.ParameterSetName -eq 'CommandFile') {
    $Command = Get-Content -LiteralPath $CommandFile -Raw
}

if ($StreamCommandLines -and
    -not [string]::IsNullOrEmpty($CommandCompletionPattern)) {
    throw 'CommandCompletionPattern cannot be combined with StreamCommandLines.'
}

$password = [Environment]::GetEnvironmentVariable(
    $PasswordEnvironmentVariable, 'Process')
if ([string]::IsNullOrEmpty($password)) {
    throw "The $PasswordEnvironmentVariable process variable is not set."
}

$client = [System.Net.Sockets.TcpClient]::new()
$connectResult = $client.BeginConnect($HostName, $Port, $null, $null)
if (-not $connectResult.AsyncWaitHandle.WaitOne($ConnectTimeoutMilliseconds)) {
    $client.Dispose()
    throw 'Timed out connecting to the Haiku Telnet service.'
}

$client.EndConnect($connectResult)
$stream = $client.GetStream()
$stream.ReadTimeout = 5000
$stream.WriteTimeout = 5000

try {
    $transcript = Read-TelnetTextUntil -Stream $stream `
        -SuccessPattern 'login:' `
        -OverallTimeoutMilliseconds $LoginTimeoutMilliseconds

    Send-TelnetLine -Stream $stream -Text $RemoteUser
    $transcript += Read-TelnetTextUntil -Stream $stream `
        -SuccessPattern 'password:' `
        -FailurePattern 'incorrect|denied|failed' `
        -OverallTimeoutMilliseconds $LoginTimeoutMilliseconds

    Send-TelnetLine -Stream $stream -Text $password
    $loginResult = Read-TelnetTextUntil -Stream $stream `
        -SuccessPattern 'Welcome to the Haiku shell\.[\s\S]*>' `
        -FailurePattern 'incorrect|denied|failed|login:' `
        -OverallTimeoutMilliseconds $LoginTimeoutMilliseconds
    $transcript += $loginResult

    if ($loginResult -match 'incorrect|denied|failed|login:') {
        throw 'The Telnet service rejected the supplied credentials.'
    }

    if ($StreamCommandLines) {
        <#
            Haiku's interactive shell has a small terminal input queue.  A
            multi-line command sent in one write can lose its trailing lines
            even when every individual line is valid.  Waiting for the shell
            to become quiet after each line keeps command files bounded by
            the line length instead of the complete file length.
        #>
        $commandLines = $Command -split "`r?`n"

        foreach ($commandLine in $commandLines) {
            Send-TelnetLine -Stream $stream -Text $commandLine
            $transcript += Read-TelnetText -Stream $stream `
                -OverallTimeoutMilliseconds `
                    $CommandOverallTimeoutMilliseconds `
                -QuietTimeoutMilliseconds 200
        }
    } else {
        Send-TelnetLine -Stream $stream -Text $Command

        if (-not [string]::IsNullOrEmpty($CommandCompletionPattern)) {
            $transcript += Read-TelnetTextUntil -Stream $stream `
                -SuccessPattern $CommandCompletionPattern `
                -OverallTimeoutMilliseconds `
                    $CommandOverallTimeoutMilliseconds
        } else {
            $transcript += Read-TelnetText -Stream $stream `
                -OverallTimeoutMilliseconds `
                    $CommandOverallTimeoutMilliseconds `
                -QuietTimeoutMilliseconds $CommandQuietTimeoutMilliseconds
        }
    }

    Send-TelnetLine -Stream $stream -Text 'exit'
    $transcript += Read-TelnetText -Stream $stream `
        -OverallTimeoutMilliseconds 2000 `
        -QuietTimeoutMilliseconds 200

    $transcript = $transcript.Replace($password, '[REDACTED]')
    $transcript
} finally {
    $password = $null
    $stream.Dispose()
    $client.Dispose()
}

<# end of haiku_telnet.ps1 #>
