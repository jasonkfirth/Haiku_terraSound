/*
    Project: Haiku Terra Sound offline analysis
    File: stdlib.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
#ifndef TERRA_STRICT_STUB_STDLIB_H
#define TERRA_STRICT_STUB_STDLIB_H
#include <stddef.h>
void* malloc(size_t size);
void* calloc(size_t count, size_t size);
void free(void* pointer);
#endif

/* end of stdlib.h */
