#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: prepare_haiku_audio_tree.ps1
#
#     Purpose:
#
#         Stage the Terra sound drivers into the local Haiku source tree.
#
#     Responsibilities:
#
#         - copy the audio overlays into the Haiku checkout
#         - add the Terra drivers to Haiku's audio driver Jamfile
#         - avoid changing unrelated Haiku source files
#
#     This file intentionally does NOT contain:
#
#         - compiler invocation
#         - target-machine installation
#         - package creation
#

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$haikuRoot = Join-Path $repoRoot "third_party/upstream/haiku"
$audioJamfile = Join-Path $haikuRoot "src/add-ons/kernel/drivers/audio/Jamfile"
$drivers = @(
    "terra_sound_probe",
    "terra_sound",
    "terra_lpe_probe"
)


if (-not (Test-Path -LiteralPath $audioJamfile)) {
    throw "Haiku audio Jamfile is missing: $audioJamfile"
}

$jamfileText = Get-Content -Raw -LiteralPath $audioJamfile

foreach ($driver in $drivers) {
    $overlayRoot = Join-Path $repoRoot "haiku_overlay/src/add-ons/kernel/drivers/audio/$driver"
    $targetRoot = Join-Path $haikuRoot "src/add-ons/kernel/drivers/audio/$driver"
    $includeLine = "SubInclude HAIKU_TOP src add-ons kernel drivers audio $driver ;"

    if (-not (Test-Path -LiteralPath $overlayRoot)) {
        throw "overlay source directory is missing: $overlayRoot"
    }

    New-Item -ItemType Directory -Force -Path $targetRoot | Out-Null
    Copy-Item -Path (Join-Path $overlayRoot "*") -Destination $targetRoot -Recurse -Force

    if ($jamfileText -notmatch [regex]::Escape($includeLine)) {
        Add-Content -LiteralPath $audioJamfile -Value $includeLine
        $jamfileText += "`n$includeLine"
    }
}

Write-Information -InformationAction Continue -MessageData "Staged Terra sound overlays into $haikuRoot"

# end of prepare_haiku_audio_tree.ps1
