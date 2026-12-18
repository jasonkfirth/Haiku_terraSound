/*
    Project: Haiku Terra Sound tests
    File: sys/stat.h
    Purpose: Model the file metadata consumed by the firmware reader.
    Responsibilities: Expose size and regular-file classification.
    This file intentionally does NOT describe the native stat layout.
*/
#ifndef TERRA_TEST_STAT_H
#define TERRA_TEST_STAT_H
#include <stdint.h>
struct stat {
	uint32_t st_mode;
	int64_t st_size;
};
#define S_IFREG 0100000U
#define S_ISREG(mode) (((mode) & 0170000U) == S_IFREG)
#endif
/* end of stat.h */
