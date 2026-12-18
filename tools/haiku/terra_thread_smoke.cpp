/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_thread_smoke.cpp

    Purpose:

        Verify that a small Haiku process can create and join an ordinary
        user thread before the Media Kit playback path is exercised.

    Responsibilities:

        - inspect the attributes produced by the installed libroot
        - call the thread-creation syscall with an explicitly defaulted stack
        - test spawn_thread() before BApplication construction
        - repeat the test after BApplication construction
        - print the exact Haiku status returned by each lifecycle operation

    This file intentionally does NOT contain:

        - Media Kit node construction
        - sound-driver access
        - Intel SST firmware or codec operations
*/


#include <Application.h>
#include <image.h>
#include <OS.h>
#include <SupportDefs.h>

#include <stddef.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>


/* ------------------------------------------------------------------------- */
/* Private ABI diagnostic                                                    */
/* ------------------------------------------------------------------------- */

/*
    hrev59869 thread-creation ABI

    Haiku commit 29fcc40483 deliberately moved priority below pthread to
    remove padding.  A kernel and libroot that disagree about this layout
    cannot create ordinary user threads.  This local definition lets the
    diagnostic print the exact values libroot sends without modifying either
    the installed system library or the kernel.
*/
struct thread_creation_attributes {
	status_t	(*entry)(void*, void*);
	const char*	name;
	void*		args1;
	void*		args2;
	void*		stack_address;
	size_t		stack_size;
	size_t		guard_size;
	pthread_t	pthread;
	int32		priority;
	uint32		flags;
};


extern "C" status_t __pthread_init_creation_attributes(
	const pthread_attr_t* pthreadAttributes, pthread_t thread,
	status_t (*entryFunction)(void*, void*), void* argument1,
	void* argument2, const char* name,
	struct thread_creation_attributes* attributes);

extern "C" thread_id _kern_spawn_thread(
	struct thread_creation_attributes* attributes);


static status_t
terra_kernel_entry(void*, void*)
{
	return B_OK;
}


static void
report_libroot_image()
{
	image_info imageInfo;
	int32 cookie = 0;

	while (get_next_image_info(B_CURRENT_TEAM, &cookie, &imageInfo) == B_OK) {
		if (strstr(imageInfo.name, "libroot") == NULL)
			continue;

		printf("libroot image=%s id=%" B_PRId32 " text=%p data=%p\n",
			imageInfo.name, imageInfo.id, imageInfo.text, imageInfo.data);
	}

	const uint8* functionBytes = reinterpret_cast<const uint8*>(
		&__pthread_init_creation_attributes);
	printf("libroot init bytes=");
	for (size_t index = 0; index < 24; index++)
		printf("%02x", functionBytes[index]);
	printf("\n");
}


static status_t
inspect_creation_attributes()
{
	thread_creation_attributes attributes = {};
	status_t status = __pthread_init_creation_attributes(NULL, NULL,
		terra_kernel_entry, NULL, NULL, "terra direct thread", &attributes);

	printf("creation ABI size=%zu priority_offset=%zu flags_offset=%zu\n",
		sizeof(attributes), offsetof(thread_creation_attributes, priority),
		offsetof(thread_creation_attributes, flags));
	printf("creation init=0x%08" B_PRIx32
		" stack=%p size=%zu guard=%zu priority=%" B_PRId32
		" pthread=%p flags=0x%08" B_PRIx32 "\n",
		static_cast<uint32>(status), attributes.stack_address,
		attributes.stack_size, attributes.guard_size, attributes.priority,
		static_cast<void*>(attributes.pthread), attributes.flags);
	if (status != B_OK)
		return status;

	/*
	    A zero stack size asks the kernel to use its own default.  This avoids
	    both explicit-stack handling and any disagreement about the numeric
	    default while retaining the hrev59869 field layout.
	*/
	attributes.stack_address = NULL;
	attributes.stack_size = 0;
	attributes.guard_size = 0;

	thread_id thread = _kern_spawn_thread(&attributes);
	printf("creation direct_default_spawn=0x%08" B_PRIx32 "\n",
		static_cast<uint32>(thread));
	if (thread < B_OK)
		return thread;

	status = kill_thread(thread);
	printf("creation direct_default_kill=0x%08" B_PRIx32 "\n",
		static_cast<uint32>(status));
	return status;
}


/* ------------------------------------------------------------------------- */
/* Public thread API smoke test                                              */
/* ------------------------------------------------------------------------- */

static int32
terra_thread_entry(void* cookie)
{
	bool* entered = static_cast<bool*>(cookie);

	if (entered != NULL)
		*entered = true;
	return B_OK;
}


static status_t
run_thread_test(const char* label)
{
	bool entered = false;
	status_t exitStatus = B_ERROR;
	thread_id thread;
	status_t status;

	thread = spawn_thread(terra_thread_entry, label, B_URGENT_PRIORITY,
		&entered);
	printf("%s spawn=0x%08" B_PRIx32 "\n", label,
		static_cast<uint32>(thread));
	if (thread < B_OK)
		return thread;

	status = resume_thread(thread);
	printf("%s resume=0x%08" B_PRIx32 "\n", label,
		static_cast<uint32>(status));
	if (status != B_OK)
		return status;

	status = wait_for_thread(thread, &exitStatus);
	printf("%s wait=0x%08" B_PRIx32 " exit=0x%08" B_PRIx32
		" entered=%s\n", label, static_cast<uint32>(status),
		static_cast<uint32>(exitStatus), entered ? "yes" : "no");
	if (status != B_OK)
		return status;
	if (exitStatus != B_OK || !entered)
		return B_ERROR;

	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main()
{
	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	report_libroot_image();

	status_t status = inspect_creation_attributes();
	if (status != B_OK)
		return 1;

	status = run_thread_test("terra thread before app");
	if (status != B_OK)
		return 1;

	BApplication application("application/x-vnd.Terra-thread-smoke");

	status = run_thread_test("terra thread after app");
	if (status != B_OK)
		return 1;

	printf("TERRA_THREAD_SMOKE_COMPLETE\n");
	return 0;
}

/* end of terra_thread_smoke.cpp */
