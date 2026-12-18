/*
    Project: Haiku Terra Sound
    --------------------------

    File: README.md

    Purpose:

        Identify the external source trees used to reconstruct the exact
        ChromiumOS R52 Terra audio path.

    Responsibilities:

        * record source origins and pinned revisions
        * distinguish the exact R52 authority from later comparisons
        * explain the Windows sparse-checkout limitation

    This file intentionally does NOT contain:

        * copied source licenses
        * a Haiku driver design
        * target installation instructions
*/

# Linux Audio Source Snapshot

This directory contains a small audio-only source reference set for the Asus
C202S/Terra sound bring-up.

## Exact ChromiumOS R52 references

The principal kernel authority is:

```text
chromeos-r52-kernel
revision 72862e82e8292ef7a71217fa974779a1289d1391
https://chromium.googlesource.com/chromiumos/third_party/kernel
```

It contains the exact R52 SST loader, IPC, PCM platform, machine driver, and
RT5645/RT5650 codec sources used by the comparison.

The checkout is sparse because Windows cannot create an unrelated Nouveau
source file named `aux.c`. The audio directories are checked out at the
revision above. The resulting sparse worktree status is not the status of the
Haiku driver repository.

The accompanying firmware sources are:

```text
chromeos-r52-coreboot
revision 16c7b5486befd73c3e31624970ba1c97e526676f

chromeos-r52-depthcharge
revision bc81edff82fb19a7b905efd415847d3476e2661f
```

Terra's UCM and board policy are in:

```text
../chromeos_board_overlays
revision fa240298fbf4b26fbd2824ac1254188b704f56d6
```

## Later Linux comparison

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

The complete Linux v4.9 comparison tree is pinned at:

```text
linux-v4.9-src
revision 69973b830859bc6529a7a0468ba0d80ee5117826
```

These later files are useful for identifying fixes and API evolution. They
are not substituted for the exact R52 Terra source when behavior differs.

## Earlier ChromeOS 3.18 snapshot

Downloaded from:

```text
https://chromium.googlesource.com/chromiumos/third_party/kernel
```

File:

```text
chromeos-3.18/sound/soc/intel/boards/cht_bsw_rt5645.c
```

This older snapshot is retained because it explicitly shows the `10EC5650`
to `chtrt5650` mapping used by RT5650 boards.

## Why This Exists

These files make the source provenance reproducible and keep later driver
changes tied to actual Linux and Terra behavior instead of experimental
target observations alone.

## License

The three source files under `current/` and the machine-driver snapshot under
`chromeos-3.18/` carry GPL version 2 terms. See [COPYING](COPYING) for the full
license text. The upstream notices in each source file apply to that file.

/* end of README.md */
