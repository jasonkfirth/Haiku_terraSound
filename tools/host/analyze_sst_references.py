#!/usr/bin/env python3
#
# Project: Haiku Terra Sound
# --------------------------
#
# File: analyze_sst_references.py
#
# Purpose:
#
#     Build a cross-reference map for the raw Intel SST firmware image.
#
# Responsibilities:
#
#     - parse the packed "$SST" firmware container
#     - model each IRAM, DRAM, and DDR payload in DSP address space
#     - scan aligned 32-bit words for references into loaded firmware blocks
#     - identify references into initialized data versus zero-fill regions
#     - write a Markdown report for driver bring-up decisions
#
# This file intentionally does NOT contain:
#
#     - instruction decoding
#     - Haiku kernel code
#     - MMIO access
#     - target-side probing
#

import argparse
import collections
import hashlib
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

DSP_BASES = {
    1: 0xff2c0000,
    2: 0xff300000,
    5: 0xc0000000,
}

DRAM_FAULT_WINDOWS = (
    ("confirmed-1", 0x0000a120, 0x00001000),
    ("confirmed-2", 0x00016120, 0x00001000),
    ("predicted-3", 0x00022120, 0x00001000),
)


# ---------------------------------------------------------------------------
# Small helpers
# ---------------------------------------------------------------------------

def access_size(payload_size):
    return (payload_size + 3) & ~3


def iter_blocks(data):
    if len(data) < FW_HEADER.size:
        raise ValueError("firmware header is truncated")

    signature, file_size, module_count, _file_format, *_reserved = \
        FW_HEADER.unpack_from(data, 0)

    if signature != b"$SST":
        raise ValueError("firmware signature is not $SST")

    if len(data) != file_size + FW_HEADER.size:
        raise ValueError("firmware size does not match SST header")

    cursor = FW_HEADER.size
    for module_index in range(module_count):
        module_start = cursor
        if module_start > len(data) - MODULE_HEADER.size:
            raise ValueError("module header extends beyond firmware")

        _module_signature, module_size, block_count, _module_type, _entry = \
            MODULE_HEADER.unpack_from(data, module_start)
        module_payload = module_start + MODULE_HEADER.size
        module_end = module_payload + module_size
        if module_size > len(data) or module_payload > len(data) - module_size:
            raise ValueError("module payload extends beyond firmware")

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
            dsp_base = DSP_BASES.get(block_type)
            if dsp_base is None:
                dsp_start = None
                dsp_end = None
            else:
                dsp_start = dsp_base + ram_offset
                dsp_end = dsp_start + access_size(block_size)

            yield {
                "module_index": module_index,
                "block_index": block_index,
                "type": block_type,
                "name": RAM_NAMES.get(block_type, "UNKNOWN"),
                "size": block_size,
                "access_size": access_size(block_size),
                "ram_offset": ram_offset,
                "ram_end": ram_offset + block_size,
                "file_payload": payload_start,
                "file_end": payload_end,
                "reserved": reserved_word,
                "payload": payload,
                "nonzero": sum(1 for byte in payload if byte != 0),
                "sha256": hashlib.sha256(payload).hexdigest(),
                "dsp_start": dsp_start,
                "dsp_end": dsp_end,
            }

            block_cursor = payload_end

        if block_cursor != module_end:
            raise ValueError("module block walk did not end on module boundary")

        cursor = module_end

    if cursor != len(data):
        raise ValueError("module walk did not end on firmware boundary")


def block_label(block):
    return "block %02d %s" % (block["block_index"], block["name"])


def is_loaded_block(block):
    return block["dsp_start"] is not None


def is_zero_block(block):
    return block["size"] != 0 and block["nonzero"] == 0


def find_target_block(blocks, value):
    for block in blocks:
        if not is_loaded_block(block):
            continue

        if block["dsp_start"] <= value < block["dsp_end"]:
            return block

    return None


def scan_aligned_references(blocks):
    references = []
    matrix = collections.Counter()
    zero_targets = collections.Counter()

    for source in blocks:
        payload = source["payload"]
        for offset in range(0, max(0, len(payload) - 3), 4):
            value = int.from_bytes(payload[offset:offset + 4], "little")
            target = find_target_block(blocks, value)
            if target is None:
                continue

            references.append({
                "source": source,
                "target": target,
                "source_offset": offset,
                "source_file": source["file_payload"] + offset,
                "source_ram": source["ram_offset"] + offset,
                "value": value,
                "target_delta": value - target["dsp_start"],
            })
            matrix[(source["block_index"], target["block_index"])] += 1
            if is_zero_block(target):
                zero_targets[target["block_index"]] += 1

    return references, matrix, zero_targets


def write_memory_map(output, blocks):
    output.write("## Firmware memory map\n\n")
    output.write("| Block | RAM | RAM range | DSP range | Size | Kind |\n")
    output.write("| --- | --- | --- | --- | ---: | --- |\n")

    for block in blocks:
        if not is_loaded_block(block):
            dsp_range = "n/a"
            ram_range = "n/a"
        else:
            ram_range = "`0x%08x..0x%08x`" % (
                block["ram_offset"], block["ram_offset"]
                    + block["access_size"] - 1)
            dsp_range = "`0x%08x..0x%08x`" % (
                block["dsp_start"], block["dsp_end"] - 1)

        if is_zero_block(block):
            kind = "zero-fill"
        elif block["nonzero"] == 0:
            kind = "empty"
        else:
            kind = "initialized"

        output.write("| %d | %s | %s | %s | %d | %s |\n" % (
            block["block_index"], block["name"], ram_range, dsp_range,
            block["size"], kind))

    output.write("\n")


def write_matrix(output, blocks, matrix):
    output.write("## Aligned 32-bit cross-reference matrix\n\n")
    output.write("Only words that point into another loaded firmware block are counted. ")
    output.write("These are likely literal pools or tables, not decoded instructions.\n\n")
    output.write("| Source | Target | Count | Target kind |\n")
    output.write("| --- | --- | ---: | --- |\n")

    for (source_index, target_index), count in sorted(matrix.items()):
        source = blocks[source_index]
        target = blocks[target_index]
        kind = "zero-fill" if is_zero_block(target) else "initialized"
        output.write("| %s | %s | %d | %s |\n" % (
            block_label(source), block_label(target), count, kind))

    output.write("\n")


def write_zero_reference_samples(output, references):
    output.write("## References into zero-fill blocks\n\n")
    zero_refs = [ref for ref in references if is_zero_block(ref["target"])]
    if not zero_refs:
        output.write("No aligned references into zero-fill blocks were found.\n\n")
        return

    grouped = collections.defaultdict(list)
    for ref in zero_refs:
        grouped[ref["target"]["block_index"]].append(ref)

    for target_index in sorted(grouped):
        refs = grouped[target_index]
        target = refs[0]["target"]
        output.write("### %s\n\n" % block_label(target))
        output.write("Target DSP range: `0x%08x..0x%08x`.\n\n" % (
            target["dsp_start"], target["dsp_end"] - 1))
        output.write("| Source | Source RAM | Source file | Word | Target offset |\n")
        output.write("| --- | ---: | ---: | ---: | ---: |\n")
        for ref in refs[:32]:
            output.write("| %s | `0x%08x` | `0x%06x` | `0x%08x` | `0x%08x` |\n" % (
                block_label(ref["source"]), ref["source_ram"],
                ref["source_file"], ref["value"], ref["target_delta"]))

        if len(refs) > 32:
            output.write("| ... | ... | ... | ... | %d more omitted |\n" % (
                len(refs) - 32))
        output.write("\n")


def write_fault_window_references(output, references):
    output.write("## References into known DRAM fault windows\n\n")
    output.write("These are aligned words that point into the same DRAM ranges that ")
    output.write("caused target faults during zero-fill write testing. A reference here ")
    output.write("does not prove the word is executable code, but it does prove the ")
    output.write("firmware image carries addresses into the region.\n\n")

    for name, start, size in DRAM_FAULT_WINDOWS:
        dsp_start = DSP_BASES[2] + start
        dsp_end = dsp_start + size
        matches = [
            ref for ref in references
            if dsp_start <= ref["value"] < dsp_end
        ]

        output.write("### %s\n\n" % name)
        output.write("DRAM offset range: `0x%08x..0x%08x`.\n\n" % (
            start, start + size - 1))
        output.write("DSP range: `0x%08x..0x%08x`.\n\n" % (
            dsp_start, dsp_end - 1))
        output.write("Reference count: `%d`.\n\n" % len(matches))
        if not matches:
            continue

        output.write("| Source | Source RAM | Source file | Word | Window delta |\n")
        output.write("| --- | ---: | ---: | ---: | ---: |\n")
        for ref in matches[:32]:
            output.write("| %s | `0x%08x` | `0x%06x` | `0x%08x` | "
                "`0x%08x` |\n" % (
                    block_label(ref["source"]), ref["source_ram"],
                    ref["source_file"], ref["value"],
                    ref["value"] - dsp_start))
        if len(matches) > 32:
            output.write("| ... | ... | ... | ... | %d more omitted |\n" % (
                len(matches) - 32))
        output.write("\n")


def write_interpretation(output, zero_targets):
    output.write("## Interpretation for the Haiku loader\n\n")
    if zero_targets:
        output.write("- The firmware does contain references into all-zero blocks. ")
        output.write("That means those blocks are probably BSS/workspace, not disposable ")
        output.write("padding.\n")
    else:
        output.write("- No direct aligned references into all-zero blocks were found in this ")
        output.write("pass.\n")

    output.write("- Skipping zero-fill writes remains the safer kernel bring-up behavior ")
    output.write("because the payload bytes carry no information and the target has ")
    output.write("already faulted while writing them.\n")
    output.write("- For final DSP boot correctness, reset must leave those referenced ")
    output.write("regions zeroed, or we need a safer zeroing mechanism than the current ")
    output.write("faulting MMIO path.\n")
    output.write("- The driver should continue reporting skipped zero-fill ranges so a ")
    output.write("failed boot can be correlated with exact BSS regions.\n\n")


def write_report(report_path, firmware_path, data, blocks, references, matrix,
        zero_targets):
    with report_path.open("w", encoding="utf-8") as output:
        output.write("# Intel SST firmware cross-reference analysis\n\n")
        output.write("Firmware: `%s`\n\n" % firmware_path)
        output.write("SHA-256: `%s`\n\n" % hashlib.sha256(data).hexdigest())
        output.write("Scan method: aligned 32-bit little-endian words only.\n\n")

        write_memory_map(output, blocks)
        write_matrix(output, blocks, matrix)
        write_zero_reference_samples(output, references)
        write_fault_window_references(output, references)
        write_interpretation(output, zero_targets)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("firmware", type=Path)
    parser.add_argument("--report", type=Path,
        default=Path("docs/fw_sst_22a8_reference_map.md"))
    args = parser.parse_args()

    data = args.firmware.read_bytes()
    args.report.parent.mkdir(parents=True, exist_ok=True)
    blocks = list(iter_blocks(data))
    references, matrix, zero_targets = scan_aligned_references(blocks)
    write_report(args.report, args.firmware, data, blocks, references, matrix,
        zero_targets)
    print("wrote %s" % args.report)
    print("found %d aligned block references" % len(references))
    print("zero-fill target blocks referenced: %s" % (
        ", ".join(str(index) for index in sorted(zero_targets)) or "none"))


if __name__ == "__main__":
    main()


# end of analyze_sst_references.py
