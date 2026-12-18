/*
    Project: Haiku Terra Sound
    File: KernelExport.h

    Purpose: Supply the types used by the offline codec and user-copy tests.
    Responsibilities: Declare test-provided sleep and copy functions.
    This file intentionally does NOT describe the Haiku kernel ABI or MMIO.
*/

#ifndef TERRA_TEST_KERNEL_EXPORT_H
#define TERRA_TEST_KERNEL_EXPORT_H

#include <stddef.h>
#include <stdint.h>

using uint8 = uint8_t;
using uint16 = uint16_t;
using uint32 = uint32_t;
using int32 = int32_t;
using addr_t = uintptr_t;
using status_t = int32_t;
using bigtime_t = int64_t;

/* Test-only error values. Native tests use Haiku's installed headers. */
enum {
	B_OK = 0, B_ERROR = -1, B_BAD_VALUE = -2, B_NO_INIT = -3,
	B_NOT_ALLOWED = -4, B_DEVICE_NOT_FOUND = -5, B_BAD_DATA = -6,
	B_BUSY = -7, B_BAD_ADDRESS = -8, B_TIMED_OUT = -9,
	B_NO_MEMORY = -10, B_ENTRY_NOT_FOUND = -11, B_BUFFER_OVERFLOW = -12
};

extern "C" status_t snooze(bigtime_t microseconds);
extern "C" status_t user_memcpy(void* destination, const void* source, size_t size);

#endif

/* end of KernelExport.h */
