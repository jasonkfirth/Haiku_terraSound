/*
    Project: Haiku Terra Sound
    File: terra_startup_fixture.cpp
    Purpose: Exercise production PCM setup, ownership and teardown functions.
    Responsibilities: Model kernel services and inject failures while checking
        lock coverage, firmware retries, DMA lifetime and user-copy boundaries.
    This file intentionally does NOT model codec registers or DSP execution.
*/

#include "TerraFirmwareFile.h"
#include "TerraRt5650Codec.h"
#include "TerraSstRegisters.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition); \
		exit(1); \
	} \
} while (false)

using uint64 = uint64_t;
using sem_id = int32;
using thread_id = int32;
using team_id = int32;
struct device_node;
struct thread_info { team_id team; };

#define B_MULTI_BUFFER_PLAYBACK 1U
#define B_PAGE_SIZE 4096
#define DRIVER_NAME "terra_sound"
#define B_PRIx32 "x"
#define B_PRId32 "d"
#define B_PRIx64 "llx"
#include "terra_startup_definitions.inc"

/* Production state is confined to one operation semaphore in this fixture. */
static bool sSstOperationLockInitialized = true;
static sem_id sSstOperationSemaphore = 8;
static terra_sound_cookie* sPlaybackOwner;
static uint32 sSstRuntimeState;
static bool sStreamAllocated;
static bool sStreamRunning;
static bool sFirmwareAutoLoadAttempted;
static status_t sFirmwareAutoLoadStatus = B_NO_INIT;
static char sFirmwareAutoLoadPath[TERRA_FIRMWARE_PATH_CAPACITY];
static bool sSstSspConfigured;
static bool sSstPlaybackRouted;
static bool sSstPipelineAttempted;
static status_t sSstPipelineStatus = B_NO_INIT;
static terra_sst_pipeline_stage sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_NONE;
static bigtime_t sSstPipelineSetupDuration;
static status_t sLastShimResetStatus;
static uint64 sLastShimCsrBeforeReset;
static uint64 sLastShimCsrAsserted;
static uint64 sLastShimCsrReleased;
static terra_multi_buffer_setup_stage sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_NONE;
static status_t sLastMultiBufferSetupStatus = B_NO_INIT;
static team_id sStreamUserTeam = -1;
static void* sStreamUserBuffer;
static bool sMultiAudioBuffersConfigured;
static bool sPlaybackExchangePrimed;

static int sLockDepth;
static status_t sLockStatus;
static status_t sOwnerStatus;
static status_t sFileStatus;
static status_t sBootStatus;
static status_t sAreaStatus;
static status_t sStopStatus;
static status_t sDropStatus;
static status_t sFreeStatus;
static int sFileReads;
static int sBoots;
static int sAreaAllocations;
static int sAreaReleases;
static int sStops;
static int sCopies;
static int sCopyFailure;
static team_id sCurrentTeam = 42;
static bool sAllocationFailure;
static void* sAllocations[8];
static char sRing[TERRA_SST_TEST_PCM_BUFFER_SIZE];
static volatile uint64 sCsr;
static status_t sShimMapStatus;
static bool sResetReadbackFailure;

static status_t get_lpe_resource_mapping(uint32 offset, uint32 size, volatile uint8** result)
{
	CHECK(sLockDepth == 1 && offset == TERRA_SST_SHIM_OFFSET && size == TERRA_SST_SHIM_SIZE);
	*result = reinterpret_cast<volatile uint8*>(&sCsr);
	return sShimMapStatus;
}

static volatile uint64* sst_mmio64(volatile uint8* base, uint32 offset)
{
	CHECK(base == reinterpret_cast<volatile uint8*>(&sCsr) && offset == TERRA_SST_SHIM_CSR);
	return &sCsr;
}

extern "C" status_t snooze(bigtime_t duration)
{
	CHECK(sLockDepth == 1 && duration == 10);
	if (sResetReadbackFailure)
		sCsr &= ~TERRA_SST_CSR_RUNSTALL;
	return B_OK;
}

static void*
tracked_calloc(size_t count, size_t size)
{
	if (sAllocationFailure)
		return NULL;
	for (void*& allocation : sAllocations) {
		if (allocation == NULL) {
			allocation = calloc(count, size);
			CHECK(allocation != NULL);
			return allocation;
		}
	}
	CHECK(false);
	return NULL;
}

static void
tracked_free(void* pointer)
{
	if (pointer == NULL)
		return;
	for (void*& allocation : sAllocations) {
		if (pointer == allocation) {
			free(pointer);
			allocation = NULL;
			return;
		}
	}
	CHECK(false);
}

static status_t acquire_sem(sem_id semaphore)
{
	CHECK(semaphore == sSstOperationSemaphore && sLockDepth == 0);
	if (sLockStatus != B_OK)
		return sLockStatus;
	sLockDepth++;
	return B_OK;
}

static void release_sem(sem_id semaphore)
{
	CHECK(semaphore == sSstOperationSemaphore && sLockDepth == 1);
	sLockDepth--;
}

static uint32 status_to_report_word(status_t status) { return static_cast<uint32>(status); }
static void test_dprintf(const char*, ...) {}
static status_t confirm_codec_serialized(terra_sound_device*) { CHECK(sLockDepth == 1); return B_OK; }
static status_t validate_owned_lpe_resources(void*) { CHECK(sLockDepth == 1); return sOwnerStatus; }
static thread_id find_thread(const char*) { return 1; }
static status_t get_thread_info(thread_id, thread_info* info)
{
	CHECK(sLockDepth == 1);
	info->team = sCurrentTeam;
	return B_OK;
}

status_t
terra_read_sst_firmware(uint8** data, size_t* size, char* path, size_t capacity)
{
	CHECK(sLockDepth == 1 && capacity == TERRA_FIRMWARE_PATH_CAPACITY);
	sFileReads++;
	CHECK(snprintf(path, capacity, "/firmware/test") > 0);
	if (sFileStatus != B_OK)
		return sFileStatus;
	*data = static_cast<uint8*>(tracked_calloc(1, TERRA_SST_FIRMWARE_SIZE));
	*size = TERRA_SST_FIRMWARE_SIZE;
	return B_OK;
}

static status_t
copy_sst_firmware_image(const uint8* data, size_t size, uint32 flags,
	uint32 block, uint32 limit, uint32 offset)
{
	CHECK(sLockDepth == 1 && data != NULL && size == TERRA_SST_FIRMWARE_SIZE);
	CHECK(flags == TERRA_SST_COPY_FLAG_SAFE_LOAD && block == 0xffffffffU
		&& limit == 0xffffffffU && offset == 0);
	sBoots++;
	if (sBootStatus == B_OK)
		sSstRuntimeState = TERRA_SST_STATE_FIRMWARE_RUNNING;
	return sBootStatus;
}

static status_t prepare_stream_test_buffer(bool diagnostic)
{
	CHECK(sLockDepth == 1 && !diagnostic && sSstRuntimeState >= TERRA_SST_STATE_FIRMWARE_RUNNING);
	if (sAreaStatus != B_OK)
		return sAreaStatus;
	if (sStreamUserBuffer != NULL)
		return sStreamUserTeam == sCurrentTeam ? B_OK : B_BUSY;
	sAreaAllocations++;
	sStreamUserTeam = sCurrentTeam;
	sStreamUserBuffer = sRing;
	return B_OK;
}

static void release_stream_buffer()
{
	CHECK(sLockDepth == 1 && !sStreamAllocated && !sStreamRunning);
	if (sStreamUserBuffer != NULL)
		sAreaReleases++;
	sStreamUserBuffer = NULL;
	sStreamUserTeam = -1;
	sMultiAudioBuffersConfigured = false;
	sPlaybackExchangePrimed = false;
}

static status_t stop_codec_playback_serialized(terra_sound_device*)
{
	CHECK(sLockDepth == 1);
	sStops++;
	return sStopStatus;
}
static void teardown_sst_interrupt() { CHECK(sLockDepth == 1); }
static status_t post_sst_drop_stream_ipc()
{
	CHECK(sLockDepth == 1);
	if (sDropStatus == B_OK)
		sStreamRunning = false;
	return sDropStatus;
}
static status_t post_sst_free_stream_ipc()
{
	CHECK(sLockDepth == 1 && !sStreamRunning);
	if (sFreeStatus == B_OK)
		sStreamAllocated = false;
	return sFreeStatus;
}
static status_t post_sst_playback_unroute_ipcs() { CHECK(sLockDepth == 1); return B_OK; }
static status_t post_sst_hw_set_ssp_ipc(bool) { CHECK(sLockDepth == 1); return B_OK; }
static status_t post_sst_vb_idle_ipc() { CHECK(sLockDepth == 1); return B_OK; }

static status_t terra_copy_from_user(void* to, const void* from, size_t size)
{
	CHECK(sLockDepth == 1);
	if (++sCopies == sCopyFailure)
		return B_BAD_ADDRESS;
	memcpy(to, from, size);
	return B_OK;
}
static status_t terra_copy_to_user(void* to, const void* from, size_t size)
{
	return terra_copy_from_user(to, from, size);
}

/* Only services are substituted; function bodies below come from TerraSound.cpp. */
#define calloc tracked_calloc
#define free tracked_free
#define dprintf test_dprintf
#include "terra_startup_production.inc"
#undef dprintf
#undef free
#undef calloc

static void
reset_model()
{
	CHECK(sLockDepth == 0 && sPlaybackOwner == NULL && sStreamUserBuffer == NULL);
	for (void* allocation : sAllocations)
		CHECK(allocation == NULL);
	sLockStatus = B_OK;
	sOwnerStatus = B_OK;
	sFileStatus = B_OK;
	sBootStatus = B_OK;
	sAreaStatus = B_OK;
	sStopStatus = B_OK;
	sDropStatus = B_OK;
	sFreeStatus = B_OK;
	sFileReads = 0;
	sBoots = 0;
	sAreaAllocations = 0;
	sAreaReleases = 0;
	sStops = 0;
	sCopies = 0;
	sCopyFailure = -1;
	sCurrentTeam = 42;
	sAllocationFailure = false;
	sSstRuntimeState = TERRA_SST_STATE_EMPTY;
	sFirmwareAutoLoadAttempted = false;
	sFirmwareAutoLoadStatus = B_NO_INIT;
	sSstPipelineStatus = B_NO_INIT;
}

static terra_sound_cookie*
open_device(terra_sound_device* device)
{
	void* cookie = NULL;
	CHECK(terra_sound_open(device, NULL, 0, &cookie) == B_OK);
	CHECK(sLockDepth == 0 && cookie != NULL);
	return static_cast<terra_sound_cookie*>(cookie);
}

static void
close_device(terra_sound_cookie* cookie, status_t expected = B_OK)
{
	CHECK(terra_sound_close(cookie) == expected);
	CHECK(terra_sound_close(cookie) == B_BAD_VALUE);
	CHECK(terra_sound_free(cookie) == B_OK);
	CHECK(sLockDepth == 0);
}

static status_t
get_buffers(terra_sound_cookie* cookie)
{
	buffer_desc descriptors[4][2] = {};
	buffer_desc* rows[4] = {descriptors[0], descriptors[1], descriptors[2], descriptors[3]};
	multi_buffer_list list = {};
	list.request_playback_buffers = 4;
	list.request_playback_channels = 2;
	list.playback_buffers = rows;
	status_t status = terra_multi_get_buffers(cookie, &list);
	CHECK(sLockDepth == 0 && sLastMultiBufferSetupStatus == status);
	if (status == B_OK) {
		CHECK(list.return_playback_buffers == 4 && list.return_playback_channels == 2);
		CHECK(list.return_playback_buffer_size == 240 && list.return_record_buffers == 0);
		CHECK(sMultiAudioBuffersConfigured && sPlaybackOwner == cookie);
		for (size_t index = 0; index < 4; index++) {
			CHECK(descriptors[index][0].base == sRing + index * 960);
			CHECK(descriptors[index][1].base == sRing + index * 960 + 2);
			CHECK(descriptors[index][0].stride == 4 && descriptors[index][1].stride == 4);
		}
	}
	return status;
}

int
main()
{
	terra_sound_device device = {};
	reset_model();
	CHECK(acquire_sem(sSstOperationSemaphore) == B_OK);
	sSstRuntimeState = TERRA_SST_STATE_FIRMWARE_RUNNING;
	sShimMapStatus = B_NO_INIT;
	CHECK(reset_sst_dsp_for_firmware_copy() == B_NO_INIT);
	CHECK(sSstRuntimeState == TERRA_SST_STATE_FIRMWARE_RUNNING);
	sShimMapStatus = B_OK;
	sResetReadbackFailure = true;
	sStreamAllocated = true;
	sStreamRunning = true;
	CHECK(reset_sst_dsp_for_firmware_copy() == B_ERROR);
	CHECK(sSstRuntimeState == TERRA_SST_STATE_RESET && sStreamAllocated && sStreamRunning);
	sResetReadbackFailure = false;
	CHECK(reset_sst_dsp_for_firmware_copy() == B_OK);
	CHECK(!sStreamAllocated && !sStreamRunning);
	release_sem(sSstOperationSemaphore);
	reset_model();
	terra_sound_cookie* owner = open_device(&device);
	terra_sound_cookie* reader = open_device(&device);
	CHECK(owner != reader && device.openCount == 2 && sFileReads == 0);
	CHECK(terra_multi_get_buffers(owner, NULL) == B_BAD_ADDRESS && sFileReads == 0);
	CHECK(get_buffers(owner) == B_OK && sBoots == 1);
	terra_sound_cookie* otherReader = open_device(&device);
	close_device(otherReader);
	CHECK(sStops == 0 && sPlaybackOwner == owner);
	CHECK(get_buffers(owner) == B_OK && sBoots == 1 && sAreaAllocations == 1);
	CHECK(get_buffers(reader) == B_BUSY);
	sCurrentTeam++;
	CHECK(terra_multi_force_stop(owner) == B_NOT_ALLOWED && sStops == 0);
	sCurrentTeam--;
	CHECK(terra_multi_force_stop(reader) == B_NOT_ALLOWED && sStops == 0);
	sStreamAllocated = true;
	sStreamRunning = true;
	sSstPipelineStatus = B_OK;
	CHECK(get_buffers(owner) == B_BUSY);
	CHECK(terra_multi_force_stop(owner) == B_OK && sStops == 1);
	CHECK(!sStreamRunning && sStreamAllocated);
	close_device(owner);
	CHECK(device.openCount == 1 && sPlaybackOwner == NULL && sAreaReleases == 1);
	CHECK(!sStreamAllocated && !sStreamRunning);
	close_device(reader);
	CHECK(device.openCount == 0);
	/* A later failed manual reload must not reuse the old successful latch. */
	sSstRuntimeState = TERRA_SST_STATE_RESET;
	owner = open_device(&device);
	CHECK(get_buffers(owner) == B_NO_INIT && sBoots == 1);
	close_device(owner);

	for (int failure = 1; failure <= 7; failure++) {
		reset_model();
		owner = open_device(&device);
		sCopyFailure = failure;
		CHECK(get_buffers(owner) == B_BAD_ADDRESS);
		CHECK(!sMultiAudioBuffersConfigured);
		CHECK(sBoots == (failure <= 2 ? 0 : 1));
		close_device(owner);
		CHECK(sAreaReleases == sAreaAllocations);
	}
	for (int failure = 0; failure < 3; failure++) {
		reset_model();
		owner = open_device(&device);
		if (failure == 0)
			sFileStatus = B_ENTRY_NOT_FOUND;
		else if (failure == 1)
			sBootStatus = B_TIMED_OUT;
		else
			sOwnerStatus = B_NO_INIT;
		status_t expected = failure == 0 ? B_ENTRY_NOT_FOUND
			: failure == 1 ? B_TIMED_OUT : B_NO_INIT;
		CHECK(get_buffers(owner) == expected);
		CHECK(get_buffers(owner) == expected);
		CHECK(sAreaAllocations == 0 && sFileReads == (failure == 2 ? 0 : 1));
		CHECK(sBoots == (failure == 1 ? 1 : 0));
		/* A later resource attachment can retry. Manual safe-load can recover a latch. */
		sOwnerStatus = B_OK;
		if (failure != 2)
			sSstRuntimeState = TERRA_SST_STATE_FIRMWARE_RUNNING;
		CHECK(get_buffers(owner) == B_OK);
		close_device(owner);
	}
	for (int failure = 0; failure < 2; failure++) {
		reset_model();
		owner = open_device(&device);
		reader = open_device(&device);
		CHECK(get_buffers(owner) == B_OK);
		sStreamAllocated = true;
		sStreamRunning = true;
		if (failure == 0)
			sDropStatus = B_TIMED_OUT;
		else
			sFreeStatus = B_TIMED_OUT;
		close_device(owner, B_TIMED_OUT);
		CHECK(sPlaybackOwner == NULL && sStreamAllocated && sAreaReleases == 0);
		CHECK(get_buffers(reader) == B_BUSY);
		sDropStatus = B_OK;
		sFreeStatus = B_OK;
		close_device(reader);
		CHECK(sAreaReleases == 1);
	}
	reset_model();
	owner = open_device(&device);
	sAreaStatus = B_NO_MEMORY;
	CHECK(get_buffers(owner) == B_NO_MEMORY && sPlaybackOwner == NULL);
	CHECK(!sMultiAudioBuffersConfigured && sBoots == 1);
	sAreaStatus = B_OK;
	CHECK(get_buffers(owner) == B_OK && sBoots == 1);
	close_device(owner);
	reset_model();
	owner = open_device(&device);
	sLockStatus = B_TIMED_OUT;
	CHECK(terra_multi_get_buffers(owner, NULL) == B_TIMED_OUT);
	CHECK(sFileReads == 0 && sLockDepth == 0);
	sLockStatus = B_OK;
	close_device(owner);
	reset_model();
	sAllocationFailure = true;
	void* cookie = &device;
	CHECK(terra_sound_open(&device, NULL, 0, &cookie) == B_NO_MEMORY);
	CHECK(cookie == NULL && device.openCount == 0 && sLockDepth == 0);
	reset_model();
	printf("startup tests passed: firmware retries, 7 copy faults, per-open ownership, DMA teardown\n");
	return 0;
}

/* end of terra_startup_fixture.cpp */
