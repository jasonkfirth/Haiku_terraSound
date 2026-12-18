/*
    Project: Haiku Terra Sound
    File: terra_firmware_file_test.cpp
    Purpose: Exercise the production firmware reader without a running kernel.
    Responsibilities: Check search precedence, short reads, error propagation
        and resource cleanup, including failures at every read boundary.
    This file intentionally does NOT emulate the DSP or validate native ABI.
*/

#include "TerraFirmwareFile.h"
#include <FindDirectory.h>
#include <fcntl.h>
#include <syscalls.h>
#include "firmware_test_allocator.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
		exit(1); \
	} \
} while (false)

/* Each case starts with no open file and no live allocation. */
static status_t sDirectoryStatus[3];
static status_t sOpenStatus[3];
static status_t sStatStatus;
static status_t sCloseStatus;
static int64_t sFileSize;
static uint32 sMode;
static bool sFailAllocation;
static bool sTrailingByte;
static size_t sChunkSize;
static int sReadFailure;
static ssize_t sReadFailureStatus;
static int sDirectories;
static int sOpens;
static int sReads;
static int sCloses;
static bool sDescriptorOpen;
static void* sAllocation;

static void
reset_file_model()
{
	CHECK(!sDescriptorOpen && sAllocation == NULL);
	for (size_t index = 0; index < 3; index++) {
		sDirectoryStatus[index] = B_OK;
		sOpenStatus[index] = B_ENTRY_NOT_FOUND;
	}
	sOpenStatus[0] = 17;
	sStatStatus = B_OK;
	sCloseStatus = B_OK;
	sFileSize = TERRA_SST_FIRMWARE_SIZE;
	sMode = S_IFREG;
	sFailAllocation = false;
	sTrailingByte = false;
	sChunkSize = 4093; // Deliberately not a divisor of the image size.
	sReadFailure = -1;
	sReadFailureStatus = B_ERROR;
	sDirectories = 0;
	sOpens = 0;
	sReads = 0;
	sCloses = 0;
}


void*
firmware_test_malloc(size_t size)
{
	CHECK(sAllocation == NULL && size == TERRA_SST_FIRMWARE_SIZE);
	if (sFailAllocation)
		return NULL;
	sAllocation = malloc(size);
	CHECK(sAllocation != NULL);
	return sAllocation;
}


void
firmware_test_free(void* pointer)
{
	CHECK(pointer == sAllocation);
	free(pointer);
	sAllocation = NULL;
}


status_t
find_directory(directory_which directory, int32 volume, bool create,
	char* path, int32 capacity)
{
	CHECK(volume == -1 && !create && capacity > 0);
	CHECK(static_cast<int>(directory) == sDirectories);
	sDirectories++;
	status_t status = sDirectoryStatus[directory];
	if (status != B_OK)
		return status;
	int length = snprintf(path, static_cast<size_t>(capacity), "/data%d",
		static_cast<int>(directory));
	return length >= capacity ? B_BUFFER_OVERFLOW : B_OK;
}


int
_kern_open(int directory, const char* path, int mode, int permissions)
{
	CHECK(!sDescriptorOpen && directory == -1 && mode == O_RDONLY && permissions == 0);
	char expected[80];
	CHECK(snprintf(expected, sizeof(expected), "/data%d/firmware/intel/fw_sst_22a8.bin",
		sDirectories - 1) > 0);
	CHECK(strcmp(path, expected) == 0);
	sOpens++;
	int result = sOpenStatus[sDirectories - 1];
	sDescriptorOpen = result >= 0;
	return result;
}


status_t
_kern_read_stat(int descriptor, const char* path, bool traverse,
	struct stat* info, size_t size)
{
	CHECK(sDescriptorOpen && descriptor == 17 && path == NULL && !traverse);
	CHECK(size == sizeof(*info));
	info->st_mode = sMode;
	info->st_size = sFileSize;
	return sStatStatus;
}


ssize_t
_kern_read(int descriptor, int64_t offset, void* buffer, size_t size)
{
	CHECK(sDescriptorOpen && descriptor == 17 && offset >= 0);
	CHECK(offset <= TERRA_SST_FIRMWARE_SIZE);
	if (sReads++ == sReadFailure)
		return sReadFailureStatus;
	if (offset == TERRA_SST_FIRMWARE_SIZE) {
		CHECK(size == 1);
		return sTrailingByte ? 1 : 0;
	}
	CHECK(size == TERRA_SST_FIRMWARE_SIZE - static_cast<size_t>(offset));
	size_t count = size < sChunkSize ? size : sChunkSize;
	uint8* bytes = static_cast<uint8*>(buffer);
	for (size_t index = 0; index < count; index++)
		bytes[index] = static_cast<uint8>((static_cast<size_t>(offset) + index) % 251);
	return static_cast<ssize_t>(count);
}


status_t
_kern_close(int descriptor)
{
	CHECK(sDescriptorOpen && descriptor == 17);
	sCloses++;
	sDescriptorOpen = false;
	return sCloseStatus;
}


static void
read_and_check(status_t expectedStatus)
{
	uint8 sentinel = 0;
	uint8* data = &sentinel;
	size_t size = 123;
	char path[TERRA_FIRMWARE_PATH_CAPACITY];
	CHECK(terra_read_sst_firmware(&data, &size, path, sizeof(path)) == expectedStatus);
	CHECK(!sDescriptorOpen && sCloses <= 1);
	if (expectedStatus == B_OK) {
		CHECK(data == sAllocation && size == TERRA_SST_FIRMWARE_SIZE);
		for (size_t index = 0; index < size; index++)
			CHECK(data[index] == static_cast<uint8>(index % 251));
		firmware_test_free(data);
	} else {
		CHECK(data == NULL && size == 0 && sAllocation == NULL);
	}
}


int
main()
{
	reset_file_model();
	read_and_check(B_OK);
	CHECK(sDirectories == 1 && sCloses == 1);
	int successfulReads = sReads;
	for (int selected = 1; selected < 3; selected++) {
		reset_file_model();
		sOpenStatus[0] = B_ENTRY_NOT_FOUND;
		sOpenStatus[selected] = 17;
		read_and_check(B_OK);
		CHECK(sOpens == selected + 1);
	}
	reset_file_model();
	sOpenStatus[0] = B_ENTRY_NOT_FOUND;
	read_and_check(B_ENTRY_NOT_FOUND);
	CHECK(sOpens == 3 && sCloses == 0);
	reset_file_model();
	sDirectoryStatus[0] = B_ENTRY_NOT_FOUND;
	sOpenStatus[1] = 17;
	read_and_check(B_OK);
	CHECK(sOpens == 1 && sDirectories == 2);
	reset_file_model();
	sDirectoryStatus[0] = B_ERROR;
	read_and_check(B_ERROR);
	CHECK(sOpens == 0 && sDirectories == 1);
	reset_file_model();
	sOpenStatus[0] = B_NOT_ALLOWED;
	read_and_check(B_NOT_ALLOWED);
	CHECK(sOpens == 1 && sCloses == 0);
	reset_file_model();
	sStatStatus = B_ERROR;
	sCloseStatus = B_BUSY;
	read_and_check(B_ERROR); // Preserve the first failure, including across close.
	CHECK(sReads == 0 && sCloses == 1);
	for (int delta = -1; delta <= 1; delta += 2) {
		reset_file_model();
		sFileSize += delta;
		read_and_check(B_BAD_DATA);
		CHECK(sDirectories == 1 && sReads == 0 && sCloses == 1);
	}
	reset_file_model();
	sMode = 0;
	read_and_check(B_BAD_DATA);
	reset_file_model();
	sFailAllocation = true;
	read_and_check(B_NO_MEMORY);
	CHECK(sReads == 0 && sCloses == 1);
	reset_file_model();
	sTrailingByte = true;
	read_and_check(B_BAD_DATA);
	reset_file_model();
	sCloseStatus = B_ERROR;
	read_and_check(B_ERROR);
	for (int index = 0; index < successfulReads; index++) {
		reset_file_model();
		sReadFailure = index;
		read_and_check(B_ERROR);
		CHECK(sCloses == 1);
		if (index + 1 < successfulReads) {
			reset_file_model();
			sReadFailure = index;
			sReadFailureStatus = 0;
			read_and_check(B_BAD_DATA);
			CHECK(sCloses == 1);
		}
	}
	reset_file_model();
	sChunkSize = TERRA_SST_FIRMWARE_SIZE;
	read_and_check(B_OK);
	CHECK(sReads == 2);
	reset_file_model();
	uint8* data = NULL;
	size_t size = 1;
	char path[8];
	CHECK(terra_read_sst_firmware(&data, &size, path, sizeof(path)) == B_BUFFER_OVERFLOW);
	CHECK(data == NULL && size == 0 && sOpens == 0);
	CHECK(terra_read_sst_firmware(NULL, &size, path, sizeof(path)) == B_BAD_VALUE);
	CHECK(terra_read_sst_firmware(&data, NULL, path, sizeof(path)) == B_BAD_VALUE);
	CHECK(terra_read_sst_firmware(&data, &size, NULL, sizeof(path)) == B_BAD_VALUE);
	CHECK(terra_read_sst_firmware(&data, &size, path, 0) == B_BAD_VALUE);
	CHECK(terra_read_sst_firmware(&data, &size, path,
		TERRA_FIRMWARE_PATH_CAPACITY + 1) == B_BAD_VALUE);
	printf("firmware file tests passed: %d read/EOF fault boundaries, search and cleanup\n",
		successfulReads * 2 - 1);
	return 0;
}

/* end of terra_firmware_file_test.cpp */
