#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: install_haiku_audio_driver.ps1
#
#     Purpose:
#
#         Reject the retired single-binary legacy installation workflow.
#
#     Responsibilities:
#
#         - direct callers to the verified device-manager installer
#
#     This file intentionally does NOT contain:
#
#         - file transfers, authentication, or reboot
#

[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'HostName',
    Justification = 'Retired compatibility entry point rejects every call before using parameters.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'UserName',
    Justification = 'Retired compatibility entry point rejects every call before using parameters.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'Password',
    Justification = 'Retired compatibility entry point rejects every call before using parameters.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSReviewUnusedParameter', 'Driver',
    Justification = 'Retired compatibility entry point rejects every call before using parameters.') ]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute(
    'PSAvoidUsingPlainTextForPassword', 'Password',
    Justification = 'Retired entry point always throws before authentication or target access.') ]
[CmdletBinding()]
param(
    [string]$HostName = "192.168.250.182",
    [string]$UserName = "user",
    [string]$Password,
    [string]$Driver = ""
)

# A legacy and a device-manager copy have independent SST locks for the same
# hardware. Keep this entry point so old instructions fail before target access.
throw ('The legacy single-binary installer is retired. Use ' +
    'scripts/haiku_lpe_owner_workflow.ps1 with a verified source stage: ' +
    '-Phase Build, then -Phase Install. That workflow installs the codec and ' +
    'LPE owner together and verifies their hashes. No target changes were made.')

# end of install_haiku_audio_driver.ps1
