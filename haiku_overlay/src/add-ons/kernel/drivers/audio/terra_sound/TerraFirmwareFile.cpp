/*
    Project: Haiku Terra Sound
    File: TerraFirmwareFile.cpp
    Purpose: Read the installed Terra SST firmware before PCM startup.
    Responsibilities: Search Haiku's firmware directories, reject unexpected
        files, handle short reads and release all resources on failure.
    This file intentionally does NOT reset the DSP, parse firmware or run IPC.
*/

#include "TerraFirmwareFile.h"

#include <FindDirectory.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <syscalls.h>


static status_t
read_firmware_descriptor(int descriptor, uint8** data, size_t* size)
{
	struct stat info;
	status_t status = _kern_read_stat(descriptor, NULL, false, &info, sizeof(info));
	if (status != B_OK)
		return status;
	if (!S_ISREG(info.st_mode) || info.st_size != TERRA_SST_FIRMWARE_SIZE)
		return B_BAD_DATA;

	uint8* buffer = static_cast<uint8*>(malloc(TERRA_SST_FIRMWARE_SIZE));
	if (buffer == NULL)
		return B_NO_MEMORY;

	/*
	    Kernel file calls return Haiku status values directly, without errno.
	    A positive short read is valid; EOF before the declared size is not.
	    Explicit offsets also avoid depending on a shared descriptor position.
	*/
	size_t offset = 0;
	while (offset < TERRA_SST_FIRMWARE_SIZE) {
		size_t remaining = TERRA_SST_FIRMWARE_SIZE - offset;
		ssize_t count = _kern_read(descriptor, static_cast<off_t>(offset),
			buffer + offset, remaining);
		if (count <= 0 || static_cast<size_t>(count) > remaining) {
			status = count < 0 ? static_cast<status_t>(count) : B_BAD_DATA;
			free(buffer);
			return status;
		}
		offset += static_cast<size_t>(count);
	}

	/* A file that grew after stat must not be accepted as a truncated image. */
	uint8 extra;
	ssize_t count = _kern_read(descriptor, TERRA_SST_FIRMWARE_SIZE, &extra, 1);
	if (count != 0) {
		free(buffer);
		return count < 0 ? static_cast<status_t>(count) : B_BAD_DATA;
	}

	*data = buffer;
	*size = TERRA_SST_FIRMWARE_SIZE;
	return B_OK;
}


status_t
terra_read_sst_firmware(uint8** data, size_t* size, char* path, size_t pathCapacity)
{
	if (data != NULL)
		*data = NULL;
	if (size != NULL)
		*size = 0;
	if (data == NULL || size == NULL || path == NULL || pathCapacity == 0
			|| pathCapacity > TERRA_FIRMWARE_PATH_CAPACITY) {
		return B_BAD_VALUE;
	}
	path[0] = '\0';

	/*
	    Match Haiku's firmware search order for packaged/system installations.
	    The last location preserves the existing Terra helper's user installation.
	    Only a missing file falls through; a damaged override is reported as such.
	*/
	static const directory_which kDirectories[] = {
		B_SYSTEM_NONPACKAGED_DATA_DIRECTORY,
		B_SYSTEM_DATA_DIRECTORY,
		B_USER_NONPACKAGED_DATA_DIRECTORY
	};
	for (size_t index = 0; index < sizeof(kDirectories) / sizeof(kDirectories[0]); index++) {
		status_t status = find_directory(kDirectories[index], -1, false, path,
			static_cast<int32>(pathCapacity));
		if (status == B_ENTRY_NOT_FOUND)
			continue;
		if (status != B_OK)
			return status;
		static const char kSuffix[] = "/firmware/intel/fw_sst_22a8.bin";
		size_t length = strlen(path);
		if (length >= pathCapacity || sizeof(kSuffix) > pathCapacity - length)
			return B_BUFFER_OVERFLOW;
		memcpy(path + length, kSuffix, sizeof(kSuffix));

		int descriptor = _kern_open(-1, path, O_RDONLY, 0);
		if (descriptor == B_ENTRY_NOT_FOUND)
			continue;
		if (descriptor < B_OK)
			return descriptor;

		status = read_firmware_descriptor(descriptor, data, size);
		status_t closeStatus = _kern_close(descriptor);
		if (status == B_OK && closeStatus != B_OK) {
			free(*data);
			*data = NULL;
			*size = 0;
			status = closeStatus;
		}
		return status;
	}

	return B_ENTRY_NOT_FOUND;
}

/* end of TerraFirmwareFile.cpp */
