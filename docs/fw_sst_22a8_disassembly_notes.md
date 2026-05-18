# Intel SST firmware limited disassembly notes

Firmware: `third_party\linux_firmware\intel\fw_sst_22a8.bin`

SHA-256: `5f79292e95e16f3cd708dbab0317951d17728cdeadaf3317f05003bd115213ee`

Container: `$SST`, module count `1`, format `256`.

## Disassembly status

- The firmware is a raw SST container, not an ELF file.
- Local MSYS binutils does not include an Xtensa target.
- Android LLVM objdump installed locally also has no Xtensa target.
- A real decode needs an Xtensa/HiFi-compatible disassembler and the right core configuration.
- The extracted IRAM files below are the right inputs for that later decoder.

## Extracted block summary

| Block | RAM | RAM offset | Size | Nonzero | Entropy | SHA-256 prefix |
| --- | --- | ---: | ---: | ---: | ---: | --- |
| 0 | CUSTOM_INFO | n/a | 1384 | 29 | 0.203 | `0bce08bba00d6705` |
| 1 | DDR | `0x00001000` | 103794 | 89740 | 6.989 | `d54e8451861121d5` |
| 2 | DDR | `0x0001a580` | 361280 | 0 | -0.000 | `ffa3ee99db33ef2e` |
| 3 | IRAM | `0x00000000` | 352 | 287 | 5.560 | `e1034fd47a4b1bec` |
| 4 | IRAM | `0x00000400` | 364 | 154 | 2.907 | `18c247cbce0f7ca6` |
| 5 | IRAM | `0x0000057c` | 8 | 5 | 2.406 | `2b05313a459d1c20` |
| 6 | IRAM | `0x0000059c` | 8 | 5 | 2.406 | `7774aa765eb28c79` |
| 7 | IRAM | `0x000005bc` | 8 | 5 | 2.406 | `08c4d6d5820dd95d` |
| 8 | IRAM | `0x000005dc` | 8 | 5 | 2.406 | `2dcf0d8217146e45` |
| 9 | IRAM | `0x000005fc` | 8 | 4 | 2.000 | `ea88490b18a2837f` |
| 10 | IRAM | `0x0000061c` | 4 | 2 | 1.500 | `b85da3d32fee8fa2` |
| 11 | IRAM | `0x0000063c` | 8 | 4 | 2.000 | `8729fc1f92a92277` |
| 12 | IRAM | `0x00000658` | 4 | 4 | 2.000 | `e2ae72c9126f8664` |
| 13 | IRAM | `0x0000065c` | 24 | 22 | 4.137 | `68299807679b71c2` |
| 14 | IRAM | `0x0000067c` | 8 | 5 | 2.406 | `de0f3769739fe06c` |
| 15 | IRAM | `0x000006a0` | 74348 | 68212 | 7.177 | `859fe4d20c0db1ce` |
| 16 | DRAM | `0x00000010` | 28944 | 17265 | 4.837 | `ae2ac225decb47b3` |
| 17 | DRAM | `0x00007120` | 130528 | 0 | -0.000 | `72ce88005e634fe7` |
| 18 | DDR | `0x00080000` | 256 | 0 | -0.000 | `5341e6b2646979a7` |

## CUSTOM_INFO nonzero words

Block 0 is firmware metadata rather than a RAM payload. These words are useful as clues, but the driver should not map them to a target address.

- File `0x000048`, CUSTOM_INFO offset `0x0004`: `0x00000001`
- File `0x00004c`, CUSTOM_INFO offset `0x0008`: `0x00000012`
- File `0x000054`, CUSTOM_INFO offset `0x0010`: `0x00000100`
- File `0x000058`, CUSTOM_INFO offset `0x0014`: `0x00000011`
- File `0x000460`, CUSTOM_INFO offset `0x041c`: `0x000ab4fe`
- File `0x000464`, CUSTOM_INFO offset `0x0420`: `0xffffffff`
- File `0x000468`, CUSTOM_INFO offset `0x0424`: `0x00000002`
- File `0x00046c`, CUSTOM_INFO offset `0x0428`: `0x0000ff01`
- File `0x000470`, CUSTOM_INFO offset `0x042c`: `0xffffffff`
- File `0x000474`, CUSTOM_INFO offset `0x0430`: `0xffffffff`
- File `0x00047c`, CUSTOM_INFO offset `0x0438`: `0x0000ff02`
- File `0x000480`, CUSTOM_INFO offset `0x043c`: `0x00000010`
- File `0x000484`, CUSTOM_INFO offset `0x0440`: `0x00004cf0`
- File `0x000488`, CUSTOM_INFO offset `0x0444`: `0x00000118`

## Aligned reference-word counts

These counts are from aligned 32-bit words that fall inside known host offset or DSP-view address ranges. The DSP-view ranges are the more interesting ones for code and literal pools.

| Block | RAM | iram_dsp | dram_dsp | ddr_dsp | lpe_sram |
| --- | --- | ---: | ---: | ---: | ---: |
| 0 | CUSTOM_INFO | 0 | 0 | 0 | 0 |
| 1 | DDR | 142 | 84 | 169 | 36 |
| 2 | DDR | 0 | 0 | 0 | 0 |
| 3 | IRAM | 6 | 0 | 0 | 1 |
| 4 | IRAM | 0 | 0 | 0 | 0 |
| 5 | IRAM | 0 | 0 | 0 | 0 |
| 6 | IRAM | 0 | 0 | 0 | 0 |
| 7 | IRAM | 0 | 0 | 0 | 0 |
| 8 | IRAM | 0 | 0 | 0 | 0 |
| 9 | IRAM | 0 | 0 | 0 | 0 |
| 10 | IRAM | 0 | 0 | 0 | 0 |
| 11 | IRAM | 0 | 0 | 0 | 0 |
| 12 | IRAM | 0 | 1 | 0 | 0 |
| 13 | IRAM | 0 | 0 | 0 | 0 |
| 14 | IRAM | 0 | 0 | 0 | 0 |
| 15 | IRAM | 43 | 174 | 132 | 45 |
| 16 | DRAM | 413 | 95 | 236 | 0 |
| 17 | DRAM | 0 | 0 | 0 | 0 |
| 18 | DDR | 0 | 0 | 0 | 0 |

## IRAM extraction files

- Block 3 at RAM `0x00000000`, size `352`:
  - `build\firmware_disassembly\block_03_iram_ram_0x00000000_file_0x071e8e.24bit.txt`
  - `build\firmware_disassembly\block_03_iram_ram_0x00000000_file_0x071e8e.32bit.txt`
- Block 4 at RAM `0x00000400`, size `364`:
  - `build\firmware_disassembly\block_04_iram_ram_0x00000400_file_0x071ffe.24bit.txt`
  - `build\firmware_disassembly\block_04_iram_ram_0x00000400_file_0x071ffe.32bit.txt`
- Block 5 at RAM `0x0000057c`, size `8`:
  - `build\firmware_disassembly\block_05_iram_ram_0x0000057c_file_0x07217a.24bit.txt`
  - `build\firmware_disassembly\block_05_iram_ram_0x0000057c_file_0x07217a.32bit.txt`
- Block 6 at RAM `0x0000059c`, size `8`:
  - `build\firmware_disassembly\block_06_iram_ram_0x0000059c_file_0x072192.24bit.txt`
  - `build\firmware_disassembly\block_06_iram_ram_0x0000059c_file_0x072192.32bit.txt`
- Block 7 at RAM `0x000005bc`, size `8`:
  - `build\firmware_disassembly\block_07_iram_ram_0x000005bc_file_0x0721aa.24bit.txt`
  - `build\firmware_disassembly\block_07_iram_ram_0x000005bc_file_0x0721aa.32bit.txt`
- Block 8 at RAM `0x000005dc`, size `8`:
  - `build\firmware_disassembly\block_08_iram_ram_0x000005dc_file_0x0721c2.24bit.txt`
  - `build\firmware_disassembly\block_08_iram_ram_0x000005dc_file_0x0721c2.32bit.txt`
- Block 9 at RAM `0x000005fc`, size `8`:
  - `build\firmware_disassembly\block_09_iram_ram_0x000005fc_file_0x0721da.24bit.txt`
  - `build\firmware_disassembly\block_09_iram_ram_0x000005fc_file_0x0721da.32bit.txt`
- Block 10 at RAM `0x0000061c`, size `4`:
  - `build\firmware_disassembly\block_10_iram_ram_0x0000061c_file_0x0721f2.24bit.txt`
  - `build\firmware_disassembly\block_10_iram_ram_0x0000061c_file_0x0721f2.32bit.txt`
- Block 11 at RAM `0x0000063c`, size `8`:
  - `build\firmware_disassembly\block_11_iram_ram_0x0000063c_file_0x072206.24bit.txt`
  - `build\firmware_disassembly\block_11_iram_ram_0x0000063c_file_0x072206.32bit.txt`
- Block 12 at RAM `0x00000658`, size `4`:
  - `build\firmware_disassembly\block_12_iram_ram_0x00000658_file_0x07221e.24bit.txt`
  - `build\firmware_disassembly\block_12_iram_ram_0x00000658_file_0x07221e.32bit.txt`
- Block 13 at RAM `0x0000065c`, size `24`:
  - `build\firmware_disassembly\block_13_iram_ram_0x0000065c_file_0x072232.24bit.txt`
  - `build\firmware_disassembly\block_13_iram_ram_0x0000065c_file_0x072232.32bit.txt`
- Block 14 at RAM `0x0000067c`, size `8`:
  - `build\firmware_disassembly\block_14_iram_ram_0x0000067c_file_0x07225a.24bit.txt`
  - `build\firmware_disassembly\block_14_iram_ram_0x0000067c_file_0x07225a.32bit.txt`
- Block 15 at RAM `0x000006a0`, size `74348`:
  - `build\firmware_disassembly\block_15_iram_ram_0x000006a0_file_0x072272.24bit.txt`
  - `build\firmware_disassembly\block_15_iram_ram_0x000006a0_file_0x072272.32bit.txt`

## Strings

### Block 1 DDR

- RAM `0x0000574f`, file `0x004d0b`: `lSrpg*L`
- RAM `0x000057db`, file `0x004d97`: `ZNdTldq`
- RAM `0x00005861`, file `0x004e1d`: `k4E,5ot`
- RAM `0x00005959`, file `0x004f15`: `(n3d>CI`
- RAM `0x0000597f`, file `0x004f3b`: `SCId>n3`
- RAM `0x00005acf`, file `0x00508b`: `K:Q\VQ[`
- RAM `0x00005b09`, file `0x0050c5`: `'Q[\V:Q`
- RAM `0x00005bf3`, file `0x0051af`: ` , C Y p `
- RAM `0x00005c09`, file `0x0051c5`: `!%!<!T!k!`
- RAM `0x00005c1f`, file `0x0051db`: `"&">"U"m"`
- RAM `0x00005c35`, file `0x0051f1`: `#.#G#_#x#`
- RAM `0x00005c49`, file `0x005205`: `$%$?$X$q$`
- RAM `0x00005c5d`, file `0x005219`: `%#%=%W%q%`
- RAM `0x00005c71`, file `0x00522d`: `&(&C&]&x&`
- RAM `0x00005c85`, file `0x005241`: `'5'P'k'`
- RAM `0x00005c97`, file `0x005253`: `(,(H(d(`
- RAM `0x00005ca9`, file `0x005265`: `)*)F)c)`
- RAM `0x00005cbb`, file `0x005277`: `*.*K*h*`
- RAM `0x00005ccd`, file `0x005289`: `+8+V+t+`
- RAM `0x00005cdd`, file `0x005299`: `,*,I,h,`
- RAM `0x00005ced`, file `0x0052a9`: `-"-A-a-`
- RAM `0x00005d0d`, file `0x0052c9`: `/!/B/c/`
- RAM `0x00005d1d`, file `0x0052d9`: `0*0K0m0`
- RAM `0x00005d2d`, file `0x0052e9`: `181Z1|1`

### Block 3 IRAM

- RAM `0x000000ac`, file `0x071f3a`: `rs rs@rs'2`

### Block 4 IRAM

- RAM `0x0000050e`, file `0x07210c`: `I@@IPPI''IppI`

### Block 15 IRAM

- RAM `0x00002300`, file `0x073ed2`: `&&I/&YR&iz&yE!`
- RAM `0x00004214`, file `0x075de6`: `Y!''Ti`
- RAM `0x0000429d`, file `0x075e6f`: `ra3ba2Ra1`
- RAM `0x00004fd3`, file `0x076ba5`: `PPP4''4Z$j4 gP0`
- RAM `0x00005156`, file `0x076d28`: `@U;D@B!'D`
- RAM `0x000052de`, file `0x076eb0`: `pU;wpr!`
- RAM `0x00005815`, file `0x0773e7`: `aFbaEBaG`
- RAM `0x000058cf`, file `0x0774a1`: `g8"j38`
- RAM `0x00007131`, file `0x078d03`: `Y+8Q8C`
- RAM `0x000072d4`, file `0x078ea6`: `bA#8q2`
- RAM `0x000072ed`, file `0x078ebf`: `bA 8q2`
- RAM `0x00007bb3`, file `0x079785`: ` "EX&I`
- RAM `0x00007d7f`, file `0x079951`: `b&)4&9`
- RAM `0x00007f65`, file `0x079b37`: `'aA'jc'AA`
- RAM `0x000080e7`, file `0x079cb9`: `pqApzcpBA`
- RAM `0x000084b5`, file `0x07a087`: `0TA r4(`
- RAM `0x000086f9`, file `0x07a2cb`: `(?)%)O`
- RAM `0x0000a7c3`, file `0x07c395`: `X2:fzUPV`
- RAM `0x0000a7e1`, file `0x07c3b3`: `h"X2:fzUPV`
- RAM `0x0000a809`, file `0x07c3db`: `'B @C `
- RAM `0x0000a971`, file `0x07c543`: `i76Jz#09`
- RAM `0x0000aaa3`, file `0x07c675`: `@4A@P4v`
- RAM `0x0000aac1`, file `0x07c693`: `8&9"86928F9B8V9R8f9b8v9r8`
- RAM `0x0000abb8`, file `0x07c78a`: `9"929B9R9b9r9`

### Block 16 DRAM

- RAM `0x00000700`, file `0x084bde`: `May 30 2016`
- RAM `0x00000710`, file `0x084bee`: `16:20:15`
- RAM `0x00005a87`, file `0x089f65`: `P&Q?RQS\T'U]VRW>X$Y`
- RAM `0x00005adb`, file `0x089fb9`: `\![/Z+Y`
- RAM `0x00005aff`, file `0x089fdd`: `C$A4?8=2;!9`
- RAM `0x00005c19`, file `0x08a0f7`: `$2%[%q%v%h%H%`

## Zero runs

### Block 0 CUSTOM_INFO

- RAM n/a, file `0x000059`, size `1031`
- RAM n/a, file `0x00048a`, size `290`

### Block 1 DDR

- RAM `0x00006b02`, file `0x0060be`, size `146`
- RAM `0x00019faf`, file `0x01956b`, size `977`

### Block 2 DDR

- RAM `0x0001a580`, file `0x019b3e`, size `361280`

### Block 16 DRAM

- RAM `0x00000662`, file `0x084b40`, size `98`
- RAM `0x00000785`, file `0x084c63`, size `111`
- RAM `0x000007f7`, file `0x084cd5`, size `125`
- RAM `0x00000877`, file `0x084d55`, size `157`
- RAM `0x0000118d`, file `0x08566b`, size `71`
- RAM `0x00001209`, file `0x0856e7`, size `75`
- RAM `0x00001289`, file `0x085767`, size `71`
- RAM `0x000012f5`, file `0x0857d3`, size `95`
- RAM `0x00001389`, file `0x085867`, size `75`
- RAM `0x0000140c`, file `0x0858ea`, size `72`
- RAM `0x0000148c`, file `0x08596a`, size `104`
- RAM `0x000014f8`, file `0x0859d6`, size `92`

### Block 17 DRAM

- RAM `0x00007120`, file `0x08b60e`, size `130528`

### Block 18 DDR

- RAM `0x00080000`, file `0x0ab3fe`, size `256`

## Possible literal/reference words

These are 32-bit little-endian aligned words that fall inside known IRAM, DRAM, DDR, or LPE ranges. They are hints only because instruction bytes can accidentally look like small offsets.

### Block 0 CUSTOM_INFO

- RAM n/a, file `0x000048`: `0x00000001` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x00004c`: `0x00000012` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x000054`: `0x00000100` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x000058`: `0x00000011` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x000460`: `0x000ab4fe` ddr_offset
- RAM n/a, file `0x000468`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x00046c`: `0x0000ff01` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x00047c`: `0x0000ff02` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x000480`: `0x00000010` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x000484`: `0x00004cf0` iram_offset,dram_offset,ddr_offset
- RAM n/a, file `0x000488`: `0x00000118` iram_offset,dram_offset,ddr_offset

### Block 1 DDR

- RAM `0x000010a0`, file `0x00065c`: `0x00000001` iram_offset,dram_offset,ddr_offset
- RAM `0x000010a4`, file `0x000660`: `0x00000001` iram_offset,dram_offset,ddr_offset
- RAM `0x000010a8`, file `0x000664`: `0x00000001` iram_offset,dram_offset,ddr_offset
- RAM `0x000010ac`, file `0x000668`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM `0x000010b0`, file `0x00066c`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM `0x000010b4`, file `0x000670`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM `0x000010b8`, file `0x000674`: `0x00000003` iram_offset,dram_offset,ddr_offset
- RAM `0x000010bc`, file `0x000678`: `0x00000003` iram_offset,dram_offset,ddr_offset
- RAM `0x000010c0`, file `0x00067c`: `0x00000003` iram_offset,dram_offset,ddr_offset
- RAM `0x000010c4`, file `0x000680`: `0x00000004` iram_offset,dram_offset,ddr_offset
- RAM `0x000010c8`, file `0x000684`: `0x00000004` iram_offset,dram_offset,ddr_offset
- RAM `0x000010cc`, file `0x000688`: `0x00000005` iram_offset,dram_offset,ddr_offset
- RAM `0x000010d0`, file `0x00068c`: `0x00000005` iram_offset,dram_offset,ddr_offset
- RAM `0x000010d4`, file `0x000690`: `0x00000006` iram_offset,dram_offset,ddr_offset
- RAM `0x000010d8`, file `0x000694`: `0x00000007` iram_offset,dram_offset,ddr_offset
- RAM `0x000010dc`, file `0x000698`: `0x00000007` iram_offset,dram_offset,ddr_offset
- RAM `0x000010e0`, file `0x00069c`: `0x00000008` iram_offset,dram_offset,ddr_offset
- RAM `0x000010e4`, file `0x0006a0`: `0x00000008` iram_offset,dram_offset,ddr_offset
- RAM `0x000010e8`, file `0x0006a4`: `0x00000009` iram_offset,dram_offset,ddr_offset
- RAM `0x000010ec`, file `0x0006a8`: `0x0000000a` iram_offset,dram_offset,ddr_offset
- RAM `0x000010f0`, file `0x0006ac`: `0x0000000a` iram_offset,dram_offset,ddr_offset
- RAM `0x000010f4`, file `0x0006b0`: `0x0000000b` iram_offset,dram_offset,ddr_offset
- RAM `0x000010f8`, file `0x0006b4`: `0x0000000c` iram_offset,dram_offset,ddr_offset
- RAM `0x000010fc`, file `0x0006b8`: `0x0000000d` iram_offset,dram_offset,ddr_offset
- ... 40 more omitted

### Block 3 IRAM

- RAM `0x00000000`, file `0x071e8e`: `0x00000f06` iram_offset,dram_offset,ddr_offset
- RAM `0x00000008`, file `0x071e96`: `0xff2c0400` iram_dsp
- RAM `0x0000000c`, file `0x071e9a`: `0x0000c000` iram_offset,dram_offset,ddr_offset
- RAM `0x00000010`, file `0x071e9e`: `0x00004000` iram_offset,dram_offset,ddr_offset
- RAM `0x00000014`, file `0x071ea2`: `0x00018000` dram_offset,ddr_offset
- RAM `0x00000018`, file `0x071ea6`: `0x00008000` iram_offset,dram_offset,ddr_offset
- RAM `0x00000024`, file `0x071eb2`: `0xff2c00f4` iram_dsp
- RAM `0x00000028`, file `0x071eb6`: `0xff2d1738` iram_dsp
- RAM `0x0000002c`, file `0x071eba`: `0xff2d180c` iram_dsp
- RAM `0x00000030`, file `0x071ebe`: `0xff2d18e0` iram_dsp
- RAM `0x00000034`, file `0x071ec2`: `0xff2d19b4` iram_dsp
- RAM `0x000000d0`, file `0x071f5e`: `0x00000806` iram_offset,dram_offset,ddr_offset
- RAM `0x0000010c`, file `0x071f9a`: `0x2000e2b3` lpe_sram

### Block 4 IRAM

- RAM `0x0000040c`, file `0x07200a`: `0x00003400` iram_offset,dram_offset,ddr_offset
- RAM `0x0000044c`, file `0x07204a`: `0x00003500` iram_offset,dram_offset,ddr_offset
- RAM `0x0000049c`, file `0x07209a`: `0x00000034` iram_offset,dram_offset,ddr_offset
- RAM `0x000004d8`, file `0x0720d6`: `0x0009b770` ddr_offset
- RAM `0x000004dc`, file `0x0720da`: `0x00000035` iram_offset,dram_offset,ddr_offset
- RAM `0x00000528`, file `0x072126`: `0x00000034` iram_offset,dram_offset,ddr_offset
- RAM `0x00000564`, file `0x072162`: `0x0009bbb0` ddr_offset
- RAM `0x00000568`, file `0x072166`: `0x00000035` iram_offset,dram_offset,ddr_offset

### Block 5 IRAM

- RAM `0x00000580`, file `0x07217e`: `0x00000002` iram_offset,dram_offset,ddr_offset

### Block 6 IRAM

- RAM `0x000005a0`, file `0x072196`: `0x00000002` iram_offset,dram_offset,ddr_offset

### Block 7 IRAM

- RAM `0x000005c0`, file `0x0721ae`: `0x00000002` iram_offset,dram_offset,ddr_offset

### Block 8 IRAM

- RAM `0x000005e0`, file `0x0721c6`: `0x00000002` iram_offset,dram_offset,ddr_offset

### Block 9 IRAM

- RAM `0x00000600`, file `0x0721de`: `0x0000fffe` iram_offset,dram_offset,ddr_offset

### Block 10 IRAM

- RAM `0x0000061c`, file `0x0721f2`: `0x00003710` iram_offset,dram_offset,ddr_offset

### Block 11 IRAM

- RAM `0x00000640`, file `0x07220a`: `0x0000fffe` iram_offset,dram_offset,ddr_offset

### Block 12 IRAM

- RAM `0x00000658`, file `0x07221e`: `0xff306dac` dram_dsp

### Block 13 IRAM

- RAM `0x00000670`, file `0x072246`: `0x000003a0` iram_offset,dram_offset,ddr_offset

### Block 14 IRAM

- RAM `0x00000680`, file `0x07225e`: `0x0000fffe` iram_offset,dram_offset,ddr_offset

### Block 15 IRAM

- RAM `0x000006a0`, file `0x072272`: `0xff2c09bc` iram_dsp
- RAM `0x000006a4`, file `0x072276`: `0xff2d1ce8` iram_dsp
- RAM `0x000006a8`, file `0x07227a`: `0xff307120` dram_dsp
- RAM `0x000006ac`, file `0x07227e`: `0xff304aa4` dram_dsp
- RAM `0x000006b4`, file `0x072286`: `0xff304a58` dram_dsp
- RAM `0x000006bc`, file `0x07228e`: `0xff307124` dram_dsp
- RAM `0x000006c0`, file `0x072292`: `0xff307118` dram_dsp
- RAM `0x000006c8`, file `0x07229a`: `0xff300780` dram_dsp
- RAM `0x000006cc`, file `0x07229e`: `0x0000bb80` iram_offset,dram_offset,ddr_offset
- RAM `0x000006d0`, file `0x0722a2`: `0x00001f40` iram_offset,dram_offset,ddr_offset
- RAM `0x000006d4`, file `0x0722a6`: `0xff300b90` dram_dsp
- RAM `0x000006d8`, file `0x0722aa`: `0xff300d90` dram_dsp
- RAM `0x000006dc`, file `0x0722ae`: `0xff301590` dram_dsp
- RAM `0x000006e0`, file `0x0722b2`: `0xff300990` dram_dsp
- RAM `0x000006e4`, file `0x0722b6`: `0xff326be0` dram_dsp
- RAM `0x000006e8`, file `0x0722ba`: `0xff2cc35c` iram_dsp
- RAM `0x000006ec`, file `0x0722be`: `0x000020c5` iram_offset,dram_offset,ddr_offset
- RAM `0x000006f0`, file `0x0722c2`: `0x0000ffe1` iram_offset,dram_offset,ddr_offset
- RAM `0x000006f4`, file `0x0722c6`: `0x0000ffe2` iram_offset,dram_offset,ddr_offset
- RAM `0x000006f8`, file `0x0722ca`: `0x0000ffe3` iram_offset,dram_offset,ddr_offset
- RAM `0x00000700`, file `0x0722d2`: `0xff3015d0` dram_dsp
- RAM `0x00000704`, file `0x0722d6`: `0xff300f90` dram_dsp
- RAM `0x00000708`, file `0x0722da`: `0xff301190` dram_dsp
- RAM `0x00000710`, file `0x0722e2`: `0xff301390` dram_dsp
- ... 40 more omitted

### Block 16 DRAM

- RAM `0x00000010`, file `0x0844ee`: `0x00001f40` iram_offset,dram_offset,ddr_offset
- RAM `0x00000014`, file `0x0844f2`: `0x00001f40` iram_offset,dram_offset,ddr_offset
- RAM `0x00000018`, file `0x0844f6`: `0x00000001` iram_offset,dram_offset,ddr_offset
- RAM `0x00000024`, file `0x084502`: `0x00000001` iram_offset,dram_offset,ddr_offset
- RAM `0x00000030`, file `0x08450e`: `0x00000018` iram_offset,dram_offset,ddr_offset
- RAM `0x00000034`, file `0x084512`: `0x00000018` iram_offset,dram_offset,ddr_offset
- RAM `0x00000038`, file `0x084516`: `0x0000bb80` iram_offset,dram_offset,ddr_offset
- RAM `0x0000003c`, file `0x08451a`: `0x0000bb80` iram_offset,dram_offset,ddr_offset
- RAM `0x00000040`, file `0x08451e`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM `0x0000004c`, file `0x08452a`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM `0x00000058`, file `0x084536`: `0x00000018` iram_offset,dram_offset,ddr_offset
- RAM `0x0000005c`, file `0x08453a`: `0x00000018` iram_offset,dram_offset,ddr_offset
- RAM `0x00000060`, file `0x08453e`: `0x0000bb80` iram_offset,dram_offset,ddr_offset
- RAM `0x00000064`, file `0x084542`: `0x0000bb80` iram_offset,dram_offset,ddr_offset
- RAM `0x00000068`, file `0x084546`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM `0x00000074`, file `0x084552`: `0x00000002` iram_offset,dram_offset,ddr_offset
- RAM `0x00000080`, file `0x08455e`: `0x00000018` iram_offset,dram_offset,ddr_offset
- RAM `0x00000084`, file `0x084562`: `0x00000018` iram_offset,dram_offset,ddr_offset
- RAM `0x00000088`, file `0x084566`: `0x00020011` dram_offset,ddr_offset
- RAM `0x00000090`, file `0x08456e`: `0x0008ffe1` ddr_offset
- RAM `0x00000094`, file `0x084572`: `0x00003e80` iram_offset,dram_offset,ddr_offset
- RAM `0x00000098`, file `0x084576`: `0x00003e80` iram_offset,dram_offset,ddr_offset
- RAM `0x0000009c`, file `0x08457a`: `0x0018ffe2` ddr_offset
- RAM `0x000000a0`, file `0x08457e`: `0x00000001` iram_offset,dram_offset,ddr_offset
- ... 40 more omitted

## Practical takeaways

- Block extraction gives us stable binary inputs for a future real Xtensa disassembler.
- The all-zero DRAM/DDR blocks are still data-layout facts, not instructions.
- Driver bring-up should keep treating zero-fill as metadata until we have evidence that reset does not clear the corresponding DSP RAM.
- The raw IRAM views can still reveal repeated tables or literals, but they should not be used as opcode truth.
