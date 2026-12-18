#!/usr/bin/env python3
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: disassemble_sst_firmware.py
#
# Purpose:
#
#     Extract Intel SST firmware blocks and produce host-side notes that are
#     useful before a real Xtensa disassembler is available.
#
# Responsibilities:
#
#     - validate the packed "$SST" container
#     - extract each firmware block as a raw binary file
#     - produce raw 24-bit and 32-bit views of IRAM payloads
#     - scan payloads for strings, zero-fill regions, and likely literals
#     - write a Markdown report explaining what can and cannot be decoded
#
# This file intentionally does NOT contain:
#
#     - Haiku kernel code
#     - MMIO access
#     - target-side probing
#     - proprietary disassembly tables
#

import argparse
import collections
import hashlib
import math
import struct
from pathlib import Path

# ---------------------------------------------------------------------------
# Firmware layouts
# ---------------------------------------------------------------------------

FW_HEADER = struct.Struct("<4sIII4I")
MODULE_HEADER = struct.Struct("<4sIIII")
BLOCK_INFO = struct.Struct("<IIII")

RAM_NAMES = {
    1: "IRAM",
    2: "DRAM",
    5: "DDR",
    7: "CUSTOM_INFO",
}

RAM_LIMITS = {
    1: 0x00014000,
    2: 0x00028000,
    5: 0x00200000,
}

REFERENCE_RANGES = (
    ("iram_offset", 0x00000000, 0x00014000),
    ("dram_offset", 0x00000000, 0x00028000),
    ("ddr_offset", 0x00000000, 0x00200000),
    ("iram_dsp", 0xff2c0000, 0x00014000),
    ("dram_dsp", 0xff300000, 0x00028000),
    ("ddr_dsp", 0xc0000000, 0x00200000),
    ("lpe_mmio", 0x91000000, 0x00200000),
    ("lpe_sram", 0x20000000, 0x00100000),
)

PRINTABLE = set(range(0x20, 0x7f))


# ---------------------------------------------------------------------------
# Small helpers
# ---------------------------------------------------------------------------

def entropy(payload):
    if not payload:
        return 0.0

    counts = collections.Counter(payload)
    total = len(payload)
    return -sum((count / total) * math.log2(count / total)
                for count in counts.values())


def access_size(payload_size):
    return (payload_size + 3) & ~3


def safe_ascii(payload):
    return "".join(chr(byte) if byte in PRINTABLE else "."
                   for byte in payload)


def iter_blocks(data):
    if len(data) < FW_HEADER.size:
        raise ValueError("firmware header is truncated")

    signature, file_size, module_count, file_format, *reserved = \
        FW_HEADER.unpack_from(data, 0)

    if signature != b"$SST":
        raise ValueError("firmware signature is not $SST")

    if len(data) != file_size + FW_HEADER.size:
        raise ValueError("firmware size does not match SST header")

    yield {
        "kind": "header",
        "signature": signature,
        "file_size": file_size,
        "module_count": module_count,
        "file_format": file_format,
        "reserved": reserved,
    }

    cursor = FW_HEADER.size
    for module_index in range(module_count):
        module_start = cursor
        if module_start > len(data) - MODULE_HEADER.size:
            raise ValueError("module header extends beyond firmware")

        module_signature, module_size, block_count, module_type, entry = \
            MODULE_HEADER.unpack_from(data, module_start)
        module_payload = module_start + MODULE_HEADER.size
        module_end = module_payload + module_size
        if module_size > len(data) or module_payload > len(data) - module_size:
            raise ValueError("module payload extends beyond firmware")

        yield {
            "kind": "module",
            "module_index": module_index,
            "file_offset": module_start,
            "signature": module_signature,
            "size": module_size,
            "blocks": block_count,
            "type": module_type,
            "entry": entry,
            "payload_start": module_payload,
            "payload_end": module_end,
        }

        block_cursor = module_payload
        for block_index in range(block_count):
            block_header = block_cursor
            if block_header > module_end - BLOCK_INFO.size:
                raise ValueError("block header extends beyond module")

            block_type, block_size, ram_offset, reserved_word = \
                BLOCK_INFO.unpack_from(data, block_header)
            payload_start = block_header + BLOCK_INFO.size
            payload_end = payload_start + block_size
            if block_size > module_end or payload_start > module_end - block_size:
                raise ValueError("block payload extends beyond module")

            payload = data[payload_start:payload_end]
            rounded_size = access_size(block_size)

            yield {
                "kind": "block",
                "module_index": module_index,
                "block_index": block_index,
                "type": block_type,
                "name": RAM_NAMES.get(block_type, "UNKNOWN"),
                "size": block_size,
                "ram_offset": ram_offset,
                "ram_end": ram_offset + block_size,
                "access_end": ram_offset + rounded_size,
                "file_payload": payload_start,
                "file_end": payload_end,
                "reserved": reserved_word,
                "sha256": hashlib.sha256(payload).hexdigest(),
                "first16": payload[:16].hex(),
                "last16": payload[-16:].hex() if payload else "",
                "nonzero": sum(1 for byte in payload if byte != 0),
                "entropy": entropy(payload),
                "payload": payload,
            }

            block_cursor = payload_end

        if block_cursor != module_end:
            raise ValueError("module block walk did not end on module boundary")

        cursor = module_end

    if cursor != len(data):
        raise ValueError("module walk did not end on firmware boundary")


def find_strings(payload, minimum=6, maximum=24):
    found = []
    start = None
    chars = []

    for index, byte in enumerate(payload):
        if byte in PRINTABLE:
            if start is None:
                start = index
                chars = []
            chars.append(chr(byte))
            continue

        if start is not None and len(chars) >= minimum:
            found.append((start, "".join(chars)))
            if len(found) >= maximum:
                return found
        start = None
        chars = []

    if start is not None and len(chars) >= minimum:
        found.append((start, "".join(chars)))

    return found[:maximum]


def find_zero_runs(payload, minimum=64, maximum=12):
    found = []
    start = None

    for index, byte in enumerate(payload):
        if byte == 0:
            if start is None:
                start = index
            continue

        if start is not None and index - start >= minimum:
            found.append((start, index - start))
            if len(found) >= maximum:
                return found
        start = None

    if start is not None and len(payload) - start >= minimum:
        found.append((start, len(payload) - start))

    return found[:maximum]


def classify_reference(value):
    if value == 0 or value == 0xffffffff:
        return None

    matches = []
    for name, start, size in REFERENCE_RANGES:
        if start <= value < start + size:
            matches.append(name)

    if not matches:
        return None

    return ",".join(matches)


def find_literal_candidates(payload, maximum=64):
    candidates = []

    for offset in range(0, max(0, len(payload) - 3), 4):
        value = int.from_bytes(payload[offset:offset + 4], "little")
        classification = classify_reference(value)
        if classification is None:
            continue

        candidates.append((offset, value, classification))
        if len(candidates) >= maximum:
            break

    return candidates


def count_reference_classes(payload):
    counts = collections.Counter()

    for offset in range(0, max(0, len(payload) - 3), 4):
        value = int.from_bytes(payload[offset:offset + 4], "little")
        classification = classify_reference(value)
        if classification is None:
            continue

        for name in classification.split(","):
            counts[name] += 1

    return counts


def block_filename(block):
    return "block_%02d_%s_ram_0x%08x_file_0x%06x.bin" % (
        block["block_index"], block["name"].lower(), block["ram_offset"],
        block["file_payload"])


def target_address(block, offset):
    if block["type"] == 7:
        return "n/a"

    return "`0x%08x`" % (block["ram_offset"] + offset)


def target_offset(block):
    if block["type"] == 7:
        return "n/a"

    return "`0x%08x`" % block["ram_offset"]


def find_nonzero_words(payload, maximum=32):
    found = []

    for offset in range(0, max(0, len(payload) - 3), 4):
        value = int.from_bytes(payload[offset:offset + 4], "little")
        if value == 0:
            continue

        found.append((offset, value))
        if len(found) >= maximum:
            break

    return found


def write_raw_views(block, output_dir):
    payload = block["payload"]
    prefix = output_dir / block_filename(block)
    view24 = prefix.with_suffix(".24bit.txt")
    view32 = prefix.with_suffix(".32bit.txt")

    with view24.open("w", encoding="utf-8") as output:
        output.write("Raw 24-bit lane view\n")
        output.write("====================\n\n")
        output.write("This is not a true disassembly. Xtensa instructions may be\n")
        output.write("16 or 24 bits depending on core options and opcode stream.\n")
        output.write("The three lanes below make byte-order and local patterns visible.\n\n")
        for lane in range(3):
            output.write("Lane %d\n" % lane)
            output.write("------\n")
            for offset in range(lane, min(len(payload) - 2, lane + 192), 3):
                raw = payload[offset:offset + 3]
                value = int.from_bytes(raw, "little")
                output.write("0x%08x: %02x %02x %02x    le24=0x%06x\n" % (
                    block["ram_offset"] + offset, raw[0], raw[1], raw[2],
                    value))
            output.write("\n")

    with view32.open("w", encoding="utf-8") as output:
        output.write("Raw 32-bit little-endian word view\n")
        output.write("==================================\n\n")
        output.write("This is useful for spotting literal pools, pointers, and tables.\n")
        output.write("It is not a CPU disassembly.\n\n")
        for offset in range(0, min(len(payload) - 3, 256), 4):
            raw = payload[offset:offset + 4]
            value = int.from_bytes(raw, "little")
            output.write("0x%08x: %02x %02x %02x %02x    le32=0x%08x\n" % (
                block["ram_offset"] + offset, raw[0], raw[1], raw[2], raw[3],
                value))

    return view24, view32


def write_report(path, firmware_path, data, blocks, extracted_views):
    header = next(item for item in iter_blocks(data) if item["kind"] == "header")

    with path.open("w", encoding="utf-8") as output:
        output.write("# Intel SST firmware limited disassembly notes\n\n")
        output.write("Firmware: `%s`\n\n" % firmware_path)
        output.write("SHA-256: `%s`\n\n" % hashlib.sha256(data).hexdigest())
        output.write("Container: `$SST`, module count `%d`, format `%d`.\n\n" % (
            header["module_count"], header["file_format"]))

        output.write("## Disassembly status\n\n")
        output.write("- The firmware is a raw SST container, not an ELF file.\n")
        output.write("- Local MSYS binutils does not include an Xtensa target.\n")
        output.write("- Android LLVM objdump installed locally also has no Xtensa target.\n")
        output.write("- A real decode needs an Xtensa/HiFi-compatible disassembler and the ")
        output.write("right core configuration.\n")
        output.write("- The extracted IRAM files below are the right inputs for that later ")
        output.write("decoder.\n\n")

        output.write("## Extracted block summary\n\n")
        output.write("| Block | RAM | RAM offset | Size | Nonzero | Entropy | SHA-256 prefix |\n")
        output.write("| --- | --- | ---: | ---: | ---: | ---: | --- |\n")
        for block in blocks:
            output.write("| %d | %s | %s | %d | %d | %.3f | `%s` |\n" % (
                block["block_index"], block["name"], target_offset(block),
                block["size"], block["nonzero"], block["entropy"],
                block["sha256"][:16]))
        output.write("\n")

        output.write("## CUSTOM_INFO nonzero words\n\n")
        output.write("Block 0 is firmware metadata rather than a RAM payload. These words ")
        output.write("are useful as clues, but the driver should not map them to a target ")
        output.write("address.\n\n")
        for block in blocks:
            if block["type"] != 7:
                continue

            for offset, value in find_nonzero_words(block["payload"]):
                output.write("- File `0x%06x`, CUSTOM_INFO offset `0x%04x`: "
                    "`0x%08x`\n" % (
                        block["file_payload"] + offset, offset, value))
        output.write("\n")

        output.write("## Aligned reference-word counts\n\n")
        output.write("These counts are from aligned 32-bit words that fall inside known ")
        output.write("host offset or DSP-view address ranges. The DSP-view ranges are the ")
        output.write("more interesting ones for code and literal pools.\n\n")
        output.write("| Block | RAM | iram_dsp | dram_dsp | ddr_dsp | lpe_sram |\n")
        output.write("| --- | --- | ---: | ---: | ---: | ---: |\n")
        for block in blocks:
            counts = count_reference_classes(block["payload"])
            output.write("| %d | %s | %d | %d | %d | %d |\n" % (
                block["block_index"], block["name"],
                counts["iram_dsp"], counts["dram_dsp"], counts["ddr_dsp"],
                counts["lpe_sram"]))
        output.write("\n")

        output.write("## IRAM extraction files\n\n")
        for block, view24, view32 in extracted_views:
            output.write("- Block %d at RAM `0x%08x`, size `%d`:\n" % (
                block["block_index"], block["ram_offset"], block["size"]))
            output.write("  - `%s`\n" % view24)
            output.write("  - `%s`\n" % view32)
        output.write("\n")

        output.write("## Strings\n\n")
        for block in blocks:
            strings = find_strings(block["payload"])
            if not strings:
                continue

            output.write("### Block %d %s\n\n" % (
                block["block_index"], block["name"]))
            for offset, text in strings:
                output.write("- RAM %s, file `0x%06x`: `%s`\n" % (
                    target_address(block, offset),
                    block["file_payload"] + offset,
                    text.replace("`", "'")))
            output.write("\n")

        output.write("## Zero runs\n\n")
        for block in blocks:
            runs = find_zero_runs(block["payload"])
            if not runs:
                continue

            output.write("### Block %d %s\n\n" % (
                block["block_index"], block["name"]))
            for offset, size in runs:
                output.write("- RAM %s, file `0x%06x`, size `%d`\n" % (
                    target_address(block, offset),
                    block["file_payload"] + offset, size))
            output.write("\n")

        output.write("## Possible literal/reference words\n\n")
        output.write("These are 32-bit little-endian aligned words that fall inside known ")
        output.write("IRAM, DRAM, DDR, or LPE ranges. They are hints only because instruction ")
        output.write("bytes can accidentally look like small offsets.\n\n")
        for block in blocks:
            candidates = find_literal_candidates(block["payload"])
            if not candidates:
                continue

            output.write("### Block %d %s\n\n" % (
                block["block_index"], block["name"]))
            for offset, value, classification in candidates[:24]:
                output.write("- RAM %s, file `0x%06x`: `0x%08x` %s\n" % (
                    target_address(block, offset),
                    block["file_payload"] + offset, value, classification))
            if len(candidates) > 24:
                output.write("- ... %d more omitted\n" % (len(candidates) - 24))
            output.write("\n")

        output.write("## Practical takeaways\n\n")
        output.write("- Block extraction gives us stable binary inputs for a future real ")
        output.write("Xtensa disassembler.\n")
        output.write("- The all-zero DRAM/DDR blocks are still data-layout facts, not ")
        output.write("instructions.\n")
        output.write("- Driver bring-up should keep treating zero-fill as metadata until ")
        output.write("we have evidence that reset does not clear the corresponding DSP RAM.\n")
        output.write("- The raw IRAM views can still reveal repeated tables or literals, but ")
        output.write("they should not be used as opcode truth.\n")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--out-dir", type=Path,
        default=Path("build/firmware_disassembly"))
    parser.add_argument("--report", type=Path,
        default=Path("docs/fw_sst_22a8_disassembly_notes.md"))
    args = parser.parse_args()

    data = args.firmware.read_bytes()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    args.report.parent.mkdir(parents=True, exist_ok=True)

    blocks = [item for item in iter_blocks(data) if item["kind"] == "block"]
    extracted_views = []

    for block in blocks:
        block_path = args.out_dir / block_filename(block)
        block_path.write_bytes(block["payload"])
        if block["type"] == 1:
            view24, view32 = write_raw_views(block, args.out_dir)
            extracted_views.append((block, view24, view32))

    write_report(args.report, args.firmware, data, blocks, extracted_views)
    print("wrote %s" % args.report)
    print("extracted %d blocks to %s" % (len(blocks), args.out_dir))


if __name__ == "__main__":
    main()


# end of disassemble_sst_firmware.py
