/*
    Project: Haiku Terra Sound offline analysis
    File: syntax_adapter.h
    Purpose: Supply declarations missing from the minimal host fixtures.
    Responsibilities: Adapt thread and formatting APIs for syntax checking.
    This file intentionally does NOT validate the native Haiku ABI.
*/
#include "terra_haiku_stubs_common.h"
#define B_DEVICE_OP_CODES_END 10000
#define B_LOW_PRIORITY 5
#define B_PRIxADDR B_PRIx64
#define B_PRId16 "d"
int32 atomic_get(int32*);
void atomic_set(int32*, int32);
thread_id spawn_kernel_thread(int32 (*)(void*), const char*, int32, void*);
status_t resume_thread(thread_id);
status_t kill_thread(thread_id);
status_t wait_for_thread(thread_id, status_t*);
#define B_PRIuSIZE "zu"
/* end of syntax_adapter.h */
