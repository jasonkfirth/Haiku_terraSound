#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: build_haiku_audio_probe.ps1
#
#     Purpose:
#
#         Build the Terra sound ACPI probe inside a prepared Haiku checkout.
#
#     Responsibilities:
#
#         - stage overlay sources
#         - locate Haiku's jam build tool
#         - invoke the `terra_sound_probe` target
#         - copy the built kernel add-on into `out/haiku-driver`
#
#     This file intentionally does NOT contain:
#
#         - target-machine installation
#         - reboot commands
#         - playback testing
#

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$haikuRoot = Join-Path $repoRoot "third_party/upstream/haiku"
$outRoot = Join-Path $repoRoot "out/haiku-driver"

& (Join-Path $PSScriptRoot "prepare_haiku_audio_tree.ps1")

$jamCandidates = @(
    (Join-Path $repoRoot "third_party/upstream/buildtools/jam/jam0"),
    (Join-Path $repoRoot "third_party/upstream/buildtools/jam/jam"),
    "jam"
)

$jam = $null
foreach ($candidate in $jamCandidates) {
    if ($candidate -eq "jam") {
        $command = Get-Command jam -ErrorAction SilentlyContinue
        if ($null -ne $command) {
            $jam = $command.Source
            break
        }
    } elseif (Test-Path -LiteralPath $candidate) {
        $jam = $candidate
        break
    }
}

if ($null -eq $jam) {
    throw "Haiku jam was not found. Run scripts/clone_haiku_sources.sh and build buildtools/jam first."
}

Push-Location $haikuRoot
try {
    & $jam -q terra_sound_probe
} finally {
    Pop-Location
}

$built = Get-ChildItem -LiteralPath $haikuRoot -Recurse -Filter terra_sound_probe -File |
    Where-Object { $_.FullName -match "generated|objects|add-ons" } |
    Sort-Object LastWriteTime -Descending |
    Select-Object -First 1

if ($null -eq $built) {
    throw "terra_sound_probe build artifact was not found"
}

New-Item -ItemType Directory -Force -Path $outRoot | Out-Null
Copy-Item -LiteralPath $built.FullName -Destination (Join-Path $outRoot "terra_sound_probe") -Force
Write-Information -InformationAction Continue -MessageData "Driver artifact: $(Join-Path $outRoot "terra_sound_probe")"

# end of build_haiku_audio_probe.ps1
