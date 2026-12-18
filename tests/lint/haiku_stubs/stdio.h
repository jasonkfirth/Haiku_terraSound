/*
    Project: Haiku Terra Sound offline analysis
    File: stdio.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
#ifndef TERRA_STRICT_STUB_STDIO_H
#define TERRA_STRICT_STUB_STDIO_H
#include <stddef.h>
int snprintf(char* buffer, size_t size, const char* format, ...)
	__attribute__((format(TERRA_LINT_PRINTF_FORMAT, 3, 4)));
int dprintf(const char* format, ...)
	__attribute__((format(TERRA_LINT_PRINTF_FORMAT, 1, 2)));
#endif

/* end of stdio.h */
