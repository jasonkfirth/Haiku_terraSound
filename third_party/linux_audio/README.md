# Linux Audio Source Snapshot

This directory contains a small audio-only source reference set for the Asus
C202S/Terra sound bring-up.

## Current Upstream Linux

Downloaded from the public Linux source tree:

```text
https://github.com/torvalds/linux
```

Files:

```text
current/sound/soc/intel/boards/cht_bsw_rt5645.c
current/sound/soc/codecs/rt5645.c
current/sound/soc/codecs/rt5645.h
```

## ChromeOS 3.18 Kernel

Downloaded from:

```text
https://chromium.googlesource.com/chromiumos/third_party/kernel
```

File:

```text
chromeos-3.18/sound/soc/intel/boards/cht_bsw_rt5645.c
```

This older ChromeOS-era source is valuable because it explicitly shows the
`10EC5650` to `chtrt5650` mapping used by RT5650 boards.

## Why This Exists

The old EC source snapshot was removed because this repository is now sound
only. These files are reference material for the audio controller, codec, and
board routing path.

/* end of README.md */
