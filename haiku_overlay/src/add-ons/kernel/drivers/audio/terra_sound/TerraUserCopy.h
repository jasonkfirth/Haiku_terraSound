/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraUserCopy.h

    Purpose:

        Validate the user side of every Terra devfs and multi_audio copy.

    Responsibilities:

        * reject kernel, noncanonical, null, and overflowing user ranges
        * delegate fault handling to Haiku's user_memcpy()

    This file intentionally does NOT contain:

        * allocation, hardware access, or ioctl dispatch
        * validation of the caller-owned kernel side of a copy
*/

#ifndef TERRA_USER_COPY_H
#define TERRA_USER_COPY_H

#include <KernelExport.h>

/*
    This driver targets x86-64 Haiku. These bounds match USER_BASE/USER_TOP
    in headers/private/kernel/arch/x86/arch_kernel.h: a 1 MiB low hole and
    a 2 MiB gap below the noncanonical region. The generated architecture
    dependencies of kernel.h are unavailable in the standalone driver SDK.

    user_memcpy() validates range crossings and catches page faults, but
    permits kernel-to-kernel copies. Nested ioctl pointers therefore need
    an explicit user-range check before entering that API.
*/
static_assert(sizeof(addr_t) == 8, "Terra requires x86-64 user addresses");

static inline bool
terra_user_range_valid(const void* buffer, size_t size)
{
	const addr_t firstUser = 0x100000;
	const addr_t lastUser = 0x7fffffdfffffULL;
	const addr_t start = reinterpret_cast<addr_t>(buffer);
	if (start < firstUser || start > lastUser)
		return false;
	return size == 0 || size - 1 <= lastUser - start;
}


static inline status_t
terra_copy_from_user(void* destination, const void* source, size_t size)
{
	if (!terra_user_range_valid(source, size))
		return B_BAD_ADDRESS;
	return user_memcpy(destination, source, size);
}


static inline status_t
terra_copy_to_user(void* destination, const void* source, size_t size)
{
	if (!terra_user_range_valid(destination, size))
		return B_BAD_ADDRESS;
	return user_memcpy(destination, source, size);
}

#endif

/* end of TerraUserCopy.h */
