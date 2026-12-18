/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_user_copy_test.cpp

    Purpose:

        Exercise the user-buffer boundary without dereferencing test addresses.

    Responsibilities:

        * cover Haiku user limits, kernel addresses, and arithmetic overflow
        * prove rejected ranges never reach the fault-handling copy API
        * prove valid but unmapped ranges retain the copy API's error

    This file intentionally does NOT contain:

        * real kernel memory access or hardware operations
*/

#include "TerraUserCopy.h"

extern "C" int printf(const char* format, ...);

static unsigned sCopies;
static status_t sCopyStatus = B_OK;

extern "C" status_t
user_memcpy(void*, const void*, size_t)
{
	sCopies++;
	return sCopyStatus;
}


int
main()
{
	const struct {
		addr_t address;
		size_t size;
		bool valid;
	} cases[] = {
		{ 0, 1, false },
		{ 0, 0, false },
		{ 0xfffff, 1, false },
		{ 0x100000, 1, true },
		{ 0x100000, 0, true },
		{ 0x7fffffdfffffULL, 1, true },
		{ 0x7fffffdfffffULL, 2, false },
		{ 0x7fffffe00000ULL, 1, false },
		{ 0x800000000000ULL, 1, false },
		{ 0xffffff0000000000ULL, 64, false },
		{ 0xfffffffffffffff0ULL, 64, false },
		{ 0x100000, static_cast<size_t>(-1), false }
	};
	unsigned failures = 0;
	for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); index++) {
		void* user = reinterpret_cast<void*>(cases[index].address);
		unsigned before = sCopies;
		const status_t expected = cases[index].valid ? B_OK : B_BAD_ADDRESS;
		char kernelBuffer[1];
		if (terra_copy_from_user(kernelBuffer, user, cases[index].size) != expected
				|| terra_copy_to_user(user, kernelBuffer, cases[index].size) != expected
				|| sCopies != before + (cases[index].valid ? 2U : 0U)) {
			printf("FAIL: user range case %lu\n", static_cast<unsigned long>(index));
			failures++;
		}
	}
	sCopyStatus = B_BAD_ADDRESS;
	char buffer[1];
	void* unmapped = reinterpret_cast<void*>(static_cast<addr_t>(0x100000));
	if (terra_copy_from_user(buffer, unmapped, 1) != B_BAD_ADDRESS
			|| terra_copy_to_user(unmapped, buffer, 1) != B_BAD_ADDRESS) {
		failures++;
	}
	if (failures != 0)
		return 1;
	printf("all Terra user-copy boundary checks passed\n");
	return 0;
}

/* end of terra_user_copy_test.cpp */
