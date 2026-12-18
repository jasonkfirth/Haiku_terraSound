/*
    Project: Haiku Terra Sound offline analysis
    File: lock.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
/*
    Project: Haiku Terra Sound strict compile stubs
    ------------------------------------------------

    File: lock.h

    Purpose:

        Provide the small part of Haiku's kernel mutex interface needed by
        the host-side syntax check.

    Responsibilities:

        - declare the mutex type used by TerraSound.cpp
        - declare the mutex lifecycle and locking functions

    This file intentionally does NOT contain:

        - a host-side mutex implementation
        - Haiku kernel synchronization behavior
*/


#ifndef TERRA_STRICT_LOCK_H
#define TERRA_STRICT_LOCK_H

#include "terra_haiku_stubs_common.h"

struct mutex {
	int32 state;
};

extern "C" void mutex_init(mutex* lock, const char* name);
extern "C" void mutex_destroy(mutex* lock);
extern "C" status_t mutex_lock(mutex* lock);
extern "C" void mutex_unlock(mutex* lock);

#endif

/* end of lock.h */

/* end of lock.h */
