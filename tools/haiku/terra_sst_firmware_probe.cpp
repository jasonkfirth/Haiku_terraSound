/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_sst_firmware_probe.cpp

    Purpose:

        Inspect the Intel SST firmware image used by the Asus C202S audio
        engine before the Haiku kernel driver attempts to load it.

    Responsibilities:

        - validate the outer "$SST" firmware header
        - walk the module and block tables with bounds checks
        - report which LPE RAM targets each firmware block expects
        - provide a small userland reference for the later kernel loader

    This file intentionally does NOT contain:

        - kernel MMIO writes
        - DSP reset or start sequencing
        - mailbox IPC
        - PCM stream setup
*/


#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ------------------------------------------------------------------------- */
/* Firmware constants                                                        */
/* ------------------------------------------------------------------------- */

/*
    Linux's Atom SST driver validates this image with the structures in
    sound/soc/intel/atom/sst/sst.h. The firmware file is little-endian and
    starts with "$SST", followed by one or more module records.
*/

#define TERRASST_FW_SIGNATURE "$SST"
#define TERRASST_RAM_IRAM 1
#define TERRASST_RAM_DRAM 2
#define TERRASST_RAM_DDR 5
#define TERRASST_RAM_CUSTOM_INFO 7


/* ------------------------------------------------------------------------- */
/* Packed firmware layouts                                                   */
/* ------------------------------------------------------------------------- */

#pragma pack(push, 1)

struct terra_sst_fw_header {
	char signature[4];
	uint32_t fileSize;
	uint32_t modules;
	uint32_t fileFormat;
	uint32_t reserved[4];
};

struct terra_sst_module_header {
	char signature[4];
	uint32_t moduleSize;
	uint32_t blocks;
	uint32_t type;
	uint32_t entryPoint;
};

struct terra_sst_block_info {
	uint32_t type;
	uint32_t size;
	uint32_t ramOffset;
	uint32_t reserved;
};

#pragma pack(pop)


/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static const char*
ram_type_name(uint32_t type)
{
	switch (type) {
		case TERRASST_RAM_IRAM:
			return "IRAM";
		case TERRASST_RAM_DRAM:
			return "DRAM";
		case TERRASST_RAM_DDR:
			return "DDR";
		case TERRASST_RAM_CUSTOM_INFO:
			return "CUSTOM_INFO";
		default:
			return "unknown";
	}
}


static bool
checked_advance(size_t cursor, size_t amount, size_t limit, size_t* next)
{
	if (next == NULL)
		return false;

	if (amount > limit || cursor > limit - amount)
		return false;

	*next = cursor + amount;
	return true;
}


/* ------------------------------------------------------------------------- */
/* Firmware parser                                                           */
/* ------------------------------------------------------------------------- */

static int
parse_firmware(const uint8_t* data, size_t size)
{
	terra_sst_fw_header header;
	size_t cursor;
	uint64_t iramBytes = 0;
	uint64_t dramBytes = 0;
	uint64_t ddrBytes = 0;
	uint32_t iramEnd = 0;
	uint32_t dramEnd = 0;
	uint32_t ddrEnd = 0;

	if (data == NULL)
		return 1;

	if (size < sizeof(terra_sst_fw_header)) {
		fprintf(stderr, "firmware is too small for an SST header\n");
		return 1;
	}

	memcpy(&header, data, sizeof(header));
	if (memcmp(header.signature, TERRASST_FW_SIGNATURE, 4) != 0) {
		fprintf(stderr, "firmware signature is not $SST\n");
		return 1;
	}

	if (size - sizeof(terra_sst_fw_header) != header.fileSize) {
		fprintf(stderr,
			"firmware size mismatch: file=%zu header_payload=%u\n",
			size, header.fileSize);
		return 1;
	}

	printf("Terra SST firmware probe\n");
	printf("signature: %.4s\n", header.signature);
	printf("file_size: %u\n", header.fileSize);
	printf("modules: %u\n", header.modules);
	printf("file_format: %u\n", header.fileFormat);

	cursor = sizeof(terra_sst_fw_header);

	for (uint32_t moduleIndex = 0; moduleIndex < header.modules;
			moduleIndex++) {
		terra_sst_module_header module;
		size_t moduleStart;
		size_t modulePayloadStart;
		size_t moduleEnd;
		size_t blockCursor;

		moduleStart = cursor;
		if (!checked_advance(cursor, sizeof(terra_sst_module_header), size,
				&modulePayloadStart)) {
			fprintf(stderr, "module %u header extends past firmware\n",
				moduleIndex);
			return 1;
		}

		memcpy(&module, data + moduleStart, sizeof(module));
		/*
		    Linux logs the module signature but does not reject alternate
		    values here. The Braswell image starts the module with "$SST",
		    so the safe rule is to bounds-check the record and report what
		    the firmware actually says.
		*/
		if (!checked_advance(modulePayloadStart, module.moduleSize, size,
				&moduleEnd)) {
			fprintf(stderr, "module %u extends past firmware\n",
				moduleIndex);
			return 1;
		}

		printf("module %u: signature=%.4s size=%u blocks=%u type=%u "
			"entry=0x%08x\n", moduleIndex, module.signature,
			module.moduleSize, module.blocks, module.type,
			module.entryPoint);

		blockCursor = modulePayloadStart;
		for (uint32_t blockIndex = 0; blockIndex < module.blocks;
				blockIndex++) {
			terra_sst_block_info block;
			size_t payloadStart;
			size_t payloadEnd;

			if (!checked_advance(blockCursor, sizeof(terra_sst_block_info),
					moduleEnd, &payloadStart)) {
				fprintf(stderr, "module %u block %u header is truncated\n",
					moduleIndex, blockIndex);
				return 1;
			}

			memcpy(&block, data + blockCursor, sizeof(block));
			if (!checked_advance(payloadStart, block.size, moduleEnd,
					&payloadEnd)) {
				fprintf(stderr, "module %u block %u payload is truncated\n",
					moduleIndex, blockIndex);
				return 1;
			}

			printf("  block %u: type=%u(%s) size=%u ram_offset=0x%08x\n",
				blockIndex, block.type, ram_type_name(block.type),
				block.size, block.ramOffset);

			switch (block.type) {
				case TERRASST_RAM_IRAM:
					iramBytes += block.size;
					if (block.ramOffset + block.size > iramEnd)
						iramEnd = block.ramOffset + block.size;
					break;
				case TERRASST_RAM_DRAM:
					dramBytes += block.size;
					if (block.ramOffset + block.size > dramEnd)
						dramEnd = block.ramOffset + block.size;
					break;
				case TERRASST_RAM_DDR:
					ddrBytes += block.size;
					if (block.ramOffset + block.size > ddrEnd)
						ddrEnd = block.ramOffset + block.size;
					break;
				default:
					break;
			}

			blockCursor = payloadEnd;
		}

		if (blockCursor != moduleEnd) {
			printf("  trailing_bytes: %zu\n", moduleEnd - blockCursor);
		}

		cursor = moduleEnd;
	}

	if (cursor != size)
		printf("trailing_firmware_bytes: %zu\n", size - cursor);

	printf("copy_totals: iram=%llu dram=%llu ddr=%llu\n",
		static_cast<unsigned long long>(iramBytes),
		static_cast<unsigned long long>(dramBytes),
		static_cast<unsigned long long>(ddrBytes));
	printf("copy_extents: iram_end=0x%08x dram_end=0x%08x "
		"ddr_end=0x%08x\n", iramEnd, dramEnd, ddrEnd);

	return 0;
}


/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

int
main(int argc, char** argv)
{
	const char* path;
	FILE* file;
	long fileSize;
	uint8_t* data;
	size_t bytesRead;
	int result;

	path = argc > 1 ? argv[1] :
		"third_party/linux_firmware/intel/fw_sst_22a8.bin";

	file = fopen(path, "rb");
	if (file == NULL) {
		perror(path);
		return 1;
	}

	if (fseek(file, 0, SEEK_END) != 0) {
		perror("fseek");
		fclose(file);
		return 1;
	}

	fileSize = ftell(file);
	if (fileSize < 0) {
		perror("ftell");
		fclose(file);
		return 1;
	}

	/* Reject empty/truncated containers before allocation and byte access. */
	if (static_cast<uintmax_t>(fileSize) < sizeof(terra_sst_fw_header)
			|| static_cast<uintmax_t>(fileSize) > SIZE_MAX) {
		fprintf(stderr, "invalid firmware size: %ld\n", fileSize);
		fclose(file);
		return 1;
	}

	if (fseek(file, 0, SEEK_SET) != 0) {
		perror("fseek");
		fclose(file);
		return 1;
	}

	data = static_cast<uint8_t*>(malloc(static_cast<size_t>(fileSize)));
	if (data == NULL) {
		fprintf(stderr, "unable to allocate %ld bytes\n", fileSize);
		fclose(file);
		return 1;
	}

	bytesRead = fread(data, 1, static_cast<size_t>(fileSize), file);
	fclose(file);

	if (bytesRead != static_cast<size_t>(fileSize)) {
		fprintf(stderr, "short read: got %zu expected %ld\n", bytesRead,
			fileSize);
		free(data);
		return 1;
	}

	result = parse_firmware(data, static_cast<size_t>(fileSize));
	free(data);
	return result;
}

/* end of terra_sst_firmware_probe.cpp */
