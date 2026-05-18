# Haiku Audio Overlay

This directory is reserved for Haiku-side sound driver sources that need to be
staged into `third_party/upstream/haiku`.

New files added here should be audio-specific and should follow the project
style guide:

- clear file headers
- clear file footers
- section banners in large files
- comments that explain hardware behavior and platform constraints

At the moment this overlay intentionally contains no buildable driver. The
next expected addition is a small Terra audio probe or a focused Haiku audio
driver module once the ACPI and codec path is confirmed on hardware.

/* end of README.md */
