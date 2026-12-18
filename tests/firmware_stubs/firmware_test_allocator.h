/*
    Project: Haiku Terra Sound tests
    File: firmware_test_allocator.h
    Purpose: Inject allocation failures into the production file reader.
    Responsibilities: Redirect only the separately compiled reader object.
    This file intentionally does NOT replace allocation in the test harness.
*/
#ifndef TERRA_TEST_FIRMWARE_ALLOCATOR_H
#define TERRA_TEST_FIRMWARE_ALLOCATOR_H
#include <stdlib.h>
void* firmware_test_malloc(size_t size);
void firmware_test_free(void* pointer);
#ifdef TERRA_TEST_REDIRECT_ALLOCATOR
#define malloc firmware_test_malloc
#define free firmware_test_free
#endif
#endif
/* end of firmware_test_allocator.h */
