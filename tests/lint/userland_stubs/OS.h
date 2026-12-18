/*
    Project: Haiku Terra Sound offline analysis
    File: OS.h
    Purpose: Declare the delay API used by standalone codec probes.
    Responsibilities: Supply its status and microsecond types to host compilers.
    This file intentionally does NOT emulate delays or the native Haiku ABI.
*/
#ifndef TERRA_LINT_USERLAND_OS_H
#define TERRA_LINT_USERLAND_OS_H
#include <stdint.h>
using status_t = int32_t;
using bigtime_t = int64_t;
static const status_t B_OK = 0;
status_t snooze(bigtime_t delay);
#endif
/* end of OS.h */
