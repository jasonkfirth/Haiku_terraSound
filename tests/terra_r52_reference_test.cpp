/*
    Project: Haiku Terra Sound
    File: terra_r52_reference_test.cpp
    Purpose: Compare SST command encoding against independently compiled R52 C.
    Responsibilities: Check payloads, message/task routing, PLL and DAC ASRC dependencies.
    This file intentionally does NOT exercise firmware IPC or analog sequencing.
*/

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "TerraSstRegisters.h"

using uint8 = uint8_t;
using uint16 = uint16_t;
using uint32 = uint32_t;
using int16 = int16_t;
using status_t = int32_t;
static const status_t B_BAD_VALUE = -1;
static unsigned char sPayload[128];
static size_t sLength;
static unsigned sMessage, sTask;
static uint32 sLastStreamBufferAddress;
static uint32 sLastStreamBufferSize = 3840;
static uint32 sLastStreamFragmentSize = 960;
static uint32 sLastStreamTimestampAddress = 0xff34084c;
#define TERRA_SST_CODEC_PARAM_BYTES 24

extern "C" int r52_command(int, int, void*, size_t, unsigned*, unsigned*);
extern "C" int r52_pll(int*);
extern "C" unsigned r52_required_dac_asrc(unsigned, unsigned);
extern "C" int r52_alloc(unsigned, unsigned, void*, size_t);

static status_t
post_sst_blocking_command(uint32 message, uint32 task, uint32 command,
	const void* payload, size_t length)
{
	if (length > sizeof(sPayload))
		return B_BAD_VALUE;
	std::memcpy(sPayload, payload, length);
	sLength = length;
	sMessage = message;
	sTask = task;
	return 0;
}

/* Unmodified production structures and constructors, extracted by the runner. */
#include "terra_wire_core.h"

static void
require(bool condition, const char* message)
{
	if (!condition) {
		std::printf("FAIL: %s\n", message);
		std::exit(1);
	}
}

int
main()
{
	/* Verify every 16-bit value in each wire field, including its high byte.
	   Poisoning the storage catches bytes omitted by the serializer. */
	for (uint32 value = 0; value <= UINT16_MAX; value++) {
		terra_sst_ipc_dsp_header header;
		std::memset(&header, 0xa5, sizeof(header));
		const uint16 length = static_cast<uint16>(UINT16_MAX - value);
		fill_sst_dsp_header(&header, static_cast<uint16>(value),
			static_cast<uint8>(value & 0xff), length);
		const uint8* bytes = reinterpret_cast<const uint8*>(&header);
		require(sizeof(header) == 8 && bytes[0] == 0xff
			&& bytes[1] == value % 256 && bytes[2] == 0 && bytes[3] == 0
			&& bytes[4] + 256U * bytes[5] == value
			&& bytes[6] + 256U * bytes[7] == length,
			"DSP header is incomplete or not in little-endian wire order");
	}
	fill_sst_dsp_header(NULL, 0, 0, 0);
	std::puts("DSP header: all 65536 command and length values passed");

	const uint16 paths[] = {TERRA_SST_PATH_INDEX_CODEC_OUT0,
		TERRA_SST_PATH_INDEX_PCM0_IN, TERRA_SST_PATH_INDEX_MEDIA1_IN};
	const uint32 tasks[] = {TERRA_SST_TASK_ID_SBA, TERRA_SST_TASK_ID_SBA,
		TERRA_SST_TASK_ID_MMX};
	for (int kind = 0; kind < 5; kind++) {
		const int counts[] = {2, 1, 3, 4, 4};
		const int count = counts[kind];
		for (int argument = 0; argument < count; argument++) {
			unsigned char reference[128] = {};
			unsigned message = 0, task = 0;
			int length = r52_command(kind, argument, reference,
				sizeof(reference), &message, &task);
			require(length > 0, "R52 constructor failed");
			if (kind == 0) {
				terra_sst_sba_hw_set_ssp command;
				fill_sst_ssp_command(&command, argument != 0);
				post_sst_blocking_command(TERRA_SST_IPC_CMD,
					TERRA_SST_TASK_ID_SBA, TERRA_SST_SBA_HW_SET_SSP,
					&command, sizeof(command));
			} else if (kind == 1) {
				require(post_sst_ssp_slot_map_ipc() == 0, "slot map failed");
			} else if (kind == 2) {
				require(post_sst_gain_ipc(tasks[argument], paths[argument]) == 0,
					"gain constructor failed");
			} else {
				const bool enable = (argument & 1) != 0;
				const bool codecSide = argument >= 2;
				const uint32 pathTask = codecSide ? TERRA_SST_TASK_ID_SBA
					: TERRA_SST_TASK_ID_MMX;
				if (kind == 3) {
					terra_sst_sba_set_swm command;
					fill_sst_swm_command(&command,
						codecSide ? TERRA_SST_SWM_OUT_CODEC0 : TERRA_SST_SWM_OUT_MEDIA0,
						codecSide ? TERRA_SST_SWM_IN_PCM0 : TERRA_SST_SWM_IN_MEDIA1,
						enable);
					require(post_sst_blocking_command(TERRA_SST_IPC_CMD, pathTask,
						TERRA_SST_SBA_SET_SWM, &command, sizeof(command)) == 0,
						"software mixer constructor failed");
				} else {
					require(post_sst_media_path_ipc(pathTask,
						codecSide ? TERRA_SST_SWM_IN_PCM0 : TERRA_SST_SWM_OUT_MEDIA0,
						enable) == 0, "media path constructor failed");
				}
			}
			require(sLength == static_cast<size_t>(length)
				&& std::memcmp(sPayload, reference, sLength) == 0,
				"production payload differs from R52");
			require(sMessage == message && sTask == task,
				"production IPC destination differs from R52");
			std::printf("R52 match: kind=%d argument=%d bytes=%zu\n",
				kind, argument, sLength);
		}
	}
	int coefficients[4] = {};
	require(r52_pll(coefficients) == 1, "R52 clock divider changed");
	require(coefficients[0] == 15 && coefficients[1] == 85
		&& coefficients[2] == 2 && coefficients[3] == 0,
		"R52 PLL coefficients changed");
	std::puts("R52 PLL: M=15 N=85 K=2, predivider=2; differs from production M=3 N=30 K=3");
	/* R52 widget order is stereo, mono left, mono right. ASRC2=1111 selects
	   asynchronous clocks for all three, including the self-test's DAC2 leg. */
	require(r52_required_dac_asrc(0x1111, 1) == 0x0400,
		"R52 stereo filter ASRC dependency changed");
	require(r52_required_dac_asrc(0x1111, 4) == 0x0100,
		"R52 mono right filter ASRC dependency changed");
	require(r52_required_dac_asrc(0x1111, 6) == 0x0300,
		"R52 mono filters ASRC dependencies changed");
	require(r52_required_dac_asrc(0, 7) == 0,
		"R52 SYSCLK filter selection unexpectedly requires ASRC");
	std::puts("R52 ASRC: stereo=0400 mono-right=0100 mono-left+right=0300");
	const uint32 addresses[] = {0x01001000, 0xf0001000};
	for (uint32 address : addresses) {
		unsigned char reference[128] = {};
		terra_sst_alloc_mrfld params;
		sLastStreamBufferAddress = address;
		fill_sst_alloc_stream_params(&params);
		const int length = r52_alloc(address, sLastStreamTimestampAddress,
			reference, sizeof(reference));
		require(length == static_cast<int>(sizeof(params))
			&& std::memcmp(&params, reference, sizeof(params)) == 0,
			"PCM allocation payload differs from R52");
	}
	std::puts("R52 ALLOC_STREAM: complete 100-byte PCM payload matches at two DMA addresses");
	std::puts("all R52 reference checks passed");
	return 0;
}

/* end of terra_r52_reference_test.cpp */
