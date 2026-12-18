/*
    Project: Haiku Terra Sound tests
    File: syscalls.h
    Purpose: Declare file operations supplied by the firmware test model.
    Responsibilities: Keep offsets and counts wide in offline tests.
    This file intentionally does NOT validate Haiku's syscall ABI.
*/
#ifndef TERRA_TEST_SYSCALLS_H
#define TERRA_TEST_SYSCALLS_H
#include <KernelExport.h>
#include <sys/stat.h>
using ssize_t = intptr_t;
#if defined(__MINGW32__) && !defined(TERRA_STRICT_HAIKU_STUBS_COMMON_H)
#include <sys/types.h>
#else
using off_t = int64_t;
#endif
int _kern_open(int directory, const char* path, int mode, int permissions);
status_t _kern_read_stat(int descriptor, const char* path, bool traverse,
	struct stat* info, size_t size);
ssize_t _kern_read(int descriptor, int64_t offset, void* buffer, size_t size);
status_t _kern_close(int descriptor);
#endif
/* end of syscalls.h */
