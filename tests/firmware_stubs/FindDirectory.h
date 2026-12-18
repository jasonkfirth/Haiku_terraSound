/*
    Project: Haiku Terra Sound tests
    File: FindDirectory.h
    Purpose: Model firmware search locations for offline tests.
    Responsibilities: Declare test directory IDs and the lookup callback.
    This file intentionally does NOT describe Haiku's native ABI.
*/
#ifndef TERRA_TEST_FIND_DIRECTORY_H
#define TERRA_TEST_FIND_DIRECTORY_H
#include <KernelExport.h>
enum directory_which {
	B_SYSTEM_NONPACKAGED_DATA_DIRECTORY,
	B_SYSTEM_DATA_DIRECTORY,
	B_USER_NONPACKAGED_DATA_DIRECTORY
};
status_t find_directory(directory_which directory, int32 volume, bool create,
	char* path, int32 capacity);
#endif
/* end of FindDirectory.h */
