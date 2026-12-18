# Haiku Audio Overlay

This directory owns the current Haiku-side driver sources. The copy already
staged in `third_party/upstream/haiku` can be older; do not use it to identify
the current candidate without comparing it with this overlay.

`src/add-ons/kernel/drivers/audio/terra_sound` contains the RT5650 codec,
SST playback driver, and ACPI LPE resource owner. The maintained
`scripts/haiku_lpe_owner_workflow.ps1` packages these sources and builds them
on Haiku. Its offline `Pack` phase also includes codec, user-copy, and PCM-level
tests. The R52 reference tests run locally against the separate pinned Linux tree.
The package also carries the unchanged Intel SST image and its original license.
R91 loads that image during PCM buffer setup; normal playback no longer requires
a separate firmware command. The offline release gate includes file-reader
fault tests, production startup/lifetime tests and a compile against pinned
Beta 6 headers. Native linking and acoustic verification remain pending.

New files added here should be audio-specific and should follow the project
style guide:

- clear file headers
- clear file footers
- section banners in large files
- comments that explain hardware behavior and platform constraints

`src/add-ons/kernel/busses/i2c/pch/pch_i2c.cpp` is a separate controller
candidate based on local Haiku commit
`5eb6e9a77e46a0e809f12fd3c636aa77d10ea7be`. Its companion patch is
`patches/haiku/pch_i2c_bounded_transfers_20260908.patch`. The host test compiles
the actual transfer functions, but does not validate native attachment or
electrical timing. The normal audio workflow does not stage or install this
controller candidate. See
[the source review](../docs/driver_source_review_20260908.md) before using it.

/* end of README.md */
