#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: install_haiku_audio_driver.ps1
#
#     Purpose:
#
#         Install the Terra sound kernel driver on the Haiku target over FTP.
#
#     Responsibilities:
#
#         - upload the built driver
#         - place it in Haiku's non-packaged kernel driver directory
#         - publish the audio driver symlink
#         - leave reboot control to the caller
#
#     This file intentionally does NOT contain:
#
#         - building the driver
#         - deleting unrelated target files
#         - automatic reboot
#

param(
    [string]$HostName = "192.168.250.3",
    [string]$UserName = "user",
    [string]$Password = "reddie",
    [string]$Driver = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
if ($Driver.Length -eq 0) {
    $Driver = Join-Path $repoRoot "out/haiku-driver/terra_sound"
}

if (-not (Test-Path -LiteralPath $Driver)) {
    throw "driver binary not found: $Driver"
}

$remoteDriver = "/boot/home/config/non-packaged/add-ons/kernel/drivers/bin/terra_sound"
$remoteLinkDir = "/boot/home/config/non-packaged/add-ons/kernel/drivers/dev/audio/terra_sound"

$ftpScript = @"
open $HostName
$UserName
$Password
binary
put "$Driver" "$remoteDriver"
quit
"@

$ftpScript | ftp -n

$commands = @"
$UserName
$Password
mkdir -p $remoteLinkDir
rm -f $remoteLinkDir/0
ln -s ../../../bin/terra_sound $remoteLinkDir/0
chmod 0755 $remoteDriver
ls -l $remoteDriver $remoteLinkDir/0
exit
"@

$commands | plink -telnet -batch $HostName

Write-Host "Installed terra_sound. Reboot Haiku before reading /dev/audio/terra_sound/0."

# end of install_haiku_audio_driver.ps1
