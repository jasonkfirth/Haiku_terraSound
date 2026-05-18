# Intel SST firmware cross-reference analysis

Firmware: `third_party\linux_firmware\intel\fw_sst_22a8.bin`

SHA-256: `5f79292e95e16f3cd708dbab0317951d17728cdeadaf3317f05003bd115213ee`

Scan method: aligned 32-bit little-endian words only.

## Firmware memory map

| Block | RAM | RAM range | DSP range | Size | Kind |
| --- | --- | --- | --- | ---: | --- |
| 0 | CUSTOM_INFO | n/a | n/a | 1384 | initialized |
| 1 | DDR | `0x00001000..0x0001a573` | `0xc0001000..0xc001a573` | 103794 | initialized |
| 2 | DDR | `0x0001a580..0x000728bf` | `0xc001a580..0xc00728bf` | 361280 | zero-fill |
| 3 | IRAM | `0x00000000..0x0000015f` | `0xff2c0000..0xff2c015f` | 352 | initialized |
| 4 | IRAM | `0x00000400..0x0000056b` | `0xff2c0400..0xff2c056b` | 364 | initialized |
| 5 | IRAM | `0x0000057c..0x00000583` | `0xff2c057c..0xff2c0583` | 8 | initialized |
| 6 | IRAM | `0x0000059c..0x000005a3` | `0xff2c059c..0xff2c05a3` | 8 | initialized |
| 7 | IRAM | `0x000005bc..0x000005c3` | `0xff2c05bc..0xff2c05c3` | 8 | initialized |
| 8 | IRAM | `0x000005dc..0x000005e3` | `0xff2c05dc..0xff2c05e3` | 8 | initialized |
| 9 | IRAM | `0x000005fc..0x00000603` | `0xff2c05fc..0xff2c0603` | 8 | initialized |
| 10 | IRAM | `0x0000061c..0x0000061f` | `0xff2c061c..0xff2c061f` | 4 | initialized |
| 11 | IRAM | `0x0000063c..0x00000643` | `0xff2c063c..0xff2c0643` | 8 | initialized |
| 12 | IRAM | `0x00000658..0x0000065b` | `0xff2c0658..0xff2c065b` | 4 | initialized |
| 13 | IRAM | `0x0000065c..0x00000673` | `0xff2c065c..0xff2c0673` | 24 | initialized |
| 14 | IRAM | `0x0000067c..0x00000683` | `0xff2c067c..0xff2c0683` | 8 | initialized |
| 15 | IRAM | `0x000006a0..0x0001290b` | `0xff2c06a0..0xff2d290b` | 74348 | initialized |
| 16 | DRAM | `0x00000010..0x0000711f` | `0xff300010..0xff30711f` | 28944 | initialized |
| 17 | DRAM | `0x00007120..0x00026eff` | `0xff307120..0xff326eff` | 130528 | zero-fill |
| 18 | DDR | `0x00080000..0x000800ff` | `0xc0080000..0xc00800ff` | 256 | zero-fill |

## Aligned 32-bit cross-reference matrix

Only words that point into another loaded firmware block are counted. These are likely literal pools or tables, not decoded instructions.

| Source | Target | Count | Target kind |
| --- | --- | ---: | --- |
| block 01 DDR | block 01 DDR | 120 | initialized |
| block 01 DDR | block 02 DDR | 13 | zero-fill |
| block 01 DDR | block 15 IRAM | 142 | initialized |
| block 01 DDR | block 16 DRAM | 30 | initialized |
| block 01 DDR | block 17 DRAM | 54 | zero-fill |
| block 03 IRAM | block 03 IRAM | 1 | initialized |
| block 03 IRAM | block 04 IRAM | 1 | initialized |
| block 03 IRAM | block 15 IRAM | 4 | initialized |
| block 12 IRAM | block 16 DRAM | 1 | initialized |
| block 15 IRAM | block 01 DDR | 66 | initialized |
| block 15 IRAM | block 02 DDR | 22 | zero-fill |
| block 15 IRAM | block 15 IRAM | 43 | initialized |
| block 15 IRAM | block 16 DRAM | 101 | initialized |
| block 15 IRAM | block 17 DRAM | 71 | zero-fill |
| block 16 DRAM | block 01 DDR | 203 | initialized |
| block 16 DRAM | block 02 DDR | 25 | zero-fill |
| block 16 DRAM | block 15 IRAM | 413 | initialized |
| block 16 DRAM | block 16 DRAM | 73 | initialized |
| block 16 DRAM | block 17 DRAM | 21 | zero-fill |
| block 16 DRAM | block 18 DDR | 3 | zero-fill |

## References into zero-fill blocks

### block 02 DDR

Target DSP range: `0xc001a580..0xc00728bf`.

| Source | Source RAM | Source file | Word | Target offset |
| --- | ---: | ---: | ---: | ---: |
| block 01 DDR | `0x00008410` | `0x0079cc` | `0xc0041032` | `0x00026ab2` |
| block 01 DDR | `0x0000ac00` | `0x00a1bc` | `0xc001dca2` | `0x00003722` |
| block 01 DDR | `0x0000cf54` | `0x00c510` | `0xc001eec4` | `0x00004944` |
| block 01 DDR | `0x0000d5f0` | `0x00cbac` | `0xc00304c0` | `0x00015f40` |
| block 01 DDR | `0x0000e894` | `0x00de50` | `0xc001a580` | `0x00000000` |
| block 01 DDR | `0x0000fc98` | `0x00f254` | `0xc00242d2` | `0x00009d52` |
| block 01 DDR | `0x00011174` | `0x010730` | `0xc001b580` | `0x00001000` |
| block 01 DDR | `0x00012794` | `0x011d50` | `0xc0033824` | `0x000192a4` |
| block 01 DDR | `0x000136e0` | `0x012c9c` | `0xc001f0c0` | `0x00004b40` |
| block 01 DDR | `0x000137fc` | `0x012db8` | `0xc00718c0` | `0x00057340` |
| block 01 DDR | `0x00017164` | `0x016720` | `0xc005f31e` | `0x00044d9e` |
| block 01 DDR | `0x0001764c` | `0x016c08` | `0xc001ada2` | `0x00000822` |
| block 01 DDR | `0x00018ca4` | `0x018260` | `0xc002f884` | `0x00015304` |
| block 15 IRAM | `0x00000bd0` | `0x0727a2` | `0xc001ad80` | `0x00000800` |
| block 15 IRAM | `0x000045a4` | `0x076176` | `0xc001b580` | `0x00001000` |
| block 15 IRAM | `0x0000887c` | `0x07a44e` | `0xc00558a0` | `0x0003b320` |
| block 15 IRAM | `0x000092a4` | `0x07ae76` | `0xc001d900` | `0x00003380` |
| block 15 IRAM | `0x000093cc` | `0x07af9e` | `0xc001d800` | `0x00003280` |
| block 15 IRAM | `0x000094a8` | `0x07b07a` | `0xc0040cec` | `0x0002676c` |
| block 15 IRAM | `0x000095a4` | `0x07b176` | `0xc00341d2` | `0x00019c52` |
| block 15 IRAM | `0x0000a250` | `0x07be22` | `0xc00448b0` | `0x0002a330` |
| block 15 IRAM | `0x0000a358` | `0x07bf2a` | `0xc004bfa0` | `0x00031a20` |
| block 15 IRAM | `0x0000a44c` | `0x07c01e` | `0xc00718c0` | `0x00057340` |
| block 15 IRAM | `0x0000b8d4` | `0x07d4a6` | `0xc001a8b4` | `0x00000334` |
| block 15 IRAM | `0x0000be0c` | `0x07d9de` | `0xc001ee0b` | `0x0000488b` |
| block 15 IRAM | `0x0000c180` | `0x07dd52` | `0xc001ee0b` | `0x0000488b` |
| block 15 IRAM | `0x0000db68` | `0x07f73a` | `0xc002fe34` | `0x000158b4` |
| block 15 IRAM | `0x0000dc60` | `0x07f832` | `0xc001d6da` | `0x0000315a` |
| block 15 IRAM | `0x0000dc68` | `0x07f83a` | `0xc0020814` | `0x00006294` |
| block 15 IRAM | `0x0000e584` | `0x080156` | `0xc0070cc8` | `0x00056748` |
| block 15 IRAM | `0x000117bc` | `0x08338e` | `0xc003e2f0` | `0x00023d70` |
| block 15 IRAM | `0x00011890` | `0x083462` | `0xc003e2f0` | `0x00023d70` |
| ... | ... | ... | ... | 28 more omitted |

### block 17 DRAM

Target DSP range: `0xff307120..0xff326eff`.

| Source | Source RAM | Source file | Word | Target offset |
| --- | ---: | ---: | ---: | ---: |
| block 01 DDR | `0x00007f24` | `0x0074e0` | `0xff308602` | `0x000014e2` |
| block 01 DDR | `0x0000e890` | `0x00de4c` | `0xff307160` | `0x00000040` |
| block 01 DDR | `0x0000e958` | `0x00df14` | `0xff307140` | `0x00000020` |
| block 01 DDR | `0x0000e95c` | `0x00df18` | `0xff307148` | `0x00000028` |
| block 01 DDR | `0x0000e964` | `0x00df20` | `0xff307210` | `0x000000f0` |
| block 01 DDR | `0x0000e968` | `0x00df24` | `0xff3072c8` | `0x000001a8` |
| block 01 DDR | `0x0000ebb4` | `0x00e170` | `0xff307154` | `0x00000034` |
| block 01 DDR | `0x0000efa0` | `0x00e55c` | `0xff30b894` | `0x00004774` |
| block 01 DDR | `0x0000f4fc` | `0x00eab8` | `0xff307450` | `0x00000330` |
| block 01 DDR | `0x0000f770` | `0x00ed2c` | `0xff309c78` | `0x00002b58` |
| block 01 DDR | `0x0000f984` | `0x00ef40` | `0xff309c88` | `0x00002b68` |
| block 01 DDR | `0x0000f99c` | `0x00ef58` | `0xff309ca4` | `0x00002b84` |
| block 01 DDR | `0x00010088` | `0x00f644` | `0xff309c80` | `0x00002b60` |
| block 01 DDR | `0x0001008c` | `0x00f648` | `0xff309c90` | `0x00002b70` |
| block 01 DDR | `0x00010090` | `0x00f64c` | `0xff309c98` | `0x00002b78` |
| block 01 DDR | `0x00010098` | `0x00f654` | `0xff3086e0` | `0x000015c0` |
| block 01 DDR | `0x0001009c` | `0x00f658` | `0xff308cfc` | `0x00001bdc` |
| block 01 DDR | `0x000100a0` | `0x00f65c` | `0xff3088ac` | `0x0000178c` |
| block 01 DDR | `0x000100a4` | `0x00f660` | `0xff3087f4` | `0x000016d4` |
| block 01 DDR | `0x000100a8` | `0x00f664` | `0xff308a1c` | `0x000018fc` |
| block 01 DDR | `0x0001025c` | `0x00f818` | `0xff309cb0` | `0x00002b90` |
| block 01 DDR | `0x000103b0` | `0x00f96c` | `0xff309040` | `0x00001f20` |
| block 01 DDR | `0x00010524` | `0x00fae0` | `0xff309cb1` | `0x00002b91` |
| block 01 DDR | `0x00010a48` | `0x010004` | `0xff309c98` | `0x00002b78` |
| block 01 DDR | `0x00010a50` | `0x01000c` | `0xff309c78` | `0x00002b58` |
| block 01 DDR | `0x00010a60` | `0x01001c` | `0xff309c80` | `0x00002b60` |
| block 01 DDR | `0x00010a64` | `0x010020` | `0xff309c90` | `0x00002b70` |
| block 01 DDR | `0x00011d70` | `0x01132c` | `0xff30a33c` | `0x0000321c` |
| block 01 DDR | `0x00011d74` | `0x011330` | `0xff309ed0` | `0x00002db0` |
| block 01 DDR | `0x00011d78` | `0x011334` | `0xff30a0e4` | `0x00002fc4` |
| block 01 DDR | `0x00011d7c` | `0x011338` | `0xff30a328` | `0x00003208` |
| block 01 DDR | `0x00011d8c` | `0x011348` | `0xff30a3b8` | `0x00003298` |
| ... | ... | ... | ... | 114 more omitted |

### block 18 DDR

Target DSP range: `0xc0080000..0xc00800ff`.

| Source | Source RAM | Source file | Word | Target offset |
| --- | ---: | ---: | ---: | ---: |
| block 16 DRAM | `0x00004a7c` | `0x088f5a` | `0xc0080000` | `0x00000000` |
| block 16 DRAM | `0x00004a80` | `0x088f5e` | `0xc0080000` | `0x00000000` |
| block 16 DRAM | `0x00005454` | `0x089932` | `0xc0080000` | `0x00000000` |

## References into known DRAM fault windows

These are aligned words that point into the same DRAM ranges that caused target faults during zero-fill write testing. A reference here does not prove the word is executable code, but it does prove the firmware image carries addresses into the region.

### confirmed-1

DRAM offset range: `0x0000a120..0x0000b11f`.

DSP range: `0xff30a120..0xff30b11f`.

Reference count: `27`.

| Source | Source RAM | Source file | Word | Window delta |
| --- | ---: | ---: | ---: | ---: |
| block 01 DDR | `0x00011d70` | `0x01132c` | `0xff30a33c` | `0x0000021c` |
| block 01 DDR | `0x00011d7c` | `0x011338` | `0xff30a328` | `0x00000208` |
| block 01 DDR | `0x00011d8c` | `0x011348` | `0xff30a3b8` | `0x00000298` |
| block 01 DDR | `0x000134f8` | `0x012ab4` | `0xff30a3d4` | `0x000002b4` |
| block 01 DDR | `0x00013500` | `0x012abc` | `0xff30a3d0` | `0x000002b0` |
| block 15 IRAM | `0x00003db0` | `0x075982` | `0xff30a350` | `0x00000230` |
| block 15 IRAM | `0x00004610` | `0x0761e2` | `0xff30a3e0` | `0x000002c0` |
| block 15 IRAM | `0x00004614` | `0x0761e6` | `0xff30a490` | `0x00000370` |
| block 15 IRAM | `0x00004618` | `0x0761ea` | `0xff30a3ac` | `0x0000028c` |
| block 15 IRAM | `0x0000461c` | `0x0761ee` | `0xff30a49c` | `0x0000037c` |
| block 15 IRAM | `0x00004620` | `0x0761f2` | `0xff30a494` | `0x00000374` |
| block 15 IRAM | `0x00004628` | `0x0761fa` | `0xff30a450` | `0x00000330` |
| block 15 IRAM | `0x00006c3c` | `0x07880e` | `0xff30a3b8` | `0x00000298` |
| block 15 IRAM | `0x00008f70` | `0x07ab42` | `0xff30a3d4` | `0x000002b4` |
| block 15 IRAM | `0x0000a308` | `0x07beda` | `0xff30a3d0` | `0x000002b0` |
| block 16 DRAM | `0x00004fd0` | `0x0894ae` | `0xff30a890` | `0x00000770` |
| block 16 DRAM | `0x00004fd4` | `0x0894b2` | `0xff30a890` | `0x00000770` |
| block 16 DRAM | `0x00004fd8` | `0x0894b6` | `0xff30a890` | `0x00000770` |
| block 16 DRAM | `0x00004fe0` | `0x0894be` | `0xff30ac90` | `0x00000b70` |
| block 16 DRAM | `0x00004fe4` | `0x0894c2` | `0xff30ac90` | `0x00000b70` |
| block 16 DRAM | `0x00004fe8` | `0x0894c6` | `0xff30ac90` | `0x00000b70` |
| block 16 DRAM | `0x00004ff0` | `0x0894ce` | `0xff30ae90` | `0x00000d70` |
| block 16 DRAM | `0x00004ff4` | `0x0894d2` | `0xff30ae90` | `0x00000d70` |
| block 16 DRAM | `0x00004ff8` | `0x0894d6` | `0xff30ae90` | `0x00000d70` |
| block 16 DRAM | `0x00005000` | `0x0894de` | `0xff30b090` | `0x00000f70` |
| block 16 DRAM | `0x00005004` | `0x0894e2` | `0xff30b090` | `0x00000f70` |
| block 16 DRAM | `0x00005008` | `0x0894e6` | `0xff30b090` | `0x00000f70` |

### confirmed-2

DRAM offset range: `0x00016120..0x0001711f`.

DSP range: `0xff316120..0xff31711f`.

Reference count: `0`.

### predicted-3

DRAM offset range: `0x00022120..0x0002311f`.

DSP range: `0xff322120..0xff32311f`.

Reference count: `0`.

## Interpretation for the Haiku loader

- The firmware does contain references into all-zero blocks. That means those blocks are probably BSS/workspace, not disposable padding.
- Skipping zero-fill writes remains the safer kernel bring-up behavior because the payload bytes carry no information and the target has already faulted while writing them.
- For final DSP boot correctness, reset must leave those referenced regions zeroed, or we need a safer zeroing mechanism than the current faulting MMIO path.
- The driver should continue reporting skipped zero-fill ranges so a failed boot can be correlated with exact BSS regions.

