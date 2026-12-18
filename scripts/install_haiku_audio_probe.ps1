#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: install_haiku_audio_probe.ps1
#
#     Purpose:
#
#         Install the Terra sound ACPI probe on the Haiku target over FTP.
#
#     Responsibilities:
#
#         - upload the built probe driver
#         - place it in Haiku's non-packaged kernel driver directory
#         - publish the audio probe symlink
#         - leave reboot control to the caller
#
#     This file intentionally does NOT contain:
#
#         - building the probe
#         - deleting unrelated target files
#         - automatic reboot
#

param(
    [string]$HostName = "192.168.250.182",
    [string]$UserName = "user",
    [Security.SecureString]$Password,
    [string]$Driver = ""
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

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
if ($Driver.Length -eq 0) {
    $Driver = Join-Path $repoRoot "out/haiku-driver/terra_sound_probe"
}

if (-not (Test-Path -LiteralPath $Driver)) {
    throw "driver binary not found: $Driver"
}

$remoteDriver = "/boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound_probe"
$remoteLinkDir = "/boot/home/config/non-packaged/add-ons/kernel/drivers/dev/audio/terra_sound_probe"

$ftpScript = @"
open $HostName
$UserName
$plainPassword
binary
put "$Driver" "$remoteDriver"
quit
"@

$ftpScript | ftp -n
if ($LASTEXITCODE -ne 0) { throw "Target transport failed: $LASTEXITCODE" }

$commands = @"
$UserName
$plainPassword
mkdir -p $remoteLinkDir
rm -f $remoteLinkDir/0
ln -s ../../../bin/terra_sound_probe $remoteLinkDir/0
chmod 0755 $remoteDriver
ls -l $remoteDriver $remoteLinkDir/0
exit
"@

$commands | plink -telnet -batch $HostName
if ($LASTEXITCODE -ne 0) { throw "Target transport failed: $LASTEXITCODE" }

Write-Information -InformationAction Continue -MessageData "Installed terra_sound_probe. Reboot Haiku before reading /dev/audio/terra_sound_probe/0."

# end of install_haiku_audio_probe.ps1
