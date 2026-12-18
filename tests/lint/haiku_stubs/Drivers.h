/*
    Project: Haiku Terra Sound offline analysis
    File: Drivers.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
/*
    Project: Haiku Terra Sound strict host harness
    ------------------------------------------------

    File: Drivers.h

    Purpose:

        Provide the small Drivers.h surface required by hmulti_audio.h when
        syntax-checking the kernel driver on the Windows host.

    This file intentionally does NOT contain:

        - Haiku driver implementations
        - target ABI validation
*/

#ifndef TERRA_STRICT_STUB_DRIVERS_H
#define TERRA_STRICT_STUB_DRIVERS_H

#include "terra_haiku_stubs_common.h"

#define B_AUDIO_DRIVER_BASE 8000

#endif

/* end of Drivers.h */

/* end of Drivers.h */
