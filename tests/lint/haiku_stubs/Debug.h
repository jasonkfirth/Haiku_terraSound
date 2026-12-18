/*
    Project: Haiku Terra Sound offline analysis
    File: Debug.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
/*
    Project: Haiku Terra Sound strict host harness
    ------------------------------------------------

    File: Debug.h

    Purpose:

        Supply the assertion macro expected by Haiku's multi_audio header
        during host-only syntax checks.

    This file intentionally does NOT contain:

        - kernel debugger integration
        - target runtime assertions
*/

#ifndef TERRA_STRICT_STUB_DEBUG_H
#define TERRA_STRICT_STUB_DEBUG_H

#define ASSERT(expression) ((void)sizeof(expression))

#endif

/* end of Debug.h */

/* end of Debug.h */
