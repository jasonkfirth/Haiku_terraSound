/*
    Project: Haiku Terra Sound offline analysis
    File: string.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
#ifndef TERRA_STRICT_STUB_STRING_H
#define TERRA_STRICT_STUB_STRING_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
size_t strlen(const char* text);
int strcmp(const char* left, const char* right);
int memcmp(const void* left, const void* right, size_t size);
void* memcpy(void* to, const void* from, size_t size);
void* memset(void* to, int value, size_t size);
#ifdef __cplusplus
}
#endif
#endif


/* end of string.h */
