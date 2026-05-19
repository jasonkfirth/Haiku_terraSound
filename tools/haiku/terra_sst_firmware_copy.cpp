/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_sst_firmware_copy.cpp

    Purpose:

        Send the validated Intel SST firmware image to the Terra sound driver
        through an explicit write operation.

    Responsibilities:

        - read the complete fw_sst_22a8.bin image from disk
        - write the complete image to /dev/audio/terra_sound/0 once
        - report whether the driver accepted the copy-only request
        - request optional post-start SST IPC probes

    This file intentionally does NOT contain:

        - firmware parsing
        - direct MMIO access
        - DSP reset/start sequencing
        - playback or PCM stream setup
*/


#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* Defaults                                                                  */
/* ------------------------------------------------------------------------- */

#define TERRA_SOUND_DEVICE "/dev/audio/terra_sound/0"
#define TERRA_SST_FIRMWARE \
	"/boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin"

#define TERRA_SST_COPY_MAGIC 0x54534350
#define TERRA_SST_COPY_FLAG_IRAM 0x00000001
#define TERRA_SST_COPY_FLAG_DRAM 0x00000002
#define TERRA_SST_COPY_FLAG_DDR 0x00000004
#define TERRA_SST_COPY_FLAG_LINUX_LOAD 0x00100000
#define TERRA_SST_COPY_FLAG_SAFE_IMAGE 0x00200000
#define TERRA_SST_COPY_FLAG_SESSION_COPY 0x00400000
#define TERRA_SST_COPY_FLAG_MAP_ONLY 0x00800000
#define TERRA_SST_COPY_FLAG_DRY_RUN 0x01000000
#define TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK 0x02000000
#define TERRA_SST_COPY_FLAG_CONFIGURE_SSP 0x04000000
#define TERRA_SST_COPY_FLAG_START_STREAM 0x08000000
#define TERRA_SST_COPY_FLAG_ALLOC_STREAM 0x10000000
#define TERRA_SST_COPY_FLAG_IPC_VERSION 0x20000000
#define TERRA_SST_COPY_FLAG_RESET_FIRST 0x80000000
#define TERRA_SST_COPY_FLAG_START_AFTER 0x40000000
#define TERRA_SST_COPY_FLAG_ALL \
	(TERRA_SST_COPY_FLAG_IRAM | TERRA_SST_COPY_FLAG_DRAM \
		| TERRA_SST_COPY_FLAG_DDR)


/* ------------------------------------------------------------------------- */
/* Driver request layout                                                     */
/* ------------------------------------------------------------------------- */

struct terra_sst_copy_request {
	uint32_t magic;
	uint32_t flags;
	uint32_t firmwareSize;
	uint32_t selectedBlock;
	uint32_t byteLimit;
	uint32_t byteOffset;
};


/* ------------------------------------------------------------------------- */
/* File loading                                                              */
/* ------------------------------------------------------------------------- */

static int
load_file(const char* path, uint8_t** data, size_t* size)
{
	FILE* file;
	long length;
	size_t bytesRead;

	if (path == NULL || data == NULL || size == NULL)
		return EINVAL;

	*data = NULL;
	*size = 0;

	file = fopen(path, "rb");
	if (file == NULL)
		return errno;

	if (fseek(file, 0, SEEK_END) != 0) {
		int error = errno;
		fclose(file);
		return error;
	}

	length = ftell(file);
	if (length < 0) {
		int error = errno;
		fclose(file);
		return error;
	}

	if (fseek(file, 0, SEEK_SET) != 0) {
		int error = errno;
		fclose(file);
		return error;
	}

	*data = static_cast<uint8_t*>(malloc(static_cast<size_t>(length)));
	if (*data == NULL && length != 0) {
		fclose(file);
		return ENOMEM;
	}

	bytesRead = fread(*data, 1, static_cast<size_t>(length), file);
	fclose(file);

	if (bytesRead != static_cast<size_t>(length)) {
		free(*data);
		*data = NULL;
		return EIO;
	}

	*size = static_cast<size_t>(length);
	return 0;
}


static uint32_t
parse_copy_flags(const char* text)
{
	if (text == NULL)
		return TERRA_SST_COPY_FLAG_DRY_RUN;

	if (strncmp(text, "reset+", 6) == 0) {
		uint32_t innerFlags = parse_copy_flags(text + 6);
		if (innerFlags == 0)
			return 0;

		return innerFlags | TERRA_SST_COPY_FLAG_RESET_FIRST;
	}

	if (strcmp(text, "dry-run") == 0 || strcmp(text, "parse-only") == 0)
		return TERRA_SST_COPY_FLAG_DRY_RUN;

	if (strcmp(text, "validate-firmware") == 0)
		return TERRA_SST_COPY_FLAG_DRY_RUN;

	if (strcmp(text, "reset-only") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST;

	if (strcmp(text, "linux-copy") == 0
			|| strcmp(text, "linux-reference-copy") == 0
			|| strcmp(text, "linux-shape-copy") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_LINUX_LOAD;
	}

	if (strcmp(text, "linux-load") == 0
			|| strcmp(text, "linux-reference-load") == 0
			|| strcmp(text, "linux-shape-load") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_LINUX_LOAD
			| TERRA_SST_COPY_FLAG_START_AFTER;
	}

	if (strcmp(text, "linux-ssp") == 0
			|| strcmp(text, "linux-reference-ssp") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_LINUX_LOAD
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_CONFIGURE_SSP;
	}

	if (strcmp(text, "safe-image") == 0
			|| strcmp(text, "copy-safe-image") == 0
			|| strcmp(text, "safe-image-through") == 0
			|| strcmp(text, "load-safe") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_SAFE_IMAGE;
	}

	if (strcmp(text, "map-only-iram") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_MAP_ONLY
			| TERRA_SST_COPY_FLAG_IRAM;

	if (strcmp(text, "map-only-dram") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_MAP_ONLY
			| TERRA_SST_COPY_FLAG_DRAM;

	if (strcmp(text, "map-only-ddr") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_MAP_ONLY
			| TERRA_SST_COPY_FLAG_DDR;

	if (strcmp(text, "copy-iram") == 0 || strcmp(text, "iram") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_IRAM;

	if (strcmp(text, "copy-dram") == 0 || strcmp(text, "dram") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_DRAM;

	if (strcmp(text, "copy-ddr") == 0 || strcmp(text, "ddr") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_DDR;

	if (strcmp(text, "stage-iram") == 0
			|| strcmp(text, "session-iram") == 0
			|| strcmp(text, "copy-iram-session") == 0) {
		return TERRA_SST_COPY_FLAG_SESSION_COPY | TERRA_SST_COPY_FLAG_IRAM;
	}

	if (strcmp(text, "stage-dram") == 0
			|| strcmp(text, "session-dram") == 0
			|| strcmp(text, "copy-dram-session") == 0) {
		return TERRA_SST_COPY_FLAG_SESSION_COPY | TERRA_SST_COPY_FLAG_DRAM;
	}

	if (strcmp(text, "stage-ddr") == 0
			|| strcmp(text, "session-ddr") == 0
			|| strcmp(text, "copy-ddr-session") == 0) {
		return TERRA_SST_COPY_FLAG_SESSION_COPY | TERRA_SST_COPY_FLAG_DDR;
	}

	if (strcmp(text, "copy-firmware") == 0 || strcmp(text, "all") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL;

	if (strcmp(text, "boot-firmware") == 0 || strcmp(text, "all+start") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER;

	if (strcmp(text, "tone") == 0
			|| strcmp(text, "middle-c") == 0
			|| strcmp(text, "safe-tone") == 0) {
		return TERRA_SST_COPY_FLAG_ALL | TERRA_SST_COPY_FLAG_RESET_FIRST
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM
			| TERRA_SST_COPY_FLAG_START_STREAM;
	}

	if (strcmp(text, "version") == 0
			|| strcmp(text, "get-version") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_IPC_VERSION;
	}

	if (strcmp(text, "alloc") == 0
			|| strcmp(text, "alloc-stream") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM;
	}

	if (strcmp(text, "run") == 0
			|| strcmp(text, "start-stream") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM
			| TERRA_SST_COPY_FLAG_START_STREAM;
	}

	if (strcmp(text, "ssp") == 0
			|| strcmp(text, "configure-ssp") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_CONFIGURE_SSP;
	}

	if (strcmp(text, "ssp-only") == 0
			|| strcmp(text, "post-ssp") == 0
			|| strcmp(text, "configure-ssp-only") == 0) {
		return TERRA_SST_COPY_FLAG_CONFIGURE_SSP;
	}

	if (strcmp(text, "route") == 0
			|| strcmp(text, "route-playback") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK;
	}

	if (strcmp(text, "all+start+version") == 0
			|| strcmp(text, "all+start+get-version") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER | TERRA_SST_COPY_FLAG_IPC_VERSION;
	}

	if (strcmp(text, "all+start+alloc") == 0
			|| strcmp(text, "all+start+alloc-stream") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM;
	}

	if (strcmp(text, "all+start+ssp") == 0
			|| strcmp(text, "all+start+configure-ssp") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER
			| TERRA_SST_COPY_FLAG_CONFIGURE_SSP;
	}

	if (strcmp(text, "all+start+ssp+route") == 0
			|| strcmp(text, "all+start+configure-ssp+route-playback")
				== 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER | TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK;
	}

	if (strcmp(text, "all+start+ssp+alloc") == 0
			|| strcmp(text, "all+start+configure-ssp+alloc") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER | TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM;
	}

	if (strcmp(text, "all+start+alloc+run") == 0
			|| strcmp(text, "all+start+alloc+start-stream") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER | TERRA_SST_COPY_FLAG_ALLOC_STREAM
			| TERRA_SST_COPY_FLAG_START_STREAM;
	}

	if (strcmp(text, "all+start+ssp+alloc+run") == 0
			|| strcmp(text,
				"all+start+configure-ssp+alloc+start-stream") == 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER | TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM
			| TERRA_SST_COPY_FLAG_START_STREAM;
	}

	if (strcmp(text, "all+start+ssp+route+alloc+run") == 0
			|| strcmp(text,
				"all+start+configure-ssp+route-playback+alloc+start-stream")
				== 0) {
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL
			| TERRA_SST_COPY_FLAG_START_AFTER | TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM
			| TERRA_SST_COPY_FLAG_START_STREAM;
	}

	if (strcmp(text, "iram+dram") == 0 || strcmp(text, "dram+iram") == 0)
		return TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_IRAM
			| TERRA_SST_COPY_FLAG_DRAM;

	return 0;
}


static int
mode_is_header_only(uint32_t copyFlags)
{
	return (copyFlags & (TERRA_SST_COPY_FLAG_CONFIGURE_SSP
		| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK
		| TERRA_SST_COPY_FLAG_ALLOC_STREAM
		| TERRA_SST_COPY_FLAG_START_STREAM)) != 0;
}


/* ------------------------------------------------------------------------- */
/* Entry point                                                               */
/* ------------------------------------------------------------------------- */

int
main(int argc, char** argv)
{
	const char* firmwarePath;
	const char* devicePath;
	uint8_t* firmware;
	uint8_t* requestBuffer;
	void* requestStorage;
	size_t firmwareSize;
	size_t requestSize;
	uint32_t copyFlags;
	int headerOnly;
	uint32_t selectedBlock;
	uint32_t byteLimit;
	uint32_t byteOffset;
	int error;
	int fd;
	ssize_t written;

	firmwarePath = argc > 1 ? argv[1] : TERRA_SST_FIRMWARE;
	devicePath = argc > 2 ? argv[2] : TERRA_SOUND_DEVICE;
	copyFlags = parse_copy_flags(argc > 3 ? argv[3] : NULL);
	selectedBlock = argc > 4 ? static_cast<uint32_t>(strtoul(argv[4], NULL, 0))
		: 0xffffffff;
	byteLimit = argc > 5 ? static_cast<uint32_t>(strtoul(argv[5], NULL, 0))
		: 0xffffffff;
	byteOffset = argc > 6 ? static_cast<uint32_t>(strtoul(argv[6], NULL, 0))
		: 0;
	if (copyFlags == 0) {
		fprintf(stderr, "copy mode must be iram, dram, ddr, iram+dram, "
			"all, validate-firmware, reset-only, map-only-iram, "
			"stage-iram, stage-dram, stage-ddr, safe-image, "
			"linux-copy, linux-reference-copy, linux-load, linux-ssp, "
			"copy-firmware, boot-firmware, configure-ssp, ssp-only, "
			"route-playback, route-only, alloc-stream, alloc-only, "
			"start-stream, start-only, or tone.\n");
		return 1;
	}

	headerOnly = mode_is_header_only(copyFlags);
	firmware = NULL;
	firmwareSize = 0;
	if (!headerOnly) {
		error = load_file(firmwarePath, &firmware, &firmwareSize);
		if (error != 0) {
			fprintf(stderr, "%s: %s\n", firmwarePath, strerror(error));
			return 1;
		}
	}

	requestSize = sizeof(terra_sst_copy_request) + firmwareSize;
	requestStorage = malloc(requestSize);
	if (requestStorage == NULL) {
		fprintf(stderr, "unable to allocate request buffer\n");
		free(firmware);
		return 1;
	}

	terra_sst_copy_request* request =
		static_cast<terra_sst_copy_request*>(requestStorage);
	requestBuffer = static_cast<uint8_t*>(requestStorage);
	request->magic = TERRA_SST_COPY_MAGIC;
	request->flags = copyFlags;
	request->firmwareSize = static_cast<uint32_t>(firmwareSize);
	request->selectedBlock = headerOnly ? 0xffffffff : selectedBlock;
	request->byteLimit = headerOnly ? 0xffffffff : byteLimit;
	request->byteOffset = headerOnly ? 0 : byteOffset;
	if (firmwareSize != 0) {
		memcpy(requestBuffer + sizeof(terra_sst_copy_request), firmware,
			firmwareSize);
	}

	fd = open(devicePath, O_WRONLY);
	if (fd < 0) {
		fprintf(stderr, "%s: %s\n", devicePath, strerror(errno));
		free(requestBuffer);
		free(firmware);
		return 1;
	}

#ifdef _WIN32
	if (requestSize > static_cast<size_t>(UINT_MAX)) {
		fprintf(stderr, "request buffer is too large for host write()\n");
		close(fd);
		free(requestBuffer);
		free(firmware);
		return 1;
	}
	written = write(fd, requestBuffer, static_cast<unsigned int>(requestSize));
#else
	written = write(fd, requestBuffer, requestSize);
#endif
	close(fd);
	free(requestBuffer);
	free(firmware);

	if (written < 0) {
		fprintf(stderr, "firmware write failed: %s\n", strerror(errno));
		return 1;
	}

	if (static_cast<size_t>(written) != requestSize) {
		fprintf(stderr, "short firmware write: %ld of %lu\n",
			static_cast<long>(written),
			static_cast<unsigned long>(requestSize));
		return 1;
	}

	printf("firmware copy request accepted: %lu firmware bytes, "
		"flags=0x%08x selected_block=%u byte_limit=%u byte_offset=%u\n",
		static_cast<unsigned long>(firmwareSize), copyFlags, selectedBlock,
		byteLimit, byteOffset);
	return 0;
}

/* end of terra_sst_firmware_copy.cpp */
