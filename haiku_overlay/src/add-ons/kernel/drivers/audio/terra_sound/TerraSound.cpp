/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSound.cpp

    Purpose:

        Provide the first real Haiku kernel driver attachment point for the
        Asus C202S internal sound hardware.

    Responsibilities:

        - attach to the ACPI-created I2C RT5650 codec node
        - verify the Realtek device ID through Haiku's I2C bus manager
        - own the Intel SST firmware, IPC, interrupt, and PCM transport state
        - expose the fixed Terra playback geometry through Haiku multi_audio
        - poll RT5650 jack state and select headphones or internal speakers
        - retain explicit diagnostic firmware and IPC bring-up hooks

    This file intentionally does NOT contain:

        - generic Intel SST support for machines other than Terra
        - audio capture support
        - codec interrupt handling or microphone capture
*/


#include <ACPI.h>
#include <KernelExport.h>
#include <device_manager.h>
#include <hmulti_audio.h>
#include <i2c.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "TerraRt5650Codec.h"
#include "TerraSoundDiagnostic.h"
#include "TerraSstLpe.h"
#include "TerraSstRegisters.h"
#include "TerraUserCopy.h"
#include "TerraPcmAnalysis.h"
#include "TerraFirmwareFile.h"


/*
    Team-aware area API

    Device-manager callbacks need an explicit target team when sharing a
    kernel DMA area with userland. Haiku exports these VM functions through
    _KERNEL_, but the stock driver SDK's private vm/vm.h includes generated
    architecture headers that are not installed. Keep the minimal exported
    declarations here so this standalone driver remains buildable.

    A mapping value of zero is Haiku's REGION_NO_PRIVATE_MAP. The clone must
    share the DMA pages; a private copy would disconnect user samples from the
    physical buffer consumed by SST.
*/
extern "C" area_id vm_clone_area(team_id team, const char* name,
	void** address, uint32 addressSpec, uint32 protection, uint32 mapping,
	area_id sourceArea, bool kernel);
extern "C" status_t vm_delete_area(team_id team, area_id area, bool kernel);

#define TERRA_VM_SHARED_MAPPING 0U


#if defined(__GNUC__)
#define TERRA_MAYBE_UNUSED __attribute__((unused))
#else
#define TERRA_MAYBE_UNUSED
#endif

/*
    Haiku kernel memory barrier. Using a compiler barrier to ensure MMIO
    writes are not reordered by the compiler.
*/
#ifndef MemoryBarrier
#define MemoryBarrier() __asm__ __volatile__ ("" : : : "memory")
#endif


/* ------------------------------------------------------------------------- */
/* Driver identity                                                           */
/* ------------------------------------------------------------------------- */

#define DRIVER_NAME "terra_sound"
#define DRIVER_MODULE_NAME "drivers/audio/terra_sound/driver_v1"
#define DEVICE_MODULE_NAME "drivers/audio/terra_sound/device_v1"
#define DEVICE_PATH_FORMAT "audio/hmulti/terra_sound/%" B_PRIu32


/* ------------------------------------------------------------------------- */
/* Hardware constants                                                        */
/* ------------------------------------------------------------------------- */

/*
    Linux and ChromeOS identify the Asus C202S internal codec as ACPI HID
    10EC5650. A read-only Haiku probe confirmed that the same device answers
    on raw bus /dev/bus/i2c/1/bus_raw at 7-bit address 0x1a.

    The kernel driver does not hard-code the raw bus path. It attaches to the
    ACPI-created I2C device node and lets Haiku's I2C bus manager route
    transfers to the right controller. The address below is still checked as a
    guard rail because this driver is intentionally for the C202S topology.
*/

#define TERRASOUND_CODEC_HID "10EC5650"
#define TERRASOUND_CODEC_ADDR 0x1a

#define TERRASOUND_LPE_MMIO_BASE 0x91000000U
#define TERRASOUND_LPE_MMIO_LENGTH 0x00200000U
#define TERRASOUND_LPE_SHIM_BASE 0x9131e000U
#define TERRASOUND_LPE_SHIM_LENGTH 0x00001000U
#define TERRASOUND_LPE_SRAM_BASE 0x20000000U
#define TERRASOUND_LPE_SRAM_LENGTH 0x00200000U
#define TERRASOUND_LPE_FW_RESOURCE_INDEX 0xa8U
#define TERRASOUND_TERRA_LPE_CODEC_CLOCK_NUM 0U
#define TERRASOUND_TERRA_I2C_CONTROLLER 5U
#define TERRASOUND_TERRA_JACK_DETECT_GPIO_INDEX 95U

#define TERRASOUND_LPE_DMA0_OFFSET 0x00098000U
#define TERRASOUND_LPE_DMA1_OFFSET 0x0009c000U
#define TERRASOUND_LPE_SSP2_OFFSET 0x000a2000U
#define TERRASOUND_LPE_IRAM_OFFSET 0x000c0000U
#define TERRASOUND_LPE_DRAM_OFFSET 0x00100000U
#define TERRASOUND_LPE_SHIM_OFFSET 0x00140000U
#define TERRASOUND_LPE_MBOX_OFFSET 0x00144000U

#define TERRASOUND_REGISTER_SNAPSHOT_WORDS 16

#define TERRASOUND_EXPECTED_FW_SIZE TERRA_SST_FIRMWARE_SIZE
#define TERRA_SOUND_BUILD_TAG \
	"2026-09-12-r93-speaker-quarantine-1"
#define TERRA_CODEC_JACK_POLL_INTERVAL_US 250000
/* Haiku x86-64 kernel virtual base, not the kernel image load address. */
#define TERRA_KERNEL_BASE 0xffffff0000000000ULL
#define TERRA_SST_MMIO_WORD_BYTES 4U
#define TERRA_SST_MMIO_WORD_MASK (TERRA_SST_MMIO_WORD_BYTES - 1U)
#define TERRA_SST_MAX_FIRMWARE_BLOCKS 32U
#define TERRA_SST_COPY_CHUNK_BYTES 4096U
#define TERRA_SST_DDR_COPY_CHUNK_BYTES TERRA_SST_COPY_CHUNK_BYTES
#define TERRA_SST_DDR_COPY_PAUSE_US 0
#define TERRA_SST_DRAM_SAFE_WRITE_WINDOW_BYTES 4096U
#define TERRA_SST_DRAM_FAULT_WINDOW_START 0x0000a120U
#define TERRA_SST_DRAM_FAULT_WINDOW_SIZE 0x00001000U
#define TERRA_SST_DRAM_ZERO_FILL_SAFE_END TERRA_SST_DRAM_FAULT_WINDOW_START
#define TERRA_SST_DRAM_FAULT_WINDOW2_START 0x00016120U
#define TERRA_SST_DRAM_FAULT_WINDOW2_SIZE 0x00001000U
#define TERRA_SST_DRAM_FAULT_WINDOW3_START 0x00022120U
#define TERRA_SST_DRAM_FAULT_WINDOW3_SIZE 0x00001000U
#define TERRA_SST_DDR_SAFE_WRITE_WINDOW_BYTES 4096U
#define TERRA_SST_DDR_BLOCK1_OFFSET 0x00001000U
#define TERRA_SST_DDR_BLOCK1_SAFE_PREFIX_BYTES 103792U
#define TERRA_SST_DDR_BLOCK18_OFFSET 0x00080000U
#define TERRA_SST_DDR_BLOCK18_SAFE_BYTES 256U
#define TERRA_SST_DDR_FAULT_WINDOW_START 0x00024580U
#define TERRA_SST_DDR_FAULT_WINDOW_SIZE 0x00002000U
#define TERRA_SST_DDR_FAULT_WINDOW2_START 0x00027580U
#define TERRA_SST_DDR_FAULT_WINDOW2_SIZE 0x00001000U
#define TERRA_SST_DDR_FAULT_WINDOW3_START 0x0004e580U
#define TERRA_SST_DDR_FAULT_WINDOW3_SIZE 0x00001000U
#define TERRA_SST_DDR_FAULT_WINDOW4_START 0x00067580U
#define TERRA_SST_DDR_FAULT_WINDOW4_SIZE 0x00001000U

#define TERRA_SST_COPY_MAGIC 0x54534350
#define TERRA_SST_COPY_FLAG_IRAM 0x00000001
#define TERRA_SST_COPY_FLAG_DRAM 0x00000002
#define TERRA_SST_COPY_FLAG_DDR 0x00000004
#define TERRA_SST_COPY_FLAG_LINUX_LOAD 0x00100000
#define TERRA_SST_COPY_FLAG_SAFE_IMAGE 0x00200000
#define TERRA_SST_COPY_FLAG_SESSION_COPY 0x00400000
#define TERRA_SST_COPY_FLAG_MAP_ONLY 0x00800000
#define TERRA_SST_COPY_FLAG_DRY_RUN 0x01000000
#define TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK 0x02000000
#define TERRA_SST_COPY_FLAG_CONFIGURE_SSP 0x04000000
#define TERRA_SST_COPY_FLAG_START_STREAM 0x08000000
#define TERRA_SST_COPY_FLAG_ALLOC_STREAM 0x10000000
#define TERRA_SST_COPY_FLAG_IPC_VERSION 0x20000000
#define TERRA_SST_COPY_FLAG_RESET_FIRST 0x80000000
#define TERRA_SST_COPY_FLAG_START_AFTER 0x40000000
#define TERRA_SST_COPY_FLAG_ALL \
	(TERRA_SST_COPY_FLAG_IRAM | TERRA_SST_COPY_FLAG_DRAM \
		| TERRA_SST_COPY_FLAG_DDR)
#define TERRA_SST_COPY_FLAG_POST_BOOT \
	(TERRA_SST_COPY_FLAG_CONFIGURE_SSP \
		| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK \
		| TERRA_SST_COPY_FLAG_ALLOC_STREAM \
		| TERRA_SST_COPY_FLAG_START_STREAM)
#define TERRA_SST_COPY_FLAG_SAFE_LOAD \
	(TERRA_SST_COPY_FLAG_RESET_FIRST | TERRA_SST_COPY_FLAG_ALL \
		| TERRA_SST_COPY_FLAG_LINUX_LOAD | TERRA_SST_COPY_FLAG_SAFE_IMAGE \
		| TERRA_SST_COPY_FLAG_START_AFTER)
#define TERRA_SST_COPY_FLAG_VALID \
	(TERRA_SST_COPY_FLAG_ALL | TERRA_SST_COPY_FLAG_RESET_FIRST \
		| TERRA_SST_COPY_FLAG_LINUX_LOAD \
		| TERRA_SST_COPY_FLAG_SAFE_IMAGE \
		| TERRA_SST_COPY_FLAG_SESSION_COPY \
		| TERRA_SST_COPY_FLAG_MAP_ONLY \
		| TERRA_SST_COPY_FLAG_DRY_RUN \
		| TERRA_SST_COPY_FLAG_START_AFTER \
		| TERRA_SST_COPY_FLAG_IPC_VERSION \
		| TERRA_SST_COPY_FLAG_ALLOC_STREAM \
		| TERRA_SST_COPY_FLAG_START_STREAM \
		| TERRA_SST_COPY_FLAG_CONFIGURE_SSP \
		| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK)

#define TERRA_SST_TEST_PCM_SAMPLE_BYTES 2U
#define TERRA_SST_TEST_PCM_CHANNELS 2U
#define TERRA_SST_TEST_PCM_FRAME_BYTES \
	(static_cast<size_t>(TERRA_SST_TEST_PCM_SAMPLE_BYTES) \
		* TERRA_SST_TEST_PCM_CHANNELS)
#define TERRA_SST_TEST_PCM_PERIOD_FRAMES 240U
#define TERRA_SST_TEST_PCM_PERIOD_COUNT 4U
#define TERRA_SST_TEST_PCM_PERIOD_SIZE \
	(TERRA_SST_TEST_PCM_PERIOD_FRAMES * TERRA_SST_TEST_PCM_FRAME_BYTES)
#define TERRA_SST_TEST_PCM_BUFFER_SIZE \
	(TERRA_SST_TEST_PCM_PERIOD_SIZE * TERRA_SST_TEST_PCM_PERIOD_COUNT)
#define TERRA_SST_TEST_PCM_AREA_SIZE \
	((TERRA_SST_TEST_PCM_BUFFER_SIZE + static_cast<uint32>(B_PAGE_SIZE) - 1U) \
		& ~(static_cast<uint32>(B_PAGE_SIZE) - 1U))
#define TERRA_SST_PLAYBACK_PERIOD_US \
	(TERRA_SST_TEST_PCM_PERIOD_FRAMES * 1000000LL \
		/ TERRA_SST_TEST_SAMPLE_RATE)
#define TERRA_SST_PLAYBACK_WAIT_US 2000000
#define TERRA_SST_LEGACY_REPORT_SIZE 12288
#define TERRA_SST_TEST_SAMPLE_RATE 48000
#define TERRA_SST_TEST_TONE_HZ_X100 26163
#define TERRA_SST_TEST_TONE_AMPLITUDE 0x3000
#define TERRA_SOUND_DEVICE_REPORT_SIZE 12288
#define TERRA_SST_CODEC_PARAM_BYTES 24

#define TERRA_SST_PLAN_STAGE_NONE 0
#define TERRA_SST_PLAN_STAGE_SIZE 1
#define TERRA_SST_PLAN_STAGE_HEADER 2
#define TERRA_SST_PLAN_STAGE_SIGNATURE 3
#define TERRA_SST_PLAN_STAGE_FILE_SIZE 4
#define TERRA_SST_PLAN_STAGE_MODULE_COUNT 5
#define TERRA_SST_PLAN_STAGE_FILE_SIZE_MATCH 6
#define TERRA_SST_PLAN_STAGE_MODULE_HEADER 7
#define TERRA_SST_PLAN_STAGE_MODULE_EXTENT 8
#define TERRA_SST_PLAN_STAGE_BLOCK_HEADER 9
#define TERRA_SST_PLAN_STAGE_BLOCK_EXTENT 10
#define TERRA_SST_PLAN_STAGE_TARGET_RANGE 11
#define TERRA_SST_PLAN_STAGE_COPY_WINDOW 12
#define TERRA_SST_PLAN_STAGE_MODULE_END 13
#define TERRA_SST_PLAN_STAGE_IMAGE_END 14
#define TERRA_SST_PLAN_STAGE_DONE 0xffffffffU

#define TERRA_SST_STATE_EMPTY 0
#define TERRA_SST_STATE_FIRMWARE_CACHED 1
#define TERRA_SST_STATE_RESET 2
#define TERRA_SST_STATE_FIRMWARE_COPIED 3
#define TERRA_SST_STATE_FIRMWARE_RUNNING 4
#define TERRA_SST_STATE_SSP_CONFIGURED 5


/* ------------------------------------------------------------------------- */
/* SST firmware structures                                                   */
/* ------------------------------------------------------------------------- */

#pragma pack(push, 1)

struct terra_sst_fw_header {
	char signature[4];
	uint32 fileSize;
	uint32 modules;
	uint32 fileFormat;
	uint32 reserved[4];
};

struct terra_sst_module_header {
	char signature[4];
	uint32 moduleSize;
	uint32 blocks;
	uint32 type;
	uint32 entryPoint;
};

struct terra_sst_block_info {
	uint32 type;
	uint32 size;
	uint32 ramOffset;
	uint32 reserved;
};

struct terra_sst_copy_request {
	uint32 magic;
	uint32 flags;
	uint32 firmwareSize;
	uint32 selectedBlock;
	uint32 byteLimit;
	uint32 byteOffset;
};

struct terra_sst_ddr_fault_window {
	uint32 start;
	uint32 size;
};


/*
    Parsed firmware copy entry

    Linux parses the firmware once into an sst_memcpy_list, then resets the
    DSP and consumes that already validated list. Terra follows the same
    lifetime rule with a fixed-size array because fw_sst_22a8.bin has only
    nineteen blocks. No firmware headers need to be reread after reset.
*/
struct terra_sst_firmware_plan_entry {
	size_t sourceOffset;
	uint32 moduleIndex;
	uint32 blockIndex;
	uint32 blockType;
	uint32 ramOffset;
	uint32 size;
};

struct terra_sst_ipc_dsp_header {
	uint8 moduleIndexId;
	uint8 pipeId;
	uint16 moduleId;
	uint16 commandId;
	uint16 payloadLength;
};

struct terra_sst_fw_version {
	uint8 build;
	uint8 minor;
	uint8 major;
	uint8 type;
};

struct terra_sst_fw_build_info {
	/* The Terra firmware's captured init message uses 12-byte strings. */
	uint8 date[12];
	uint8 time[12];
};

struct terra_sst_ipc_fw_init {
	terra_sst_fw_version version;
	terra_sst_fw_build_info buildInfo;
	uint16 result;
};

struct terra_sst_address_info {
	uint32 address;
	uint32 size;
};

struct terra_sst_alloc_mrfld {
	uint16 codecType;
	uint8 operation;
	uint8 scatterGatherCount;
	terra_sst_address_info ringBufferInfo[8];
	uint32 fragmentSize;
	uint32 timestampAddress;
	uint8 codecParams[TERRA_SST_CODEC_PARAM_BYTES];
};

struct terra_sst_alloc_stream_type_response {
	uint8 codecType;
	uint8 streamType;
	uint8 operation;
	uint8 protectedStream;
	uint8 timeSlots;
	uint8 reserved;
	uint16 result;
};

struct terra_sst_timestamp {
	uint64 ringBufferCounter;
	uint64 hardwareCounter;
	uint64 framesDecoded;
	uint64 bytesDecoded;
	uint64 bytesCopied;
	uint32 samplingFrequency;
	uint32 channelPeak[8];
};

struct terra_sst_ssp2_snapshot {
	uint32 sscr0;
	uint32 sscr1;
	uint32 sssr;
	uint32 sspsp;
	uint32 sstsa;
	uint32 ssrsa;
	uint32 ssacd;
};

struct terra_sst_sba_header {
	uint16 locationId;
	uint16 moduleId;
	uint16 commandId;
	uint16 length;
};

struct terra_sst_sba_hw_set_ssp {
	terra_sst_sba_header header;
	uint16 selection;
	uint16 switchState;
	uint16 slotMode;
	uint16 activeTxSlotMap;
	uint16 activeRxSlotMap;
	uint16 frameSyncFrequency;
	uint16 polarity;
	uint16 frameSyncWidth;
	uint16 protocolStartDelay;
};

struct terra_sst_swm_input_id {
	uint16 locationId;
	uint16 moduleId;
};

struct terra_sst_sba_set_swm {
	terra_sst_sba_header header;
	uint16 outputLocationId;
	uint16 outputModuleId;
	uint16 switchState;
	uint16 inputCount;
	terra_sst_swm_input_id input[1];
};

struct terra_sst_sba_set_media_path {
	terra_sst_sba_header header;
	uint16 switchState;
};

struct terra_sst_gain_cell {
	uint16 locationId;
	uint16 moduleId;
	int16 left;
	int16 right;
	uint16 rampDuration;
};

struct terra_sst_set_gain {
	terra_sst_sba_header header;
	uint16 gainCellCount;
	terra_sst_gain_cell cell[1];
};

struct terra_sst_ssp_slot_map {
	terra_sst_sba_header header;
	uint16 parameterId;
	uint16 parameterLength;
	uint16 sspIndex;
	uint8 receiveSlotMap[8];
	uint8 transmitSlotMap[8];
};

#pragma pack(pop)

static_assert(sizeof(terra_sst_ipc_dsp_header) == 8,
	"SST DSP command header layout changed");
static_assert(sizeof(terra_sst_ipc_fw_init) == 30,
	"Terra firmware-init payload layout changed");
static_assert(sizeof(terra_sst_address_info) == 8,
	"SST DMA address layout changed");
static_assert(sizeof(terra_sst_alloc_mrfld) == 100,
	"SST allocate-stream payload layout changed");
static_assert(sizeof(terra_sst_alloc_stream_type_response) == 8,
	"SST allocate-stream response layout changed");
static_assert(sizeof(terra_sst_timestamp) == TERRA_SST_FW_TIMESTAMP_SIZE,
	"SST timestamp stride changed");
static_assert(TERRA_SST_TEST_PCM_PERIOD_SIZE == 960,
	"Terra's 240-frame S16_LE period must occupy 960 bytes");
static_assert(TERRA_SST_TEST_PCM_BUFFER_SIZE
		% TERRA_SST_TEST_PCM_PERIOD_SIZE == 0,
	"SST PCM ring buffer must contain complete periods");
static_assert(TERRA_SST_TEST_PCM_AREA_SIZE == 4096,
	"Terra PCM area must cover four periods in complete pages");
static_assert(sizeof(terra_sst_sba_header) == 8,
	"SST SBA command header layout changed");
static_assert(sizeof(terra_sst_sba_hw_set_ssp) == 26,
	"SST SSP command layout changed");
static_assert(sizeof(terra_sst_sba_set_swm) == 20,
	"SST software-mixer command layout changed");
static_assert(sizeof(terra_sst_sba_set_media_path) == 10,
	"SST media-path command layout changed");
static_assert(sizeof(terra_sst_set_gain) == 20,
	"SST gain command layout changed");
static_assert(sizeof(terra_sst_ssp_slot_map) == 30,
	"SST SSP slot-map command layout changed");


/* ------------------------------------------------------------------------- */
/* Device state                                                              */
/* ------------------------------------------------------------------------- */

struct terra_sound_device {
	device_node* node;
	terra_rt5650_codec codec;
	sem_id codecSemaphore;
	thread_id jackWorkerThread;
	int32 jackWorkerStop;
	uint32 jackPollCount;
	status_t jackWorkerStatus;
	uint32 openCount;
};

/* Devfs calls free() after the last I/O reference to this open is released. */
struct terra_sound_cookie {
	terra_sound_device* device;
	bool closed;
};


/* ------------------------------------------------------------------------- */
/* Global modules                                                            */
/* ------------------------------------------------------------------------- */

static device_manager_info* sDeviceManager;


/*
    Legacy devfs reads and writes share firmware, IPC, and stream state. A
    kernel semaphore serializes those operations without depending on lock.h's
    generated architecture configuration headers, which are absent from a
    stock Haiku development package used for standalone driver builds.
*/
static sem_id sSstOperationSemaphore = -1;
static bool sSstOperationLockInitialized;
static bool sDeviceModuleRuntime;
/*
    Terra supports one codec. Attach/teardown publish this pointer under the
    SST operation lock. Every DSP reset uses it to verify physical amplifier
    shutdown under the codec lock before removing firmware-owned clocks.
    The separate legacy loader has no codec binding and must refuse resets.
*/
static terra_sound_device* sResetCodecDevice;
/* The operation semaphore protects the owner and each cookie's closed flag. */
static terra_sound_cookie* sPlaybackOwner;

/*
    Playback interrupt state

    The SHIM and receive mailbox mappings must remain valid for the complete
    lifetime of the installed interrupt handler. The spinlock protects only
    the small set of counters shared with buffer_exchange(); firmware loading
    and command posting remain serialized by sSstOperationSemaphore.
*/
static volatile uint8* sSstInterruptShim;
static volatile uint32* sSstInterruptMailbox;
static int32 sSstInterruptLine = -1;
static bool sSstInterruptInstalled;
static sem_id sPlaybackReadySemaphore = -1;
static spinlock sPlaybackLock = B_SPINLOCK_INITIALIZER;
static int32 sPlaybackBufferCycle = -1;
static bigtime_t sPlaybackRealTime;
static bigtime_t sPlaybackFramesCount;
static status_t sPlaybackFaultStatus = B_OK;
static uint32 sPlaybackPeriodInterrupts;
static uint32 sPlaybackUnderruns;
static uint32 sPlaybackUnknownMessages;
static uint32 sLastPlaybackInterruptMessage;
static uint16 sLastPlaybackInterruptCommand;
static uint8 sLastPlaybackInterruptPipe;
static uint64 sLastPlaybackInterruptIpcd;
static uint32 sPlaybackSoftwareExchanges;
static uint32 sPlaybackHardwareExchanges;
static uint32 sPlaybackFallbackExchanges;
static status_t sLastPlaybackExchangeStatus = B_NO_INIT;
/*
    Media Kit clock priming

    MultiAudioNode publishes a provisional time-source mapping before its
    output thread enters B_MULTI_BUFFER_EXCHANGE. Starting the RT5650 and SST
    pipeline can take long enough for a producer to schedule against that
    provisional mapping. If the first returned timestamp arrives only after
    setup, TimeComputer rebases performance time near zero and the already
    scheduled producer event becomes implausibly far in the future.

    The first exchange after B_MULTI_GET_BUFFERS is therefore always a normal
    5 ms software-paced record. This gives MultiAudioNode a valid clock base
    before any synchronous codec or DSP setup. The flag is protected by
    sSstOperationSemaphore.
*/
static bool sPlaybackExchangePrimed;
static uint32 sPlaybackNonzeroPeriods;
static int32 sLastPlaybackReportedCycle = -1;
static int32 sLastPlaybackInspectedCycle = -1;
static uint32 sLastPlaybackNonzeroBytes;
static uint32 sLastPlaybackChecksum;
static terra_pcm_levels sLastPlaybackLevels;

static void advance_software_playback_clock_locked(bigtime_t now);


/* ------------------------------------------------------------------------- */
/* Firmware copy state                                                       */
/* ------------------------------------------------------------------------- */

/*
    Firmware writes are deliberately kept out of read/open paths. A userland
    helper must write the complete fw_sst_22a8.bin image to the legacy device
    in one operation before any LPE memory is touched.

    This still does not reset or start the DSP. It only performs the same
    bounded memory copies that Linux prepares before releasing the firmware.
*/

static status_t sLastFirmwareCopyStatus = B_NO_INIT;
static uint32 sLastFirmwareCopyFlags;
static uint32 sLastFirmwareModuleIndex;
static uint32 sLastFirmwareBlockIndex;
static uint32 sLastFirmwareBlockType;
static uint32 sLastFirmwareBlockOffset;
static uint32 sLastFirmwareBlockSize;
static uint32 sLastFirmwareSelectedBlock = 0xffffffff;
static uint32 sLastFirmwareBlockByteLimit = 0xffffffff;
static uint32 sLastFirmwareBlockByteOffset;
static uint32 sLastFirmwareCopyProgress;
static uint32 sLastFirmwareCopyProgressTarget;
static uint64 sLastFirmwareCopyPhysicalAddress;
static status_t sLastShimResetStatus = B_NO_INIT;
static status_t sLastDccmConfigStatus = B_NO_INIT;
static status_t sLastShimStartStatus = B_NO_INIT;
static uint64 sLastShimCsrBeforeReset;
static uint64 sLastShimCsrAsserted;
static uint64 sLastShimCsrReleased;
static uint32 sLastDccmDdrBase;
static uint32 sLastDccmFeature;
static uint64 sLastShimCsrBeforeStart;
static uint64 sLastShimCsrStartAsserted;
static uint64 sLastShimCsrStarted;
static uint64 sLastShimImrxBeforeStart;
static uint64 sLastShimImrxConfigured;
static uint64 sLastShimIpcx;
static uint64 sLastShimIpcd;
static uint64 sLastShimIsrx;
static uint64 sLastShimIsrd;
static uint32 sLastShimIpcPolls;
static status_t sLastMboxReceiveStatus = B_NO_INIT;
static uint32 sLastMboxReceiveWords[8];
static_assert(TERRA_SST_MBOX_RECV_OFFSET % sizeof(uint32) == 0,
	"SST receive mailbox must begin on a word boundary");
static const size_t kSstMailboxReceiveWordOffset
	= TERRA_SST_MBOX_RECV_OFFSET / sizeof(uint32);
static status_t sLastIpcAckStatus = B_NO_INIT;
static uint64 sLastIpcAckIsrx;
static uint64 sLastIpcAckIpcd;
static uint64 sLastIpcAckImrx;
static uint64 sLastPostAckIsrx;
static uint64 sLastPostAckIpcd;
static status_t sLastHostIpcStatus = B_NO_INIT;
static uint32 sLastHostIpcMessage;
static uint32 sLastHostIpcCommand;
static uint32 sLastHostIpcTask;
static uint32 sLastHostIpcPipe;
static uint64 sLastHostIpcIpcxBefore;
static uint64 sLastHostIpcIpcxPosted;
static uint64 sLastHostIpcIpcd;
static uint64 sLastHostIpcIsrx;
static uint64 sLastHostIpcIsrd;
static uint32 sLastHostIpcPolls;
static status_t sLastHostIpcMboxStatus = B_NO_INIT;
static uint32 sLastHostIpcMboxWords[8];
static uint64 sLastHostIpcAckIsrx;
static uint64 sLastHostIpcAckIpcd;
static uint64 sLastHostIpcAckImrx;
static uint64 sLastHostIpcPostAckIsrx;
static uint64 sLastHostIpcPostAckIpcd;
static area_id sStreamTestArea = B_ERROR;
static area_id sStreamKernelArea = B_ERROR;
static team_id sStreamUserTeam = -1;
static void* sStreamUserBuffer;
static void* sStreamTestBuffer;
static bool sMultiAudioBuffersConfigured;
static bool sStreamAllocated;
static bool sStreamRunning;
static bool sSstSspConfigured;
static bool sSstPlaybackRouted;
static bool sSstPipelineAttempted;
static status_t sSstPipelineStatus = B_NO_INIT;
/* Protected by sSstOperationSemaphore; file I/O runs only during buffer setup. */
static bool sFirmwareAutoLoadAttempted;
static status_t sFirmwareAutoLoadStatus = B_NO_INIT;
static char sFirmwareAutoLoadPath[TERRA_FIRMWARE_PATH_CAPACITY];
enum terra_sst_pipeline_stage {
	TERRA_SST_PIPELINE_STAGE_NONE = 0,
	TERRA_SST_PIPELINE_STAGE_CODEC,
	TERRA_SST_PIPELINE_STAGE_SSP,
	TERRA_SST_PIPELINE_STAGE_ROUTE,
	TERRA_SST_PIPELINE_STAGE_ALLOCATE,
	TERRA_SST_PIPELINE_STAGE_GAIN,
	TERRA_SST_PIPELINE_STAGE_START,
	TERRA_SST_PIPELINE_STAGE_INTERRUPT
};
static terra_sst_pipeline_stage sSstPipelineFailureStage
	= TERRA_SST_PIPELINE_STAGE_NONE;
static bigtime_t sSstPipelineSetupDuration;
static uint32 sLastStreamBufferAddress;
static uint32 sLastStreamBufferSize;
static uint32 sLastStreamFragmentSize;
static uint32 sLastStreamTimestampAddress;
static uint32 sLastStreamAllocPayloadSize;
static status_t sLastStreamAllocResponseStatus = B_NO_INIT;
static uint16 sLastStreamAllocResponseResult = 0xffff;
static status_t sLastStreamAreaStatus = B_NO_INIT;
static status_t sLastStreamMapStatus = B_NO_INIT;
static uint64 sLastStreamUserVirtual;
static uint64 sLastStreamKernelVirtual;
static team_id sLastStreamAreaTeam = -1;
enum terra_multi_buffer_setup_stage {
	TERRA_MULTI_BUFFER_STAGE_NONE = 0,
	TERRA_MULTI_BUFFER_STAGE_COPY_REQUEST,
	TERRA_MULTI_BUFFER_STAGE_COPY_ROWS,
	TERRA_MULTI_BUFFER_STAGE_PREPARE_AREA,
	TERRA_MULTI_BUFFER_STAGE_VALIDATE_ROW,
	TERRA_MULTI_BUFFER_STAGE_COPY_DESCRIPTORS,
	TERRA_MULTI_BUFFER_STAGE_COPY_RESPONSE,
	TERRA_MULTI_BUFFER_STAGE_COMPLETE,
	TERRA_MULTI_BUFFER_STAGE_FIRMWARE
};
static terra_multi_buffer_setup_stage sLastMultiBufferSetupStage
	= TERRA_MULTI_BUFFER_STAGE_NONE;
static status_t sLastMultiBufferSetupStatus = B_NO_INIT;
static uint64 sLastFirmwareIramBytes;
static uint64 sLastFirmwareDramBytes;
static uint64 sLastFirmwareDdrBytes;
static uint32 sLastFirmwareIramEnd;
static uint32 sLastFirmwareDramEnd;
static uint32 sLastFirmwareDdrEnd;
static uint64 sLastFirmwareZeroFillBytes;
static uint64 sLastFirmwareZeroFillWrittenBytes;
static uint64 sLastFirmwareZeroFillSkippedBytes;
static uint32 sLastFirmwareZeroFillLastType = 0xffffffff;
static uint32 sLastFirmwareZeroFillLastOffset = 0xffffffff;
static uint32 sLastFirmwareZeroFillLastSize;
static uint64 sLastFirmwareZeroFillLastFileOffset;
static status_t sLastFirmwarePlanStatus = B_NO_INIT;
static uint32 sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_NONE;
static uint32 sLastFirmwarePlanFileSize;
static uint32 sLastFirmwarePlanModuleCountRaw;
static uint64 sLastFirmwarePlanCursor;
static uint32 sLastFirmwarePlanModuleIndex = 0xffffffff;
static uint32 sLastFirmwarePlanBlockIndex = 0xffffffff;
static uint32 sLastFirmwarePlanModuleSize;
static uint32 sLastFirmwarePlanModuleBlocks;
static uint32 sLastFirmwarePlanBlockType = 0xffffffff;
static uint32 sLastFirmwarePlanBlockSize;
static uint32 sLastFirmwarePlanBlockOffset = 0xffffffff;
static uint32 sLastFirmwarePlanModules;
static uint32 sLastFirmwarePlanBlocks;
static uint32 sLastFirmwarePlanSelectedBlocks;
static uint32 sLastFirmwarePlanCopyBlocks;
static uint64 sLastFirmwarePlanIramBytes;
static uint64 sLastFirmwarePlanDramBytes;
static uint64 sLastFirmwarePlanDdrBytes;
static uint32 sLastFirmwarePlanIramEnd;
static uint32 sLastFirmwarePlanDramEnd;
static uint32 sLastFirmwarePlanDdrEnd;
static status_t sLastFirmwareMapStatus = B_NO_INIT;
static uint64 sLastFirmwareMapPhysical;
static uint64 sLastFirmwareMapVirtual;
static uint64 sLastFirmwareMapSize;
static uint64 sLastFirmwareWriteVirtual;
static uint32 sLastFirmwareMapPageOffset;
/*
    Firmware requests are serialized by sSstOperationSemaphore. The fixed plan
    therefore has one writer and one consumer, and avoids a kernel allocation
    between validation and the reset/copy transaction.
*/
static terra_sst_firmware_plan_entry
	sFirmwareCopyPlan[TERRA_SST_MAX_FIRMWARE_BLOCKS];
static uint32 sFirmwareCopyPlanCount;
static uint8* sCachedFirmware;
static size_t sCachedFirmwareSize;
static status_t sLastFirmwareCacheStatus = B_NO_INIT;
static uint32 sSstRuntimeState = TERRA_SST_STATE_EMPTY;

/*
    DDR fault windows

    Older selected-range experiments stopped near these DDR offsets. Their
    failures were initially attributed to mapping, but a later KDL proved that
    at least one supposed mapping fault was the owner's seqlock misuse.

    Retain the ranges only for legacy non-Linux write experiments. They do not
    restrict the ACPI owner's full lifetime mapping or the exact guarded R52
    firmware transaction.
*/
static const terra_sst_ddr_fault_window kDdrFaultWindows[] = {
	{TERRA_SST_DDR_FAULT_WINDOW_START, TERRA_SST_DDR_FAULT_WINDOW_SIZE},
	{TERRA_SST_DDR_FAULT_WINDOW2_START, TERRA_SST_DDR_FAULT_WINDOW2_SIZE},
	{TERRA_SST_DDR_FAULT_WINDOW3_START, TERRA_SST_DDR_FAULT_WINDOW3_SIZE},
	{TERRA_SST_DDR_FAULT_WINDOW4_START, TERRA_SST_DDR_FAULT_WINDOW4_SIZE}
};

/*
    Target evidence narrowed the first two DRAM crash-class accesses to
    block 17:

        block 17 RAM offset      : 0x00007120
        failing byte offset 1    : 0x00003000
        failing DRAM start 1     : 0x0000a120
        failing byte offset 2    : 0x0000f000
        failing DRAM start 2     : 0x00016120
        predicted byte offset 3  : 0x0001b000
        predicted DRAM start 3   : 0x00022120

    The third guarded window is a conservative prediction from the 0xc000
    stride between the first two confirmed fault windows. Keeping it guarded
    avoids knowingly retesting the same crash pattern while later pages are
    explored.
*/
static const terra_sst_ddr_fault_window kDramFaultWindows[] = {
	{TERRA_SST_DRAM_FAULT_WINDOW_START, TERRA_SST_DRAM_FAULT_WINDOW_SIZE},
	{TERRA_SST_DRAM_FAULT_WINDOW2_START, TERRA_SST_DRAM_FAULT_WINDOW2_SIZE},
	{TERRA_SST_DRAM_FAULT_WINDOW3_START, TERRA_SST_DRAM_FAULT_WINDOW3_SIZE}
};


/* ------------------------------------------------------------------------- */
/* Legacy devfs state                                                        */
/* ------------------------------------------------------------------------- */

/*
    Haiku still supports audio drivers that publish devfs paths directly with
    publish_devices()/find_device(). The C202S driver keeps these hooks while
    the device-manager attachment is being brought up, because a manually
    installed non-packaged driver is reliably discovered through the legacy
    devfs path.

    The legacy path is intentionally diagnostic only. It does not claim PCM
    buffer exchange support until the Intel SST/LPE transport exists.
*/

int32 api_version = B_CUR_DRIVER_API_VERSION;

extern "C" status_t init_hardware(void);
extern "C" status_t init_driver(void);
extern "C" void uninit_driver(void);
extern "C" const char** publish_devices(void);
extern "C" device_hooks* find_device(const char* name);

static const char* sLegacyDevices[] = {
	"audio/terra_sound/legacy",
	NULL
};

/*
    terra_sound_read() is serialized by sSstOperationSemaphore. Store its
    report in driver memory instead of placing a 4 KiB array on a kernel
    thread's limited stack.
*/
static char sDeviceReport[TERRA_SOUND_DEVICE_REPORT_SIZE];

/*
    legacy_read_locked() is serialized by sSstOperationSemaphore. Keeping its
    large diagnostic report in driver storage avoids consuming 8 KiB or more
    of a kernel thread's limited stack on every read.
*/
static char sLegacyReport[TERRA_SST_LEGACY_REPORT_SIZE];


/*
    Read-only legacy diagnostic mapping

    Operational SST code obtains IRAM, DRAM, SHIM, mailbox, and DDR from the
    ACPI owner's lifetime mappings. This helper remains only for the disabled
    register-snapshot diagnostic, which maps a physical range for one bounded
    read and then deletes it.
*/
static area_id
map_volatile_physical_memory(const char* name, phys_addr_t physicalAddress,
	size_t size, uint32 protection, volatile uint32** _address)
{
	void* address = NULL;
	area_id area;

	if (_address == NULL)
		return B_BAD_VALUE;
	*_address = NULL;
	if (name == NULL || size == 0
			|| size - 1 > ~physicalAddress) {
		return B_BAD_VALUE;
	}

	area = map_physical_memory(name, physicalAddress, size,
		B_ANY_KERNEL_BLOCK_ADDRESS | B_UNCACHED_MEMORY, protection, &address);
	if (area >= B_OK) {
		if (reinterpret_cast<addr_t>(address) < TERRA_KERNEL_BASE) {
			delete_area(area);
			*_address = NULL;
			return B_BAD_ADDRESS;
		}
		*_address = static_cast<volatile uint32*>(address);
	}

	return area;
}


static status_t
get_lpe_resource_physical_address(uint32 offset, size_t size,
	bool firmwareResource, phys_addr_t* physicalAddress)
{
	terra_sst_lpe_resource_snapshot snapshot;
	phys_addr_t base;
	phys_size_t resourceSize;
	status_t status;

	if (physicalAddress == NULL || size == 0)
		return B_BAD_VALUE;
	*physicalAddress = 0;

	status = terra_sst_lpe_get_resource_snapshot(&snapshot);
	if (status != B_OK)
		return status;
	if (!snapshot.attached)
		return B_NO_INIT;
	if (snapshot.resourceStatus != B_OK)
		return snapshot.resourceStatus;

	if (firmwareResource) {
		base = snapshot.firmwareBase;
		resourceSize = snapshot.firmwareSize;
	} else {
		base = snapshot.lpeBase;
		resourceSize = snapshot.lpeSize;
	}

	if (offset > resourceSize || size > resourceSize - offset)
		return B_BAD_VALUE;

	*physicalAddress = base + offset;
	return B_OK;
}


static bool
mapping_contains_range(uint32 mappingOffset, size_t mappingSize,
	uint32 requestedOffset, size_t requestedSize, size_t* relativeOffset)
{
	size_t offset;

	if (relativeOffset == NULL || requestedSize == 0
			|| requestedOffset < mappingOffset) {
		return false;
	}

	offset = static_cast<size_t>(requestedOffset - mappingOffset);
	if (offset > mappingSize || requestedSize > mappingSize - offset)
		return false;

	*relativeOffset = offset;
	return true;
}


static status_t
get_lpe_resource_mapping(uint32 offset, size_t size,
	volatile uint8** address)
{
	terra_sst_lpe_resource_snapshot snapshot;
	volatile uint8* base;
	size_t relativeOffset;
	status_t status;

	if (address == NULL || size == 0)
		return B_BAD_VALUE;
	*address = NULL;

	status = terra_sst_lpe_get_resource_snapshot(&snapshot);
	if (status != B_OK)
		return status;
	if (!snapshot.attached)
		return B_NO_INIT;
	if (snapshot.resourceStatus != B_OK)
		return snapshot.resourceStatus;
	if (snapshot.mappingStatus != B_OK)
		return snapshot.mappingStatus;

	base = NULL;
	relativeOffset = 0;
	if (mapping_contains_range(TERRA_SST_SSP2_OFFSET, snapshot.ssp2Size,
			offset, size, &relativeOffset)) {
		base = snapshot.ssp2;
	} else if (mapping_contains_range(TERRA_SST_IRAM_OFFSET,
			snapshot.iramSize,
			offset, size, &relativeOffset)) {
		base = snapshot.iram;
	} else if (mapping_contains_range(TERRA_SST_DRAM_OFFSET,
			snapshot.dramSize, offset, size, &relativeOffset)) {
		base = snapshot.dram;
	} else if (mapping_contains_range(TERRA_SST_SHIM_OFFSET,
			snapshot.shimSize, offset, size, &relativeOffset)) {
		base = snapshot.shim;
	} else if (mapping_contains_range(TERRA_SST_MBOX_OFFSET,
			snapshot.mailboxSize, offset, size, &relativeOffset)) {
		base = snapshot.mailbox;
	} else {
		return B_BAD_VALUE;
	}

	if (base == NULL
			|| reinterpret_cast<addr_t>(const_cast<uint8*>(base))
				< TERRA_KERNEL_BASE) {
		return B_BAD_ADDRESS;
	}

	*address = base + relativeOffset;
	return B_OK;
}


static status_t
get_lpe_resource_mapping(uint32 offset, size_t size,
	volatile uint32** address)
{
	volatile uint8* byteAddress;
	status_t status;

	if (address == NULL)
		return B_BAD_VALUE;
	*address = NULL;

	status = get_lpe_resource_mapping(offset, size, &byteAddress);
	if (status != B_OK)
		return status;
	if ((reinterpret_cast<addr_t>(const_cast<uint8*>(byteAddress))
			% sizeof(uint32)) != 0) {
		return B_BAD_ADDRESS;
	}

	/* The alignment check above permits the byte mapping to hold a word. */
	*address = static_cast<volatile uint32*>(
		static_cast<volatile void*>(byteAddress)); // NOLINT(bugprone-casting-through-void)
	return B_OK;
}


static volatile uint32*
sst_mmio32(volatile uint8* base, uint32 offset)
{
	return static_cast<volatile uint32*>(
		static_cast<volatile void*>(base + offset)); // NOLINT(bugprone-casting-through-void)
}


static volatile uint64*
sst_mmio64(volatile uint8* base, uint32 offset)
{
	return static_cast<volatile uint64*>(
		static_cast<volatile void*>(base + offset)); // NOLINT(bugprone-casting-through-void)
}


static uint32
status_to_report_word(status_t status)
{
	return static_cast<uint32>(status);
}


static const char*
codec_output_route_name(uint8 route)
{
	switch (route) {
		case TERRA_RT5650_OUTPUT_HEADPHONE:
			return "headphone";
		case TERRA_RT5650_OUTPUT_SPEAKER:
			return "speaker";
		default:
			return "none";
	}
}


/*
    Codec serialization

    Codec operations can include Linux-mandated analog settling delays as
    long as 700 ms. They use a device-local semaphore rather than the SST
    operation semaphore so the 5 ms multi_audio exchange loop can continue
    feeding DMA while a jack is classified. Callers which need both locks
    always acquire the SST lock first and the codec lock second. The jack
    worker acquires only the codec lock, so no reverse dependency exists.
*/
static status_t
confirm_codec_serialized(terra_sound_device* device)
{
	status_t status;

	if (device == NULL || device->codecSemaphore < B_OK)
		return B_NO_INIT;

	status = acquire_sem(device->codecSemaphore);
	if (status != B_OK)
		return status;
	status = terra_rt5650_confirm(&device->codec);
	release_sem(device->codecSemaphore);
	return status;
}


static status_t enable_playback_transport_clocks(void* cookie);
static status_t configure_playback_transport_route(void* cookie);


static status_t
prepare_codec_playback_serialized(terra_sound_device* device)
{
	status_t status;

	if (device == NULL || device->codecSemaphore < B_OK)
		return B_NO_INIT;

	status = acquire_sem(device->codecSemaphore);
	if (status != B_OK)
		return status;
	const terra_rt5650_playback_hooks hooks = {
		device, enable_playback_transport_clocks,
		configure_playback_transport_route
	};
	status = terra_rt5650_prepare_playback(&device->codec, &hooks);
	release_sem(device->codecSemaphore);
	return status;
}


static status_t
stop_codec_playback_serialized(terra_sound_device* device)
{
	status_t status;

	if (device == NULL || device->codecSemaphore < B_OK)
		return B_NO_INIT;

	status = acquire_sem(device->codecSemaphore);
	if (status != B_OK)
		return status;
	status = terra_rt5650_stop_playback(&device->codec);
	release_sem(device->codecSemaphore);
	return status;
}


static status_t
run_codec_speaker_self_test_serialized(terra_sound_device* device)
{
	status_t status;

	if (device == NULL || device->codecSemaphore < B_OK)
		return B_NO_INIT;

	status = acquire_sem(device->codecSemaphore);
	if (status != B_OK)
		return status;
	status = terra_rt5650_run_speaker_self_test(&device->codec);
	release_sem(device->codecSemaphore);
	return status;
}


static status_t
run_codec_speaker_mixer_bypass_test_serialized(terra_sound_device* device)
{
	status_t status;

	if (device == NULL || device->codecSemaphore < B_OK)
		return B_NO_INIT;

	status = acquire_sem(device->codecSemaphore);
	if (status != B_OK)
		return status;
	status = terra_rt5650_run_speaker_mixer_bypass_test(&device->codec);
	release_sem(device->codecSemaphore);
	return status;
}


static uint32
read_uint32_le_padded(const uint8* bytes, size_t byteCount)
{
	uint32 value = 0;

	if (bytes == NULL
			|| reinterpret_cast<addr_t>(bytes) < TERRA_KERNEL_BASE) {
		return 0;
	}

	if (byteCount > 0)
		value |= static_cast<uint32>(bytes[0]);
	if (byteCount > 1)
		value |= static_cast<uint32>(bytes[1]) << 8;
	if (byteCount > 2)
		value |= static_cast<uint32>(bytes[2]) << 16;
	if (byteCount > 3)
		value |= static_cast<uint32>(bytes[3]) << 24;

	return value;
}


static void
write_uint32_le(uint8* bytes, uint32 value)
{
	bytes[0] = static_cast<uint8>(value & 0xff);
	bytes[1] = static_cast<uint8>((value >> 8) & 0xff);
	bytes[2] = static_cast<uint8>((value >> 16) & 0xff);
	bytes[3] = static_cast<uint8>((value >> 24) & 0xff);
}


static void
write_mailbox_payload(volatile uint32* mailbox, uint32 byteOffset,
	const void* payload, uint32 payloadBytes)
{
	const uint8* bytes = static_cast<const uint8*>(payload);
	uint32 mailboxIndex = byteOffset / 4;
	uint32 wordCount = (payloadBytes + 3) / 4;

	for (uint32 i = 0; i < wordCount; i++) {
		uint32 payloadOffset = i * 4;
		size_t remaining = payloadBytes - payloadOffset;

		if (remaining > 4)
			remaining = 4;

		mailbox[mailboxIndex + i] =
			read_uint32_le_padded(bytes + payloadOffset, remaining);
	}

	/* Ensure the mailbox writes are visible to the DSP before doorbell. */
	MemoryBarrier();
}


/* ------------------------------------------------------------------------- */
/* Diagnostic report                                                         */
/* ------------------------------------------------------------------------- */

static status_t
snapshot_sst_ssp2(terra_sst_ssp2_snapshot* snapshot)
{
	volatile uint8* base;
	status_t status;

	if (snapshot == NULL)
		return B_BAD_VALUE;

	memset(snapshot, 0, sizeof(*snapshot));
	status = get_lpe_resource_mapping(TERRA_SST_SSP2_OFFSET,
		TERRA_SST_SSP2_SIZE, &base);
	if (status != B_OK)
		return status;

	/*
	    Read only configuration and status registers. SSDR is deliberately
	    absent because reading the FIFO data register could consume receive
	    data. The owner keeps this mapping alive for the device lifetime, so
	    reporting does not exercise Haiku's VM area teardown path.
	*/
	MemoryBarrier();
	snapshot->sscr0 = *sst_mmio32(base, TERRA_SST_SSP_SSCR0);
	snapshot->sscr1 = *sst_mmio32(base, TERRA_SST_SSP_SSCR1);
	snapshot->sssr = *sst_mmio32(base, TERRA_SST_SSP_SSSR);
	snapshot->sspsp = *sst_mmio32(base, TERRA_SST_SSP_SSPSP);
	snapshot->sstsa = *sst_mmio32(base, TERRA_SST_SSP_SSTSA);
	snapshot->ssrsa = *sst_mmio32(base, TERRA_SST_SSP_SSRSA);
	snapshot->ssacd = *sst_mmio32(base, TERRA_SST_SSP_SSACD);
	MemoryBarrier();

	return B_OK;
}


static status_t
snapshot_sst_timestamp(terra_sst_timestamp* timestamp)
{
	volatile uint32* source;
	uint32 words[sizeof(terra_sst_timestamp) / sizeof(uint32)];
	uint32 timestampOffset;
	status_t status;

	if (timestamp == NULL)
		return B_BAD_VALUE;

	memset(timestamp, 0, sizeof(*timestamp));
	if (!sStreamAllocated || sLastStreamTimestampAddress
			< TERRA_SST_MBOX_DSP_BASE) {
		return B_NO_INIT;
	}

	timestampOffset = TERRA_SST_MBOX_OFFSET
		+ (sLastStreamTimestampAddress - TERRA_SST_MBOX_DSP_BASE);
	status = get_lpe_resource_mapping(timestampOffset, sizeof(*timestamp),
		&source);
	if (status != B_OK)
		return status;

	/*
	    R52 defines hardware_counter as the bytes DMAed to the SSP. Reading
	    the firmware-owned timestamp therefore distinguishes a working PCM
	    ring from a working serial output without changing any SST state.

	    The packed structure begins on a four-byte boundary, not an eight-byte
	    boundary. Copy it through volatile 32-bit reads so the compiler does
	    not emit an unaligned 64-bit MMIO access.
	*/
	MemoryBarrier();
	for (uint32 index = 0;
			index < sizeof(words) / sizeof(words[0]); index++) {
		words[index] = source[index];
	}
	MemoryBarrier();
	memcpy(timestamp, words, sizeof(*timestamp));

	return B_OK;
}


static status_t
build_report(terra_sound_device* device, char* buffer, size_t bufferSize)
{
	cpu_status interruptState;
	terra_sst_timestamp firmwareTimestamp;
	terra_sst_ssp2_snapshot ssp2Snapshot;
	terra_rt5650_codec codecState;
	terra_rt5650_register_snapshot codecSnapshot;
	terra_rt5650_path_check speakerPathCheck = {};
	status_t speakerPathStatus;
	int32 playbackCycle;
	bigtime_t playbackRealTime;
	bigtime_t playbackFramesCount;
	uint32 periodInterrupts;
	uint32 underruns;
	uint32 unknownMessages;
	uint32 lastInterruptMessage;
	uint16 lastInterruptCommand;
	uint8 lastInterruptPipe;
	uint64 lastInterruptIpcd;
	uint32 softwareExchanges;
	uint32 hardwareExchanges;
	uint32 fallbackExchanges;
	status_t lastExchangeStatus;
	uint32 nonzeroPeriods;
	int32 lastInspectedCycle;
	uint32 lastNonzeroBytes;
	uint32 lastChecksum;
	terra_pcm_levels lastLevels;
	thread_id jackWorkerThread;
	uint32 jackPollCount;
	status_t jackWorkerStatus;
	status_t firmwareTimestampStatus;
	status_t ssp2SnapshotStatus;
	status_t codecSnapshotStatus;
	int written;

	if (device == NULL || buffer == NULL || bufferSize == 0)
		return B_BAD_VALUE;
	if (bufferSize < TERRA_SOUND_DEVICE_REPORT_SIZE)
		return B_BUFFER_OVERFLOW;

	interruptState = disable_interrupts();
	acquire_spinlock(&sPlaybackLock);
	playbackCycle = sPlaybackBufferCycle;
	playbackRealTime = sPlaybackRealTime;
	playbackFramesCount = sPlaybackFramesCount;
	periodInterrupts = sPlaybackPeriodInterrupts;
	underruns = sPlaybackUnderruns;
	unknownMessages = sPlaybackUnknownMessages;
	lastInterruptMessage = sLastPlaybackInterruptMessage;
	lastInterruptCommand = sLastPlaybackInterruptCommand;
	lastInterruptPipe = sLastPlaybackInterruptPipe;
	lastInterruptIpcd = sLastPlaybackInterruptIpcd;
	softwareExchanges = sPlaybackSoftwareExchanges;
	hardwareExchanges = sPlaybackHardwareExchanges;
	fallbackExchanges = sPlaybackFallbackExchanges;
	lastExchangeStatus = sLastPlaybackExchangeStatus;
	nonzeroPeriods = sPlaybackNonzeroPeriods;
	lastInspectedCycle = sLastPlaybackInspectedCycle;
	lastNonzeroBytes = sLastPlaybackNonzeroBytes;
	lastChecksum = sLastPlaybackChecksum;
	lastLevels = sLastPlaybackLevels;
	release_spinlock(&sPlaybackLock);
	restore_interrupts(interruptState);

	firmwareTimestampStatus = snapshot_sst_timestamp(&firmwareTimestamp);
	ssp2SnapshotStatus = snapshot_sst_ssp2(&ssp2Snapshot);
	memset(&codecState, 0, sizeof(codecState));
	memset(&codecSnapshot, 0, sizeof(codecSnapshot));
	/*
	    A report is diagnostic and already holds the SST operation lock.
	    Never wait behind the 700 ms combo-jack sequence here, because that
	    would indirectly stop the Media Kit exchange loop. A later report
	    will capture the completed transition.
	*/
	codecSnapshotStatus = acquire_sem_etc(device->codecSemaphore, 1,
		B_RELATIVE_TIMEOUT, 0);
	if (codecSnapshotStatus == B_OK) {
		codecSnapshotStatus = terra_rt5650_snapshot(&device->codec,
			&codecSnapshot);
		codecState = device->codec;
		jackWorkerThread = device->jackWorkerThread;
		jackPollCount = device->jackPollCount;
		jackWorkerStatus = device->jackWorkerStatus;
		release_sem(device->codecSemaphore);
	} else {
		jackWorkerThread = -1;
		jackPollCount = 0;
		jackWorkerStatus = codecSnapshotStatus;
		codecState.resetCheckStatus = codecSnapshotStatus;
		codecState.lastSpeakerSelfTestRestoreStatus = codecSnapshotStatus;
	}
	speakerPathStatus = codecSnapshotStatus;
	if (speakerPathStatus == B_OK) {
		speakerPathStatus = codecState.outputRoute == TERRA_RT5650_OUTPUT_SPEAKER
			? terra_rt5650_check_speaker_path(&codecSnapshot, &speakerPathCheck)
			: B_NOT_ALLOWED;
	}

	written = snprintf(buffer, bufferSize,
		"Terra sound driver\n"
		"driver_build_tag: " TERRA_SOUND_BUILD_TAG "\n"
		"speaker_safety: quarantined=yes diagnostics=disabled legacy_writes=disabled\n"
		"codec: RT5650\n"
		"hid: %s\n"
		"i2c_address: 0x%02" B_PRIx16 "\n"
		"vendor_id: 0x%04" B_PRIx16 "\n"
		"vendor_id1: 0x%04" B_PRIx16 "\n"
		"vendor_id2: 0x%04" B_PRIx16 "\n"
		"codec_confirmed: %s\n"
		"codec_state: initialized=%s playback=%s last_status=0x%08"
			B_PRIx32 " last_register=0x%02" B_PRIx8
			" last_value=0x%04" B_PRIx16 " reset_recoveries=%"
			B_PRIu32 "\n"
		"codec_output: route=%s headphone_amp=%s speaker_amp=%s"
			" headphone_limit_db=-13.5 speaker_limit_db=-6.0\n"
		"codec_policy: automatic_jack_poll=yes poll_ms=250 codec_irq=no"
			" worker=%s polls=%" B_PRIu32 " worker_status=0x%08"
			B_PRIx32 "\n"
		"codec_jack: known=%s present=%s detect_status=0x%08" B_PRIx32
			" detect_value=0x%04" B_PRIx16 " transitions=%" B_PRIu32
			" switch_status=0x%08" B_PRIx32 " prepare=%s"
			" jack_type=%" B_PRIu8 " classification=%s\n"
		"codec_playback_failure: stage=%" B_PRIu8 " status=0x%08"
			B_PRIx32 " register=0x%02" B_PRIx8 " value=0x%04"
			B_PRIx16 "\n"
		"codec_shutdown: pending=%s status=0x%08" B_PRIx32
			" register=0x%02" B_PRIx8 " value=0x%04" B_PRIx16 "\n"
		"codec_reset_check: jd_mismatches=%" B_PRIu32 " status=0x%08"
			B_PRIx32 " i2s1=0x%04"
			B_PRIx16 " pll1=0x%04" B_PRIx16 " dig1=0x%04" B_PRIx16 "\n"
		"codec_speaker_path: status=0x%08" B_PRIx32 " register=0x%02"
			B_PRIx8 " mask=0x%04" B_PRIx16 " expected=0x%04" B_PRIx16
			" actual=0x%04" B_PRIx16 " acoustic_output=unverified\n"
		"codec_self_test_restore: status=0x%08" B_PRIx32 " register=0x%02"
			B_PRIx8 " value=0x%04" B_PRIx16 "\n"
		"codec_speaker_self_test: active=%s count=%" B_PRIu32 " mode=%s"
			" status=0x%08" B_PRIx32 " failure_register=0x%02"
			B_PRIx8 " failure_value=0x%04" B_PRIx16
			" haptic1=0x%04" B_PRIx16 " haptic2=0x%04" B_PRIx16 "\n"
		"codec_register_route: status=0x%08" B_PRIx32
			" hp=0x%04" B_PRIx16 " spk=0x%04" B_PRIx16
			" ad_da=0x%04" B_PRIx16
			" sto_dac=0x%04" B_PRIx16 " a_dac=0x%04" B_PRIx16
			" hpomixl=0x%04" B_PRIx16 " hpomixr=0x%04" B_PRIx16
			" hpo=0x%04" B_PRIx16 " spkmixl=0x%04" B_PRIx16
			" spkmixr=0x%04" B_PRIx16 " spo=0x%04" B_PRIx16
			" clsd=0x%04" B_PRIx16 " clsd_out=0x%04"
			B_PRIx16 " clsd_out1=0x%04" B_PRIx16 "\n"
		"codec_register_digital: dac1=0x%04" B_PRIx16
			" dac_ctrl=0x%04" B_PRIx16 " dmic1=0x%04" B_PRIx16
			" tdm2=0x%04" B_PRIx16 " tdm3=0x%04" B_PRIx16
			" hp_det=0x%04" B_PRIx16 " zcd1=0x%04" B_PRIx16
			" zcd2=0x%04" B_PRIx16 " il_cmd3=0x%04" B_PRIx16 "\n"
		"codec_register_power: dig1=0x%04" B_PRIx16
			" dig2=0x%04" B_PRIx16 " anlg1=0x%04" B_PRIx16
			" anlg2=0x%04" B_PRIx16 " mixer=0x%04" B_PRIx16
			" vol=0x%04" B_PRIx16 "\n"
		"codec_register_serial: i2s1=0x%04" B_PRIx16
			" adda1=0x%04" B_PRIx16 " tdm1=0x%04" B_PRIx16
			" tdm4=0x%04" B_PRIx16 " glb=0x%04" B_PRIx16
			" pll1=0x%04" B_PRIx16 " pll2=0x%04" B_PRIx16
			" asrc1=0x%04" B_PRIx16 " asrc2=0x%04" B_PRIx16
			" asrc4=0x%04" B_PRIx16 "\n"
		"codec_register_analog: depop1=0x%04" B_PRIx16
			" depop2=0x%04" B_PRIx16 " depop3=0x%04" B_PRIx16
			" cp=0x%04" B_PRIx16 " micbias=0x%04" B_PRIx16
			" jd1=0x%04" B_PRIx16 " irq2=0x%04" B_PRIx16
			" gpio1=0x%04" B_PRIx16 " eq2=0x%04" B_PRIx16
			" gen1=0x%04" B_PRIx16
			" gen3=0x%04" B_PRIx16 "\n"
		"codec_register_private: patch3d=0x%04" B_PRIx16
			" patch1c=0x%04" B_PRIx16 " patch20=0x%04" B_PRIx16
			" patch21=0x%04" B_PRIx16 " patch23=0x%04" B_PRIx16
			" patch3a=0x%04" B_PRIx16
			" hp_dcc=0x%04" B_PRIx16 " hp_cal=0x%04" B_PRIx16
			" hp_amp=0x%04" B_PRIx16 "\n"
		"linux_card: chtrt5650\n"
		"codec_dai: rt5645-aif1\n"
		"cpu_dai: ssp2-port\n"
		"backend_format: 48000 Hz stereo S24_LE, 4 slots, 24 bits\n"
		"frontend_format: 48000 Hz stereo S16_LE\n"
		"pcm_transport: Intel SST multi_audio playback\n"
		"pcm_geometry: 4 buffers, 240 frames, 4 bytes per frame\n"
		"multi_audio_buffer_setup: stage=%" B_PRIu32
			" status=0x%08" B_PRIx32 " area_status=0x%08" B_PRIx32
			" map_status=0x%08" B_PRIx32 " team=%" B_PRId32
			" user=0x%016" B_PRIx64 " kernel=0x%016" B_PRIx64 "\n"
		"sst_interrupt: installed=%s irq=%" B_PRId32 "\n"
		"sst_firmware_autoload: attempted=%s status=0x%08" B_PRIx32
			" path=%s\n"
		"sst_pipeline: runtime=%" B_PRIu32 " buffers=%s ssp=%s route=%s"
			" attempted=%s status=0x%08" B_PRIx32 " failure_stage=%"
			B_PRIu32 " setup_us=%" B_PRId64 "\n"
		"sst_stream: allocated=%s running=%s cycle=%" B_PRId32 "\n"
		"sst_alloc_response: status=0x%08" B_PRIx32
			" firmware_result=%" B_PRIu32 "\n"
		"sst_clock: real_time=%" B_PRId64 " frames=%" B_PRId64 "\n"
		"sst_interrupt_counts: period=%" B_PRIu32 " underrun=%" B_PRIu32
			" unknown=%" B_PRIu32 "\n"
		"sst_exchange: software=%" B_PRIu32 " hardware=%" B_PRIu32
			" fallback=%" B_PRIu32 " last_status=0x%08" B_PRIx32 "\n"
		"sst_buffer_data: nonzero_periods=%" B_PRIu32 " last_cycle=%"
			B_PRId32 " nonzero_bytes=%" B_PRIu32 " checksum=0x%08"
			B_PRIx32 "\n"
		"sst_pcm_levels: frames=%" B_PRIu32 " peak_l=%" B_PRIu32
			" peak_r=%" B_PRIu32 " mean_square_l=%" B_PRIu32
			" mean_square_r=%" B_PRIu32 " mean_l=%" B_PRId32
			" mean_r=%" B_PRId32 " nonzero_l=%" B_PRIu32
			" nonzero_r=%" B_PRIu32 " full_scale_l=%" B_PRIu32
			" full_scale_r=%" B_PRIu32 "\n"
		"sst_firmware_timestamp: status=0x%08" B_PRIx32
			" ring_bytes=%" B_PRIu64 " hardware_bytes=%" B_PRIu64
			" frames_decoded=%" B_PRIu64 " bytes_decoded=%" B_PRIu64
			" bytes_copied=%" B_PRIu64 " rate=%" B_PRIu32
			" peak_l=0x%08" B_PRIx32 " peak_r=0x%08" B_PRIx32 "\n"
		"sst_ssp2: status=0x%08" B_PRIx32
			" sscr0=0x%08" B_PRIx32 " sscr1=0x%08" B_PRIx32
			" sssr=0x%08" B_PRIx32 " sspsp=0x%08" B_PRIx32
			" sstsa=0x%08" B_PRIx32 " ssrsa=0x%08" B_PRIx32
			" ssacd=0x%08" B_PRIx32 "\n"
		"sst_last_ipc: status=0x%08" B_PRIx32 " message=0x%02"
			B_PRIx32 " task=%" B_PRIu32 " command=0x%02" B_PRIx32
			" polls=%" B_PRIu32 "\n"
		"sst_last_ipc_registers: ipcx=0x%016" B_PRIx64
			" ipcd=0x%016" B_PRIx64 " mailbox=0x%08" B_PRIx32 "\n"
		"sst_last_interrupt: ipcd=0x%016" B_PRIx64 " message=0x%02"
			B_PRIx32 " command=0x%04" B_PRIx16 " pipe=0x%02"
			B_PRIx8 "\n"
		"firmware_copy: status=0x%08" B_PRIx32 " flags=0x%08"
			B_PRIx32 " selected=%" B_PRIu32 " runtime=%" B_PRIu32 "\n"
		"firmware_copy_block: module=%" B_PRIu32 " block=%" B_PRIu32
			" type=%" B_PRIu32 " offset=0x%08" B_PRIx32
			" size=%" B_PRIu32 "\n"
		"firmware_copy_progress: target=%" B_PRIu32 " copied=%"
			B_PRIu32 " physical=0x%016" B_PRIx64 "\n"
		"firmware_map: status=0x%08" B_PRIx32 " phys=0x%016"
			B_PRIx64 " virt=0x%016" B_PRIx64 " size=%" B_PRIu64
			" page_offset=%" B_PRIu32 " write_virt=0x%016"
			B_PRIx64 "\n"
		"firmware_zero_fill: bytes=%" B_PRIu64 " written=%" B_PRIu64
			" skipped=%" B_PRIu64 "\n"
		"shim_reset: status=0x%08" B_PRIx32 " before=0x%016"
			B_PRIx64 " asserted=0x%016" B_PRIx64 " released=0x%016"
			B_PRIx64 "\n",
		TERRASOUND_CODEC_HID,
		codecState.address,
		codecState.vendor,
		codecState.vendor1,
		codecState.deviceId,
		codecState.confirmed ? "yes" : "no",
		codecState.initialized ? "yes" : "no",
		codecState.playbackEnabled ? "yes" : "no",
		static_cast<uint32>(codecState.lastStatus),
		codecState.lastRegister, codecState.lastValue,
		codecState.resetRecoveryCount,
		codec_output_route_name(codecState.outputRoute),
		codecState.shutdownPending ? "unknown"
			: (codecState.headphoneAmpSequenceStarted ? "active" : "stopped"),
		(codecState.shutdownPending || !codecState.speakerOffVerified) ? "unknown"
			: (codecState.speakerAmpEnabled ? "active" : "stopped"),
		jackWorkerThread >= B_OK ? "running" : "stopped",
		jackPollCount, status_to_report_word(jackWorkerStatus),
		codecState.jackPresentKnown ? "yes" : "no",
		codecState.jackPresent ? "yes" : "no",
		status_to_report_word(codecState.lastJackDetectStatus),
		codecState.lastJackDetectValue,
		codecState.outputSwitchCount,
		status_to_report_word(codecState.lastOutputSwitchStatus),
		codecState.comboJackPrepared ? "complete" : "pending",
		codecState.comboJackType,
		codecState.comboJackPrepared
			? ((codecState.comboJackType == 1
					|| codecState.comboJackType == 2)
				? "headset" : "headphone")
			: "unknown",
		codecState.lastPlaybackFailureStage,
		static_cast<uint32>(codecState.lastPlaybackFailureStatus),
		codecState.lastPlaybackFailureRegister,
		codecState.lastPlaybackFailureValue,
		codecState.shutdownPending ? "yes" : "no",
		status_to_report_word(codecState.lastShutdownStatus),
		codecState.lastShutdownRegister, codecState.lastShutdownValue,
		codecState.jackModeMismatchCount,
		status_to_report_word(codecState.resetCheckStatus), codecState.resetCheckI2s1,
		codecState.resetCheckPll1, codecState.resetCheckDigitalPower1,
		status_to_report_word(speakerPathStatus), speakerPathCheck.reg,
		speakerPathCheck.mask, speakerPathCheck.expected, speakerPathCheck.actual,
		status_to_report_word(codecState.lastSpeakerSelfTestRestoreStatus),
		codecState.lastSpeakerSelfTestRestoreRegister,
		codecState.lastSpeakerSelfTestRestoreValue,
		codecState.speakerSelfTestActive ? "yes" : "no",
		codecState.speakerSelfTestCount,
		codecState.lastSpeakerSelfTestBypassedMixer
			? "mixer-bypass" : "normal",
		status_to_report_word(codecState.lastSpeakerSelfTestStatus),
		codecState.lastSpeakerSelfTestFailureRegister,
		codecState.lastSpeakerSelfTestFailureValue,
		codecState.lastSpeakerSelfTestHaptic1,
		codecState.lastSpeakerSelfTestHaptic2,
		status_to_report_word(codecSnapshotStatus),
		codecSnapshot.headphoneVolume,
		codecSnapshot.speakerVolume,
		codecSnapshot.adDaMixer,
		codecSnapshot.stereoDacMixer,
		codecSnapshot.analogDacSource,
		codecSnapshot.headphoneVolumeMixerLeft,
		codecSnapshot.headphoneVolumeMixerRight,
		codecSnapshot.headphoneOutputMixer,
		codecSnapshot.speakerMixerLeft,
		codecSnapshot.speakerMixerRight,
		codecSnapshot.speakerOutputMixer,
		codecSnapshot.speakerClassDRatio,
		codecSnapshot.speakerClassDOutputControl,
		codecSnapshot.speakerClassDOutputControl1,
		codecSnapshot.dac1DigitalVolume,
		codecSnapshot.dacControl,
		codecSnapshot.dmicControl1,
		codecSnapshot.tdmControl2,
		codecSnapshot.tdmControl3,
		codecSnapshot.headphoneCalibration,
		codecSnapshot.softVolumeZeroCross1,
		codecSnapshot.softVolumeZeroCross2,
		codecSnapshot.inlineCommand3,
		codecSnapshot.digitalPower1,
		codecSnapshot.digitalPower2,
		codecSnapshot.analogPower1,
		codecSnapshot.analogPower2,
		codecSnapshot.mixerPower,
		codecSnapshot.volumePower,
		codecSnapshot.i2s1,
		codecSnapshot.addaClock1,
		codecSnapshot.tdmControl1,
		codecSnapshot.tdmControl4,
		codecSnapshot.globalClock,
		codecSnapshot.pllControl1,
		codecSnapshot.pllControl2,
		codecSnapshot.asrc1,
		codecSnapshot.asrc2,
		codecSnapshot.asrc4,
		codecSnapshot.depopMode1,
		codecSnapshot.depopMode2,
		codecSnapshot.depopMode3,
		codecSnapshot.chargePump,
		codecSnapshot.micBias,
		codecSnapshot.analogJackDetect1,
		codecSnapshot.irqControl2,
		codecSnapshot.gpioControl1,
		codecSnapshot.equalizerControl2,
		codecSnapshot.generalControl1,
		codecSnapshot.generalControl3,
		codecSnapshot.privatePatch3d,
		codecSnapshot.privatePatch1c,
		codecSnapshot.privatePatch20,
		codecSnapshot.privatePatch21,
		codecSnapshot.privatePatch23,
		codecSnapshot.privatePatch3a,
		codecSnapshot.privateHeadphoneDcc,
		codecSnapshot.privateHeadphoneCalibration,
		codecSnapshot.privateHeadphoneAmplifier,
		static_cast<uint32>(sLastMultiBufferSetupStage),
		static_cast<uint32>(sLastMultiBufferSetupStatus),
		status_to_report_word(sLastStreamAreaStatus),
		status_to_report_word(sLastStreamMapStatus),
		sLastStreamAreaTeam, sLastStreamUserVirtual,
		sLastStreamKernelVirtual,
		sSstInterruptInstalled ? "yes" : "no", sSstInterruptLine,
		sFirmwareAutoLoadAttempted ? "yes" : "no",
		status_to_report_word(sFirmwareAutoLoadStatus), sFirmwareAutoLoadPath,
		sSstRuntimeState,
		sMultiAudioBuffersConfigured ? "yes" : "no",
		sSstSspConfigured ? "yes" : "no",
		sSstPlaybackRouted ? "yes" : "no",
		sSstPipelineAttempted ? "yes" : "no",
		static_cast<uint32>(sSstPipelineStatus),
		static_cast<uint32>(sSstPipelineFailureStage),
		sSstPipelineSetupDuration,
		sStreamAllocated ? "yes" : "no",
		sStreamRunning ? "yes" : "no", playbackCycle,
		status_to_report_word(sLastStreamAllocResponseStatus),
		static_cast<uint32>(sLastStreamAllocResponseResult),
		playbackRealTime, playbackFramesCount,
		periodInterrupts, underruns, unknownMessages,
		softwareExchanges, hardwareExchanges, fallbackExchanges,
		static_cast<uint32>(lastExchangeStatus),
		nonzeroPeriods, lastInspectedCycle, lastNonzeroBytes, lastChecksum,
		lastLevels.frames, lastLevels.channel[0].peak,
		lastLevels.channel[1].peak, lastLevels.channel[0].meanSquare,
		lastLevels.channel[1].meanSquare, lastLevels.channel[0].mean,
		lastLevels.channel[1].mean, lastLevels.channel[0].nonzeroSamples,
		lastLevels.channel[1].nonzeroSamples,
		lastLevels.channel[0].fullScaleSamples,
		lastLevels.channel[1].fullScaleSamples,
		status_to_report_word(firmwareTimestampStatus),
		firmwareTimestamp.ringBufferCounter,
		firmwareTimestamp.hardwareCounter,
		firmwareTimestamp.framesDecoded,
		firmwareTimestamp.bytesDecoded,
		firmwareTimestamp.bytesCopied,
		firmwareTimestamp.samplingFrequency,
		firmwareTimestamp.channelPeak[0],
		firmwareTimestamp.channelPeak[1],
		status_to_report_word(ssp2SnapshotStatus),
		ssp2Snapshot.sscr0, ssp2Snapshot.sscr1, ssp2Snapshot.sssr,
		ssp2Snapshot.sspsp, ssp2Snapshot.sstsa, ssp2Snapshot.ssrsa,
		ssp2Snapshot.ssacd,
		static_cast<uint32>(sLastHostIpcStatus),
		sLastHostIpcMessage, sLastHostIpcTask, sLastHostIpcCommand,
		sLastHostIpcPolls, sLastHostIpcIpcxPosted, sLastHostIpcIpcd,
		static_cast<uint32>(sLastHostIpcMboxStatus),
		lastInterruptIpcd, lastInterruptMessage, lastInterruptCommand,
		lastInterruptPipe,
		status_to_report_word(sLastFirmwareCopyStatus),
		sLastFirmwareCopyFlags, sLastFirmwareSelectedBlock,
		sSstRuntimeState,
		sLastFirmwareModuleIndex, sLastFirmwareBlockIndex,
		sLastFirmwareBlockType, sLastFirmwareBlockOffset,
		sLastFirmwareBlockSize,
		sLastFirmwareCopyProgressTarget, sLastFirmwareCopyProgress,
		sLastFirmwareCopyPhysicalAddress,
		status_to_report_word(sLastFirmwareMapStatus),
		sLastFirmwareMapPhysical, sLastFirmwareMapVirtual,
		sLastFirmwareMapSize, sLastFirmwareMapPageOffset,
		sLastFirmwareWriteVirtual,
		sLastFirmwareZeroFillBytes, sLastFirmwareZeroFillWrittenBytes,
		sLastFirmwareZeroFillSkippedBytes,
		status_to_report_word(sLastShimResetStatus),
		sLastShimCsrBeforeReset, sLastShimCsrAsserted,
		sLastShimCsrReleased);

	if (written < 0 || static_cast<size_t>(written) >= bufferSize)
		return B_BUFFER_OVERFLOW;

	/*
	    The multi_audio node is the production control and diagnostic endpoint.
	    Include the resource owner's stored ACPI snapshot here so deployment
	    verification never has to load a second legacy copy of this driver.
	    The owner report does not touch SST MMIO.
	*/
	return terra_sst_lpe_append_report(buffer, bufferSize);
}


static status_t
append_register_block(char* buffer, size_t bufferSize, const char* name,
	phys_addr_t base, size_t byteCount)
{
	area_id area;
	volatile uint32* registers;
	size_t offset;
	size_t wordsToRead;
	int written;

	if (buffer == NULL || bufferSize == 0)
		return B_BAD_VALUE;

	offset = strlen(buffer);
	if (offset >= bufferSize)
		return B_BUFFER_OVERFLOW;

	written = snprintf(buffer + offset, bufferSize - offset,
		"%s:", name);
	if (written < 0 || static_cast<size_t>(written) >= bufferSize - offset)
		return B_BUFFER_OVERFLOW;
	offset += static_cast<size_t>(written);

	area = map_volatile_physical_memory(name, base, byteCount, B_KERNEL_READ_AREA, &registers);
	if (area < B_OK) {
		written = snprintf(buffer + offset, bufferSize - offset,
			" map failed %" B_PRId32 "\n", area);
		if (written < 0 || static_cast<size_t>(written) >= bufferSize - offset)
			return B_BUFFER_OVERFLOW;
		return B_OK;
	}

	wordsToRead = TERRASOUND_REGISTER_SNAPSHOT_WORDS;
	if (wordsToRead > byteCount / sizeof(uint32))
		wordsToRead = byteCount / sizeof(uint32);

	for (size_t i = 0; i < wordsToRead; i++) {
		written = snprintf(buffer + offset, bufferSize - offset,
			" %08" B_PRIx32, registers[i]);
		if (written < 0 || static_cast<size_t>(written) >= bufferSize - offset) {
			delete_area(area);
			return B_BUFFER_OVERFLOW;
		}
		offset += static_cast<size_t>(written);
	}

	delete_area(area);

	written = snprintf(buffer + offset, bufferSize - offset, "\n");
	if (written < 0 || static_cast<size_t>(written) >= bufferSize - offset)
		return B_BUFFER_OVERFLOW;

	return B_OK;
}


static status_t
read_firmware_uint32_le(const uint8* firmware, size_t firmwareSize,
	size_t offset, uint32* value)
{
	const uint8* source;
	addr_t firmwareAddress;
	addr_t sourceAddress;

	if (firmware == NULL || value == NULL)
		return B_BAD_VALUE;

	/*
	    The SST firmware image is little-endian, and Terra is an x86_64
	    Chromebook. Avoid a nested parser-helper chain here: previous KDLs
	    showed faults inside the bounds helper itself, so this function keeps
	    the range check and the read in one small, direct operation.
	*/
	if (sizeof(uint32) > firmwareSize
			|| offset > firmwareSize - sizeof(uint32)) {
		return B_BAD_VALUE;
	}

	firmwareAddress = reinterpret_cast<addr_t>(firmware);
	if (firmwareAddress < TERRA_KERNEL_BASE)
		return B_BAD_ADDRESS;

	if (offset > ~firmwareAddress)
		return B_BAD_ADDRESS;

	sourceAddress = firmwareAddress + offset;
	if (sourceAddress < TERRA_KERNEL_BASE || sourceAddress < firmwareAddress)
		return B_BAD_ADDRESS;
	source = reinterpret_cast<const uint8*>(sourceAddress);

	*value = static_cast<uint32>(source[0])
		| (static_cast<uint32>(source[1]) << 8)
		| (static_cast<uint32>(source[2]) << 16)
		| (static_cast<uint32>(source[3]) << 24);
	return B_OK;
}


static bool
should_copy_firmware_block(uint32 blockType, uint32 copyFlags)
{
	switch (blockType) {
		case TERRA_SST_RAM_IRAM:
			return (copyFlags & TERRA_SST_COPY_FLAG_IRAM) != 0;

		case TERRA_SST_RAM_DRAM:
			return (copyFlags & TERRA_SST_COPY_FLAG_DRAM) != 0;

		case TERRA_SST_RAM_DDR:
			return (copyFlags & TERRA_SST_COPY_FLAG_DDR) != 0;

		default:
			return false;
	}
}


static bool
can_skip_firmware_zero_fill(uint32 blockType)
{
	return blockType == TERRA_SST_RAM_DRAM
		|| blockType == TERRA_SST_RAM_DDR;
}


static status_t
firmware_range_is_all_zero(const uint8* firmware, size_t firmwareSize,
	size_t sourceOffset, uint32 size, bool* allZero)
{
	addr_t firmwareAddress;
	addr_t sourceAddress;
	const uint8* source;

	if (firmware == NULL || allZero == NULL)
		return B_BAD_VALUE;

	*allZero = false;
	if (size > firmwareSize || sourceOffset > firmwareSize - size)
		return B_BAD_VALUE;
	firmwareAddress = reinterpret_cast<addr_t>(firmware);
	if (firmwareAddress < TERRA_KERNEL_BASE
			|| sourceOffset > ~firmwareAddress) {
		return B_BAD_ADDRESS;
	}

	sourceAddress = firmwareAddress + sourceOffset;
	if (sourceAddress < firmwareAddress
			|| static_cast<size_t>(size) > ~sourceAddress) {
		return B_BAD_ADDRESS;
	}
	source = reinterpret_cast<const uint8*>(sourceAddress);

	for (size_t index = 0; index < static_cast<size_t>(size); index++) {
		if (source[index] != 0)
			return B_OK;
	}

	*allZero = true;
	return B_OK;
}


static void
record_firmware_zero_fill(uint32 blockType, uint32 ramOffset, uint32 size,
	uint32 writeSize, size_t sourceOffset)
{
	if (writeSize > size)
		writeSize = size;

	sLastFirmwareZeroFillBytes += static_cast<uint64>(size);
	sLastFirmwareZeroFillWrittenBytes += static_cast<uint64>(writeSize);

	if (writeSize >= size)
		return;

	ramOffset += writeSize;
	sourceOffset += static_cast<size_t>(writeSize);
	size -= writeSize;

	sLastFirmwareZeroFillSkippedBytes += static_cast<uint64>(size);
	sLastFirmwareZeroFillLastType = blockType;
	sLastFirmwareZeroFillLastOffset = ramOffset;
	sLastFirmwareZeroFillLastSize = size;
	sLastFirmwareZeroFillLastFileOffset = static_cast<uint64>(sourceOffset);
}


static status_t
get_firmware_zero_fill_write_size(const uint8* firmware, size_t firmwareSize,
	size_t sourceOffset, uint32 blockType, uint32 ramOffset, uint32 size,
	bool recordRange, bool allowSafePrefix, bool* zeroFill, uint32* writeSize)
{
	bool allZero;
	uint32 safeSize;
	status_t status;

	if (zeroFill == NULL || writeSize == NULL)
		return B_BAD_VALUE;

	*zeroFill = false;
	*writeSize = size;
	if (!can_skip_firmware_zero_fill(blockType) || size == 0)
		return B_OK;

	/*
	    The C202S firmware contains large all-zero DRAM/DDR blocks. Target
	    testing showed that some zero-fill addresses fault when written through
	    Haiku's current SST memory window, even though the bytes themselves have
	    no information content.

	    The first DRAM block 17 prefix, 0x00007120..0x0000a11f, survived
	    page-by-page target writes. The next page starts at 0x0000a120 and is
	    the first confirmed fault window.

	    Combined all-DRAM copying later lost contact even though block 16 and
	    the block 17 safe prefix each survived alone. Keep zero-fill prefix
	    writes explicit in the legacy selected-block diagnostics. This
	    classifier is intentionally excluded from Linux mode because Linux
	    writes every complete firmware dword without inspecting its contents.
	*/
	status = firmware_range_is_all_zero(firmware, firmwareSize, sourceOffset,
		size, &allZero);
	if (status != B_OK)
		return status;

	if (!allZero)
		return B_OK;

	*zeroFill = true;
	safeSize = 0;
	if (allowSafePrefix
			&& blockType == TERRA_SST_RAM_DRAM
			&& ramOffset < TERRA_SST_DRAM_ZERO_FILL_SAFE_END) {
		safeSize = TERRA_SST_DRAM_ZERO_FILL_SAFE_END - ramOffset;
		if (safeSize > size)
			safeSize = size;
	}

	*writeSize = safeSize;
	if (recordRange)
		record_firmware_zero_fill(blockType, ramOffset, size, safeSize,
			sourceOffset);

	return B_OK;
}


static status_t
get_firmware_block_memory(uint32 blockType, phys_addr_t* base, uint32* limit,
	const char** name)
{
	terra_sst_lpe_resource_snapshot snapshot;
	status_t status;

	if (base == NULL || limit == NULL || name == NULL)
		return B_BAD_VALUE;
	*base = 0;
	*limit = 0;
	*name = NULL;

	status = terra_sst_lpe_get_resource_snapshot(&snapshot);
	if (status != B_OK)
		return status;
	if (!snapshot.attached)
		return B_NO_INIT;
	if (snapshot.resourceStatus != B_OK)
		return snapshot.resourceStatus;

	switch (blockType) {
		case TERRA_SST_RAM_IRAM:
			if (TERRA_SST_IRAM_OFFSET > snapshot.lpeSize
					|| TERRA_SST_IRAM_SIZE
						> snapshot.lpeSize - TERRA_SST_IRAM_OFFSET) {
				return B_BAD_DATA;
			}
			*base = snapshot.lpeBase + TERRA_SST_IRAM_OFFSET;
			*limit = TERRA_SST_IRAM_SIZE;
			*name = "terra_sst_iram_copy";
			return B_OK;

		case TERRA_SST_RAM_DRAM:
			if (TERRA_SST_DRAM_OFFSET > snapshot.lpeSize
					|| TERRA_SST_DRAM_SIZE
						> snapshot.lpeSize - TERRA_SST_DRAM_OFFSET) {
				return B_BAD_DATA;
			}
			*base = snapshot.lpeBase + TERRA_SST_DRAM_OFFSET;
			*limit = TERRA_SST_DRAM_SIZE;
			*name = "terra_sst_dram_copy";
			return B_OK;

		case TERRA_SST_RAM_DDR:
			if (snapshot.firmwareSize == 0
					|| snapshot.firmwareSize > 0xffffffffU) {
				return B_BAD_DATA;
			}
			*base = snapshot.firmwareBase;
			*limit = static_cast<uint32>(snapshot.firmwareSize);
			*name = "terra_sst_ddr_copy";
			return B_OK;

		case TERRA_SST_RAM_CUSTOM_INFO:
			*name = "terra_sst_custom_info";
			return B_OK;

		default:
			return B_BAD_VALUE;
	}
}


static status_t
get_firmware_block_mapping(uint32 blockType, volatile uint8** mappedBase,
	size_t* mappedSize)
{
	terra_sst_lpe_resource_snapshot snapshot;
	status_t status;

	if (mappedBase == NULL || mappedSize == NULL)
		return B_BAD_VALUE;
	*mappedBase = NULL;
	*mappedSize = 0;

	status = terra_sst_lpe_get_resource_snapshot(&snapshot);
	if (status != B_OK)
		return status;
	if (!snapshot.attached)
		return B_NO_INIT;
	if (snapshot.resourceStatus != B_OK)
		return snapshot.resourceStatus;
	if (snapshot.mappingStatus != B_OK)
		return snapshot.mappingStatus;

	/*
	    Linux's SST ACPI owner maps IRAM, DRAM, and DDR once during probe.
	    Its firmware plan then stores ctx->{iram,dram,ddr} + ram_offset.
	    The Haiku owner exposes the same stable mapping lifetime here. The
	    sound driver must not create or delete a VM area per firmware block.
	*/
	switch (blockType) {
		case TERRA_SST_RAM_IRAM:
			*mappedBase = snapshot.iram;
			*mappedSize = snapshot.iramSize;
			break;

		case TERRA_SST_RAM_DRAM:
			*mappedBase = snapshot.dram;
			*mappedSize = snapshot.dramSize;
			break;

		case TERRA_SST_RAM_DDR:
			*mappedBase = snapshot.ddr;
			*mappedSize = snapshot.ddrSize;
			break;

		default:
			return B_BAD_VALUE;
	}

	if (*mappedBase == NULL || *mappedSize < sizeof(uint32)
			|| reinterpret_cast<addr_t>(
				const_cast<uint8*>(*mappedBase)) < TERRA_KERNEL_BASE) {
		*mappedBase = NULL;
		*mappedSize = 0;
		return B_BAD_ADDRESS;
	}

	return B_OK;
}


static status_t
validate_firmware_target_range(uint32 blockType, uint32 ramOffset, uint32 size)
{
	phys_addr_t base;
	uint32 limit;
	const char* name;
	status_t status;

	status = get_firmware_block_memory(blockType, &base, &limit, &name);
	if (status != B_OK)
		return status;

	if (blockType == TERRA_SST_RAM_CUSTOM_INFO)
		return B_OK;

	if (ramOffset > limit || size > limit - ramOffset)
		return B_BAD_VALUE;

	return B_OK;
}


static status_t
get_firmware_copy_window(uint32 blockSize, uint32 byteLimit,
	uint32 byteOffset, uint32* windowOffset, uint32* windowSize)
{
	uint32 size;

	if (windowOffset == NULL || windowSize == NULL)
		return B_BAD_VALUE;

	if (byteOffset > blockSize)
		return B_BAD_VALUE;

	if ((byteOffset % sizeof(uint32)) != 0)
		return B_BAD_VALUE;

	size = blockSize - byteOffset;
	if (byteLimit != 0xffffffff && byteLimit < size)
		size = byteLimit;

	*windowOffset = byteOffset;
	*windowSize = size;
	return B_OK;
}


static status_t
get_firmware_mmio_access_size(uint32 payloadSize, uint32* accessSize)
{
	if (accessSize == NULL)
		return B_BAD_VALUE;

	/*
	    Intel SST firmware memory is accessed as 32-bit device memory. Odd
	    payload tails are represented as one final padded dword rather than
	    byte stores, because adjacent SST implementations warn that Intel PCH
	    SRAM controllers may not accept sub-dword MMIO writes.

	    The returned size is the amount of target memory that must be safe to
	    touch. It may be up to three bytes larger than the firmware payload.
	*/
	if (payloadSize > 0xffffffffU - TERRA_SST_MMIO_WORD_MASK)
		return B_BAD_VALUE;

	*accessSize = (payloadSize + TERRA_SST_MMIO_WORD_MASK)
		& ~TERRA_SST_MMIO_WORD_MASK;
	return B_OK;
}


static status_t
validate_firmware_copy_window(uint32 blockType, uint32 ramOffset, uint32 size,
	uint32 byteLimit, uint32 byteOffset)
{
	uint32 windowOffset;
	uint32 windowSize;
	uint32 accessSize;
	status_t status;

	status = get_firmware_copy_window(size, byteLimit, byteOffset,
		&windowOffset, &windowSize);
	if (status != B_OK)
		return status;

	ramOffset += windowOffset;
	if (ramOffset < windowOffset)
		return B_BAD_VALUE;

	size = windowSize;
	status = get_firmware_mmio_access_size(size, &accessSize);
	if (status != B_OK)
		return status;

	return validate_firmware_target_range(blockType, ramOffset, accessSize);
}


static status_t
validate_firmware_write_window(uint32 size)
{
	/*
	    The SST loader writes firmware payloads as 32-bit MMIO words. Linux can
	    represent a short tail as one final padded dword, but that also writes
	    bytes beyond the exact firmware payload extent.

	    During Terra bring-up, keep the hardware path stricter: every actual
	    MMIO write must correspond to a complete firmware dword. If a future
	    payload has a short tail that must be copied, add an explicit operation
	    for that case rather than hiding a target-side overrun in the normal
	    copy path.
	*/
	uint32 accessSize;

	if ((size % TERRA_SST_MMIO_WORD_BYTES) != 0)
		return B_NOT_ALLOWED;

	return get_firmware_mmio_access_size(size, &accessSize);
}


static status_t
validate_dram_safe_access_range(uint32 ramOffset, uint32 size)
{
	uint32 end;

	if (size == 0)
		return B_OK;

	if (ramOffset > 0xffffffffU - size)
		return B_BAD_VALUE;

	end = ramOffset + size;
	for (uint32 i = 0; i < sizeof(kDramFaultWindows)
			/ sizeof(kDramFaultWindows[0]); i++) {
		const terra_sst_ddr_fault_window* window;
		uint32 faultEnd;

		window = &kDramFaultWindows[i];
		if (window->size == 0)
			continue;

		if (window->start > 0xffffffffU - window->size)
			return B_BAD_VALUE;

		faultEnd = window->start + window->size;
		if (ramOffset < faultEnd && window->start < end)
			return B_NOT_ALLOWED;
	}

	return B_OK;
}


static status_t
validate_ddr_safe_access_range(uint32 ramOffset, uint32 size)
{
	uint32 end;

	if (size == 0)
		return B_OK;

	if (ramOffset > 0xffffffffU - size)
		return B_BAD_VALUE;

	end = ramOffset + size;
	for (uint32 i = 0; i < sizeof(kDdrFaultWindows)
			/ sizeof(kDdrFaultWindows[0]); i++) {
		const terra_sst_ddr_fault_window* window;
		uint32 faultEnd;

		window = &kDdrFaultWindows[i];
		if (window->size == 0)
			continue;

		if (window->start > 0xffffffffU - window->size)
			return B_BAD_VALUE;

		faultEnd = window->start + window->size;
		if (ramOffset < faultEnd && window->start < end)
			return B_NOT_ALLOWED;
	}

	return B_OK;
}


static bool
is_known_safe_ddr_write_range(uint32 ramOffset, uint32 accessSize,
	uint32 byteOffset)
{
	if (accessSize == 0)
		return true;

	/*
	    DDR writes are safer when an entire known firmware prefix is copied
	    through one stable mapping. The C202S repeatedly objected to splitting
	    DDR block 1 into separate staged page requests, even though older
	    block-stable tests copied the same block 1 prefix successfully.

	    Keep nonzero byte offsets forbidden for DDR writes until we have a
	    reason to trust that access shape.
	*/
	if (byteOffset != 0)
		return false;

	if (ramOffset > 0xffffffffU - accessSize)
		return false;

	if (ramOffset == TERRA_SST_DDR_BLOCK1_OFFSET
			&& accessSize <= TERRA_SST_DDR_BLOCK1_SAFE_PREFIX_BYTES) {
		return true;
	}

	if (ramOffset == TERRA_SST_DDR_BLOCK18_OFFSET
			&& accessSize <= TERRA_SST_DDR_BLOCK18_SAFE_BYTES) {
		return true;
	}

	return false;
}


static status_t
limit_known_safe_ddr_write_size(uint32 ramOffset, uint32 requestedSize,
	uint32 byteOffset, uint32* writeSize)
{
	if (writeSize == NULL)
		return B_BAD_VALUE;

	*writeSize = requestedSize;
	if (requestedSize == 0)
		return B_OK;

	if (byteOffset != 0)
		return B_NOT_ALLOWED;

	if (ramOffset == TERRA_SST_DDR_BLOCK1_OFFSET) {
		if (requestedSize > TERRA_SST_DDR_BLOCK1_SAFE_PREFIX_BYTES)
			*writeSize = TERRA_SST_DDR_BLOCK1_SAFE_PREFIX_BYTES;
		return B_OK;
	}

	if (ramOffset == TERRA_SST_DDR_BLOCK18_OFFSET) {
		if (requestedSize > TERRA_SST_DDR_BLOCK18_SAFE_BYTES)
			*writeSize = TERRA_SST_DDR_BLOCK18_SAFE_BYTES;
		return B_OK;
	}

	return B_NOT_ALLOWED;
}


static status_t
validate_firmware_mapping(volatile uint8* mappedBase, size_t mappedSize,
	size_t pageOffset)
{
	addr_t virtualAddress;

	if (mappedBase == NULL || mappedSize == 0)
		return B_BAD_ADDRESS;

	if (pageOffset >= mappedSize)
		return B_BAD_ADDRESS;

	virtualAddress = reinterpret_cast<addr_t>(
		const_cast<uint8*>(mappedBase));
	if (virtualAddress < TERRA_KERNEL_BASE)
		return B_BAD_ADDRESS;

	if (mappedSize - pageOffset < sizeof(uint32))
		return B_BAD_ADDRESS;

	return B_OK;
}


static void
complete_firmware_mmio_writes(void)
{
	/*
	    Make earlier device writes visible before reporting completion or a
	    guarded error. The ACPI owner retains the mapping itself for its whole
	    lifetime, matching Linux's devm_ioremap() resource ownership.
	*/
	MemoryBarrier();
}


static void
free_cached_firmware(void)
{
	free(sCachedFirmware);
	sCachedFirmware = NULL;
	sCachedFirmwareSize = 0;
	sSstRuntimeState = TERRA_SST_STATE_EMPTY;
}


static void
add_firmware_plan_totals(uint32 blockType, uint32 blockRamOffset,
	uint32 blockSize)
{
	switch (blockType) {
		case TERRA_SST_RAM_IRAM:
			sLastFirmwarePlanIramBytes += blockSize;
			if (blockRamOffset + blockSize > sLastFirmwarePlanIramEnd)
				sLastFirmwarePlanIramEnd = blockRamOffset + blockSize;
			break;

		case TERRA_SST_RAM_DRAM:
			sLastFirmwarePlanDramBytes += blockSize;
			if (blockRamOffset + blockSize > sLastFirmwarePlanDramEnd)
				sLastFirmwarePlanDramEnd = blockRamOffset + blockSize;
			break;

		case TERRA_SST_RAM_DDR:
			sLastFirmwarePlanDdrBytes += blockSize;
			if (blockRamOffset + blockSize > sLastFirmwarePlanDdrEnd)
				sLastFirmwarePlanDdrEnd = blockRamOffset + blockSize;
			break;

		default:
			break;
	}
}


static status_t
build_sst_firmware_copy_plan(const uint8* firmware, size_t firmwareSize,
	uint32 copyFlags, uint32 selectedBlock, uint32 byteLimit,
	uint32 byteOffset)
{
	uint32 fileSize;
	uint32 moduleCount;
	size_t cursor;
	status_t status;
	bool safeImage;

	if (firmware == NULL)
		return B_BAD_VALUE;

	safeImage = (copyFlags & TERRA_SST_COPY_FLAG_SAFE_IMAGE) != 0;

	sLastFirmwarePlanStatus = B_BUSY;
	sLastFirmwarePlanModules = 0;
	sLastFirmwarePlanBlocks = 0;
	sLastFirmwarePlanSelectedBlocks = 0;
	sLastFirmwarePlanCopyBlocks = 0;
	sLastFirmwarePlanIramBytes = 0;
	sLastFirmwarePlanDramBytes = 0;
	sLastFirmwarePlanDdrBytes = 0;
	sLastFirmwarePlanIramEnd = 0;
	sLastFirmwarePlanDramEnd = 0;
	sLastFirmwarePlanDdrEnd = 0;
	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_SIZE;
	sLastFirmwarePlanFileSize = 0;
	sLastFirmwarePlanModuleCountRaw = 0;
	sLastFirmwarePlanCursor = 0;
	sLastFirmwarePlanModuleIndex = 0xffffffff;
	sLastFirmwarePlanBlockIndex = 0xffffffff;
	sLastFirmwarePlanModuleSize = 0;
	sLastFirmwarePlanModuleBlocks = 0;
	sLastFirmwarePlanBlockType = 0xffffffff;
	sLastFirmwarePlanBlockSize = 0;
	sLastFirmwarePlanBlockOffset = 0xffffffff;
	sFirmwareCopyPlanCount = 0;
	memset(sFirmwareCopyPlan, 0, sizeof(sFirmwareCopyPlan));

	if (firmwareSize != TERRASOUND_EXPECTED_FW_SIZE)
		return B_BAD_VALUE;

	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_HEADER;
	if (firmwareSize < sizeof(terra_sst_fw_header))
		return B_BAD_VALUE;

	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_SIGNATURE;
	if (memcmp(firmware, TERRA_SST_FW_SIGNATURE, 4) != 0)
		return B_BAD_VALUE;

	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_FILE_SIZE;
	status = read_firmware_uint32_le(firmware, firmwareSize, 4, &fileSize);
	if (status != B_OK)
		return status;
	sLastFirmwarePlanFileSize = fileSize;

	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_MODULE_COUNT;
	status = read_firmware_uint32_le(firmware, firmwareSize, 8, &moduleCount);
	if (status != B_OK)
		return status;
	sLastFirmwarePlanModuleCountRaw = moduleCount;
	sLastFirmwarePlanModules = moduleCount;

	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_FILE_SIZE_MATCH;
	if (firmwareSize != static_cast<size_t>(fileSize)
			+ sizeof(terra_sst_fw_header)) {
		return B_BAD_VALUE;
	}

	cursor = sizeof(terra_sst_fw_header);
	for (uint32 moduleIndex = 0; moduleIndex < moduleCount;
			moduleIndex++) {
		uint32 moduleSize;
		uint32 moduleBlocks;
		size_t modulePayloadStart;
		size_t moduleEnd;
		size_t blockCursor;

		sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_MODULE_HEADER;
		sLastFirmwarePlanCursor = cursor;
		sLastFirmwarePlanModuleIndex = moduleIndex;
		sLastFirmwarePlanBlockIndex = 0xffffffff;
		if (sizeof(terra_sst_module_header) > firmwareSize
				|| cursor > firmwareSize
					- sizeof(terra_sst_module_header)) {
			return B_BAD_VALUE;
		}
		modulePayloadStart = cursor + sizeof(terra_sst_module_header);

		status = read_firmware_uint32_le(firmware, firmwareSize,
			cursor + 4, &moduleSize);
		if (status != B_OK)
			return status;
		sLastFirmwarePlanModuleSize = moduleSize;

		status = read_firmware_uint32_le(firmware, firmwareSize,
			cursor + 8, &moduleBlocks);
		if (status != B_OK)
			return status;
		sLastFirmwarePlanModuleBlocks = moduleBlocks;

		sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_MODULE_EXTENT;
		if (moduleSize > firmwareSize
				|| modulePayloadStart > firmwareSize - moduleSize) {
			return B_BAD_VALUE;
		}
		moduleEnd = modulePayloadStart + moduleSize;

		blockCursor = modulePayloadStart;
		for (uint32 blockIndex = 0; blockIndex < moduleBlocks;
				blockIndex++) {
			uint32 blockType;
			uint32 blockSize;
			uint32 blockRamOffset;
			size_t payloadStart;
			size_t payloadEnd;
			bool selected;
			bool copyCandidate;

			sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_BLOCK_HEADER;
			sLastFirmwarePlanCursor = blockCursor;
			sLastFirmwarePlanBlockIndex = blockIndex;
			if (sizeof(terra_sst_block_info) > moduleEnd
					|| blockCursor > moduleEnd
						- sizeof(terra_sst_block_info)) {
				return B_BAD_VALUE;
			}
			payloadStart = blockCursor + sizeof(terra_sst_block_info);

			status = read_firmware_uint32_le(firmware, firmwareSize,
				blockCursor, &blockType);
			if (status != B_OK)
				return status;
			sLastFirmwarePlanBlockType = blockType;

			status = read_firmware_uint32_le(firmware, firmwareSize,
				blockCursor + 4, &blockSize);
			if (status != B_OK)
				return status;
			sLastFirmwarePlanBlockSize = blockSize;

			status = read_firmware_uint32_le(firmware, firmwareSize,
				blockCursor + 8, &blockRamOffset);
			if (status != B_OK)
				return status;
			sLastFirmwarePlanBlockOffset = blockRamOffset;

			sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_BLOCK_EXTENT;
			if (blockSize > moduleEnd
					|| payloadStart > moduleEnd - blockSize) {
				return B_BAD_VALUE;
			}
			payloadEnd = payloadStart + blockSize;

			if (sFirmwareCopyPlanCount >= TERRA_SST_MAX_FIRMWARE_BLOCKS)
				return B_BUFFER_OVERFLOW;

			terra_sst_firmware_plan_entry* planEntry
				= &sFirmwareCopyPlan[sFirmwareCopyPlanCount];
			planEntry->sourceOffset = payloadStart;
			planEntry->moduleIndex = moduleIndex;
			planEntry->blockIndex = blockIndex;
			planEntry->blockType = blockType;
			planEntry->ramOffset = blockRamOffset;
			planEntry->size = blockSize;
			sFirmwareCopyPlanCount++;

			sLastFirmwarePlanBlocks++;
			selected = selectedBlock == 0xffffffff
				|| (safeImage && blockIndex <= selectedBlock)
				|| (!safeImage && blockIndex == selectedBlock);
			if (selected)
				sLastFirmwarePlanSelectedBlocks++;

			sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_TARGET_RANGE;
			status = validate_firmware_target_range(blockType,
				blockRamOffset, blockSize);
			if (status != B_OK)
				return status;

			add_firmware_plan_totals(blockType, blockRamOffset, blockSize);

			copyCandidate = selected
				&& should_copy_firmware_block(blockType, copyFlags);
			if (copyCandidate) {
				sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_COPY_WINDOW;
				status = validate_firmware_copy_window(blockType,
					blockRamOffset, blockSize, byteLimit, byteOffset);
				if (status != B_OK)
					return status;

				sLastFirmwarePlanCopyBlocks++;
			}

			blockCursor = payloadEnd;
		}

		sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_MODULE_END;
		sLastFirmwarePlanCursor = blockCursor;
		if (blockCursor != moduleEnd)
			return B_BAD_VALUE;

		cursor = moduleEnd;
	}

	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_IMAGE_END;
	sLastFirmwarePlanCursor = cursor;
	if (cursor != firmwareSize)
		return B_BAD_VALUE;

	sLastFirmwarePlanStage = TERRA_SST_PLAN_STAGE_DONE;
	sLastFirmwarePlanStatus = B_OK;
	return B_OK;
}


static status_t
copy_firmware_block(const uint8* firmware, size_t firmwareSize,
	size_t sourceOffset, uint32 blockType, uint32 ramOffset, uint32 size,
	uint32 copyFlags, uint32 byteLimit, uint32 byteOffset,
	bool allowZeroFillWrite)
{
	phys_addr_t base;
	phys_addr_t physicalAddress;
	uint32 accessSize;
	uint32 limit;
	const char* name;
	volatile uint8* mappedBase;
	size_t pageOffset;
	size_t mappedSize;
	uint32 copiedBytes;
	uint32 chunkLimit;
	status_t status;
	bool ddrCopy;
	bool linuxLoad;
	bool zeroFill;
	addr_t firmwareAddress;

	if (firmware == NULL)
		return B_BAD_VALUE;
	firmwareAddress = reinterpret_cast<addr_t>(firmware);
	if (firmwareAddress < TERRA_KERNEL_BASE)
		return B_BAD_ADDRESS;

	linuxLoad = (copyFlags & TERRA_SST_COPY_FLAG_LINUX_LOAD) != 0;

	if (!should_copy_firmware_block(blockType, copyFlags))
		return B_OK;

	status = validate_firmware_copy_window(blockType, ramOffset, size,
		byteLimit, byteOffset);
	if (status != B_OK)
		return status;

	if (byteOffset > static_cast<size_t>(-1) - sourceOffset)
		return B_BAD_VALUE;
	sourceOffset += byteOffset;

	if (byteOffset > 0xffffffffU - ramOffset)
		return B_BAD_VALUE;
	ramOffset += byteOffset;

	size -= byteOffset;
	if (byteLimit != 0xffffffff && byteLimit < size)
		size = byteLimit;

	sLastFirmwareCopyProgress = 0;
	sLastFirmwareCopyProgressTarget = size;
	sLastFirmwareCopyPhysicalAddress = 0;

	if (size > firmwareSize || sourceOffset > firmwareSize - size)
		return B_BAD_VALUE;

	if (size == 0)
		return B_OK;

	if (linuxLoad) {
		/*
		    Linux's memcpy32_toio() passes count / 4 to
		    __iowrite32_copy(). That means odd firmware block tails are not
		    copied as a padded final dword. The previous linux-reference build
		    invented that padded write and the target panicked inside the
		    source-word helper. Keep this mode literal: only complete firmware
		    dwords are copied.
		*/
		size &= ~TERRA_SST_MMIO_WORD_MASK;
		sLastFirmwareCopyProgressTarget = size;
		if (size == 0)
			return B_OK;
	}

	zeroFill = false;
	if (!linuxLoad
			&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0) {
		uint32 zeroFillWriteSize;

		status = get_firmware_zero_fill_write_size(firmware, firmwareSize,
			sourceOffset, blockType, ramOffset, size, true,
			allowZeroFillWrite, &zeroFill, &zeroFillWriteSize);
		if (status != B_OK)
			return status;

		if (zeroFill && zeroFillWriteSize == 0) {
			sLastFirmwareCopyProgressTarget = 0;
			sLastFirmwareCopyProgress = 0;
			return B_OK;
		}

		if (zeroFill) {
			size = zeroFillWriteSize;
			sLastFirmwareCopyProgressTarget = size;
		}
	}

	if (!linuxLoad
			&& blockType == TERRA_SST_RAM_DDR
			&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0) {
		status = limit_known_safe_ddr_write_size(ramOffset, size,
			byteOffset, &size);
		if (status != B_OK)
			return status;

		sLastFirmwareCopyProgressTarget = size;
		if (size == 0)
			return B_OK;
	}

	status = get_firmware_mmio_access_size(size, &accessSize);
	if (status != B_OK)
		return status;

	/*
	    Target evidence from build 2026-05-17-no-read-mmio-1:

	        - DRAM block 17, 4 bytes: survived
	        - DRAM block 17, 4096 bytes: survived
	        - DRAM block 17, full 130528 bytes: disconnected the target

	    The first failing DRAM boundary is now isolated at 0x0000a120. Allow
	    larger DRAM copies only when the entire access remains below that
	    boundary. This lets initialized DRAM block 16 and the known-good block
	    17 zero-fill prefix proceed without reopening the crash window.
	*/
	if (!linuxLoad
			&& blockType == TERRA_SST_RAM_DRAM
			&& accessSize > TERRA_SST_DRAM_SAFE_WRITE_WINDOW_BYTES
			&& !zeroFill) {
		uint32 dramEnd;

		if (ramOffset > 0xffffffffU - accessSize)
			return B_BAD_VALUE;

		dramEnd = ramOffset + accessSize;
		if (dramEnd > TERRA_SST_DRAM_ZERO_FILL_SAFE_END)
			return B_NOT_ALLOWED;
	}

	if (!linuxLoad && blockType == TERRA_SST_RAM_DRAM) {
		status = validate_dram_safe_access_range(ramOffset, accessSize);
		if (status != B_OK)
			return status;
	}

	if (!linuxLoad && blockType == TERRA_SST_RAM_DDR) {
		/*
		    Target evidence from build 2026-05-17-block-map-1:

		        copy-ddr 1 103792 0 survived
		        copy-ddr 18 256 0 survived

		    Target evidence from build 2026-05-17-staged-copy-1:

		        stage-ddr 1 4096 0 survived
		        stage-ddr 1 4096 4096 panicked before a report

		    The difference is the access shape. Whole-prefix selected DDR
		    copies use one stable mapping, while split staged page copies
		    repeatedly map and unmap pieces of the same firmware block. Keep
		    only the known-good whole-prefix shapes enabled here.
		*/
		if (!is_known_safe_ddr_write_range(ramOffset, accessSize,
				byteOffset)) {
			return B_NOT_ALLOWED;
		}

		status = validate_ddr_safe_access_range(ramOffset, accessSize);
		if (status != B_OK)
			return status;
	}

	if (!linuxLoad
			&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0) {
		status = validate_firmware_write_window(size);
		if (status != B_OK)
			return status;
	}

	status = get_firmware_block_memory(blockType, &base, &limit, &name);
	if (status != B_OK)
		return status;

	chunkLimit = TERRA_SST_COPY_CHUNK_BYTES;
	ddrCopy = blockType == TERRA_SST_RAM_DDR;
	if (ddrCopy)
		chunkLimit = TERRA_SST_DDR_COPY_CHUNK_BYTES;

	/*
	    Linux uses __iowrite32_copy() for SST firmware payloads. Match that
	    behavior with explicit 32-bit stores instead of a generic memcpy(),
	    because these targets are device memory, not ordinary RAM.

	    Linux mode means Linux firmware-copy semantics: table order and
	    complete 32-bit firmware words only. The companion 808622A8 driver now
	    owns the ACPI resources and supplies stable mapped memory views.

	    An earlier persistent-mapping experiment ran before the driver owned
	    the 808622A8 ACPI node. That was not equivalent to Linux. The current
	    owner maps IRAM, DRAM, and DDR once during its successful ACPI attach,
	    which gives this copy loop the same pointer lifetime as Linux's
	    ctx->{iram,dram,ddr} fields.
	*/
	physicalAddress = base + ramOffset;
	if (physicalAddress < base)
		return B_BAD_VALUE;
	sLastFirmwareCopyPhysicalAddress = static_cast<uint64>(physicalAddress);

	status = get_firmware_block_mapping(blockType, &mappedBase, &mappedSize);
	if (status != B_OK) {
		sLastFirmwareMapStatus = status;
		return status;
	}

	pageOffset = static_cast<size_t>(ramOffset);
	if (pageOffset > mappedSize
			|| static_cast<size_t>(accessSize) > mappedSize - pageOffset) {
		sLastFirmwareMapStatus = B_BAD_ADDRESS;
		return B_BAD_ADDRESS;
	}

	sLastFirmwareMapPhysical = static_cast<uint64>(base);
	sLastFirmwareMapSize = static_cast<uint64>(mappedSize);
	sLastFirmwareMapPageOffset = static_cast<uint32>(pageOffset);
	sLastFirmwareMapVirtual = reinterpret_cast<addr_t>(
		const_cast<uint8*>(mappedBase));

	status = validate_firmware_mapping(mappedBase, mappedSize, pageOffset);
	if (status != B_OK) {
		sLastFirmwareMapStatus = status;
		return status;
	}
	sLastFirmwareMapStatus = B_OK;

	copiedBytes = 0;
	while (copiedBytes < size) {
		uint32 chunkSize;

		chunkSize = size - copiedBytes;
		if (chunkSize > chunkLimit)
			chunkSize = chunkLimit;

		physicalAddress = base + ramOffset + copiedBytes;
		sLastFirmwareCopyPhysicalAddress =
			static_cast<uint64>(physicalAddress);

		if ((copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) != 0) {
			copiedBytes += chunkSize;
			sLastFirmwareCopyProgress = copiedBytes;
			continue;
		}

		for (uint32 chunkOffset = 0; chunkOffset < chunkSize;) {
			uint32 payloadBytes;
			uint32 blockByteOffset;
			size_t mappedWriteOffset;
			size_t sourceReadOffset;
			const uint8* source;
			addr_t sourceAddress;
			volatile uint32* target;
			uint32 value;

			payloadBytes = chunkSize - chunkOffset;
			if (payloadBytes > TERRA_SST_MMIO_WORD_BYTES)
				payloadBytes = TERRA_SST_MMIO_WORD_BYTES;

			blockByteOffset = copiedBytes + chunkOffset;
			sLastFirmwareCopyProgress = blockByteOffset;
			sLastFirmwareCopyPhysicalAddress =
				physicalAddress + chunkOffset;

			if (payloadBytes > accessSize
					|| blockByteOffset > accessSize - payloadBytes) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				complete_firmware_mmio_writes();
				return B_BAD_ADDRESS;
			}

			if (static_cast<size_t>(blockByteOffset) > mappedSize
					|| pageOffset
						> mappedSize
							- static_cast<size_t>(blockByteOffset)) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				complete_firmware_mmio_writes();
				return B_BAD_ADDRESS;
			}
			mappedWriteOffset = pageOffset + blockByteOffset;
			if (mappedWriteOffset > mappedSize - sizeof(uint32)) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				complete_firmware_mmio_writes();
				return B_BAD_ADDRESS;
			}

			if ((mappedWriteOffset % sizeof(uint32)) != 0) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				complete_firmware_mmio_writes();
				return B_BAD_ADDRESS;
			}

			/*
			    Linux forms the destination directly from its stable __iomem
			    base plus the validated block offset. Do the same here. The
			    former output-parameter helper was the top driver frame in the
			    latest KDL and added no ownership guarantee.
			*/
			target = static_cast<volatile uint32*>(
				// Alignment is checked above; retain the void bridge for GCC -Wcast-align.
				static_cast<volatile void*>( // NOLINT(bugprone-casting-through-void)
					mappedBase + mappedWriteOffset));
			sLastFirmwareWriteVirtual = reinterpret_cast<addr_t>(
				const_cast<uint32*>(target));

			/*
			    The complete block range was checked before the first hardware
			    write. Keep the hardware-copy loop as close to Linux's
			    __iowrite32_copy() model as possible: read a complete dword
			    from the validated kernel-owned image and write the target word.

			    Do not use read_uint32_le_padded() here. It exists for short
			    mailbox payloads, but firmware memory copies must never invent
			    bytes past the firmware block. Linux passes count / 4 to the
			    low-level I/O copy helper, so odd tails are simply not written.
			*/
			if (payloadBytes != TERRA_SST_MMIO_WORD_BYTES) {
				sLastFirmwareMapStatus = B_BAD_VALUE;
				complete_firmware_mmio_writes();
				return B_BAD_VALUE;
			}

			sourceReadOffset = sourceOffset
				+ static_cast<size_t>(blockByteOffset);
			if (sourceReadOffset < sourceOffset
					|| sourceReadOffset > firmwareSize
					|| static_cast<size_t>(payloadBytes)
						> firmwareSize - sourceReadOffset) {
				sLastFirmwareMapStatus = B_BAD_VALUE;
				complete_firmware_mmio_writes();
				return B_BAD_VALUE;
			}

			if (sourceReadOffset > ~firmwareAddress) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				complete_firmware_mmio_writes();
				return B_BAD_ADDRESS;
			}
			sourceAddress = firmwareAddress + sourceReadOffset;
			if (sourceAddress < TERRA_KERNEL_BASE
					|| sourceAddress < firmwareAddress) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				complete_firmware_mmio_writes();
				return B_BAD_ADDRESS;
			}
			source = reinterpret_cast<const uint8*>(sourceAddress);

			value = static_cast<uint32>(source[0])
				| (static_cast<uint32>(source[1]) << 8)
				| (static_cast<uint32>(source[2]) << 16)
				| (static_cast<uint32>(source[3]) << 24);

			*target = value;
			sLastFirmwareCopyProgress = blockByteOffset + payloadBytes;
			sLastFirmwareCopyPhysicalAddress =
				physicalAddress + chunkOffset + payloadBytes;
			chunkOffset += payloadBytes;
		}

		copiedBytes += chunkSize;
		if (ddrCopy && TERRA_SST_DDR_COPY_PAUSE_US > 0)
			snooze(TERRA_SST_DDR_COPY_PAUSE_US);
	}

	complete_firmware_mmio_writes();

	return B_OK;
}


static status_t
reset_sst_dsp_for_firmware_copy(void)
{
	volatile uint8* shim;
	volatile uint64* csr;
	status_t status;
	uint64 value;

	/* No MMIO, stall, or firmware clock change until analog shutdown succeeds. */
	status = stop_codec_playback_serialized(sResetCodecDevice);
	if (status != B_OK) {
		sLastShimResetStatus = status;
		return status;
	}

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastShimResetStatus = status;
		return status;
	}

	csr = sst_mmio64(shim, TERRA_SST_SHIM_CSR);

	value = *csr;
	sLastShimCsrBeforeReset = value;

	/*
	    Linux resets the SST DSP before copying firmware. The CSR bits are:

	        bit 0: LPE reset
	        bit 1: reset vector select
	        bit 2: run stall

	    This sequence asserts all three bits, then releases only the reset bit
	    while leaving the DSP stalled for firmware loading.
	*/
	value |= TERRA_SST_CSR_LPE_RESET | TERRA_SST_CSR_RESET_VECTOR
		| TERRA_SST_CSR_RUNSTALL;
	/* A failed readback cannot leave a reset DSP advertised as running. */
	sSstRuntimeState = TERRA_SST_STATE_RESET;
	*csr = value;
	snooze(10);
	sLastShimCsrAsserted = *csr;

	value = sLastShimCsrAsserted & ~TERRA_SST_CSR_LPE_RESET;
	*csr = value;
	snooze(10);
	sLastShimCsrReleased = *csr;

	if ((sLastShimCsrReleased & TERRA_SST_CSR_RUNSTALL) == 0
			|| (sLastShimCsrReleased & TERRA_SST_CSR_LPE_RESET) != 0) {
		sLastShimResetStatus = B_ERROR;
		return B_ERROR;
	}

	/*
	    A successfully stalled DSP can no longer fetch the diagnostic PCM
	    buffer. Clear the software stream state here, after the hardware has
	    reached that safe point. The area itself is retained and reused so an
	    allocation retry can never free memory still visible to the DSP.
	*/
	sStreamAllocated = false;
	sStreamRunning = false;
	sSstSspConfigured = false;
	sSstPlaybackRouted = false;
	sSstPipelineAttempted = false;
	sSstPipelineStatus = B_NO_INIT;
	sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_NONE;
	sSstPipelineSetupDuration = 0;
	sLastShimResetStatus = B_OK;
	dprintf(DRIVER_NAME ": SHIM reset before firmware copy: before=%"
		B_PRIx64 " asserted=%" B_PRIx64 " released=%" B_PRIx64 "\n",
		sLastShimCsrBeforeReset, sLastShimCsrAsserted,
		sLastShimCsrReleased);

	return B_OK;
}


static status_t
write_sst_dccm_config(void)
{
	volatile uint8* dram;
	volatile uint32* ddrBase;
	volatile uint32* feature;
	phys_addr_t firmwareBase;
	status_t status;
	uint32 featureValue;

	status = get_lpe_resource_physical_address(0, 1, true, &firmwareBase);
	if (status != B_OK || firmwareBase > 0xffffffffU) {
		sLastDccmConfigStatus = status != B_OK ? status : B_BAD_DATA;
		return sLastDccmConfigStatus;
	}

	status = get_lpe_resource_mapping(TERRA_SST_DRAM_OFFSET,
		B_PAGE_SIZE, &dram);
	if (status != B_OK) {
		sLastDccmConfigStatus = status;
		return status;
	}

	ddrBase = sst_mmio32(dram, TERRA_SST_DCCM_DDR_BASE_OFFSET);
	feature = sst_mmio32(dram, TERRA_SST_DCCM_FEATURE_BASE_OFFSET);

	*ddrBase = static_cast<uint32>(firmwareBase);
	featureValue = 1 << TERRA_SST_DCCM_BSS_RESET_BIT;
	*feature = featureValue;

	sLastDccmDdrBase = *ddrBase;
	sLastDccmFeature = *feature;

	sLastDccmConfigStatus = B_OK;
	return B_OK;
}


static uint64
build_sst_ipc_header(uint32 ipcMessage, uint32 taskId, uint32 privateId,
	uint32 payloadLength, bool responseRequired)
{
	uint64 header;

	/*
	    Linux's ipc_header_mrfld bitfield layout is little-endian. Build the
	    same 64-bit value with shifts so the command format is obvious:

	        low 32 bits : mailbox payload length
	        high byte   : IPC message ID
	        next nibble : SST task ID
	        next nibble : private driver ID
	        top bits    : response, large, done, busy
	*/
	header = payloadLength;
	header |= (static_cast<uint64>(ipcMessage & 0xff)) << TERRA_SST_IPC_MSG_ID_SHIFT;
	header |= (static_cast<uint64>(taskId & 0x0f)) << TERRA_SST_IPC_TASK_ID_SHIFT;
	header |= (static_cast<uint64>(privateId & 0x0f)) << TERRA_SST_IPC_DRV_ID_SHIFT;
	if (responseRequired)
		header |= TERRA_SST_IPC_RESPONSE_REQUIRED;
	header |= TERRA_SST_IPC_LARGE;
	header |= TERRA_SST_IPC_BUSY;
	return header;
}


static status_t
sst_ipc_response_status(uint64 header, uint32 expectedMessageId)
{
	uint32 driverId = static_cast<uint32>(
		(header >> TERRA_SST_IPC_DRV_ID_SHIFT) & 0x0f);
	uint32 messageId = static_cast<uint32>(
		(header >> TERRA_SST_IPC_MSG_ID_SHIFT) & 0xff);
	uint32 result = static_cast<uint32>(
		(header & TERRA_SST_IPC_RESULT_MASK) >> TERRA_SST_IPC_RESULT_SHIFT);

	/*
	    R52 wakes a blocked command only when both the private driver ID and
	    IPC message ID match the request. Requiring the exact message ID here
	    prevents a delayed SET_PARAMS reply from satisfying a later CMD wait,
	    or the reverse.
	*/
	if (driverId != TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC
			|| messageId != expectedMessageId) {
		return B_BAD_VALUE;
	}

	return result == 0 ? B_OK : B_ERROR;
}


static status_t
sst_alloc_response_status(uint64 header, const uint32* words,
	size_t wordCapacity, uint16* firmwareResult)
{
	terra_sst_alloc_stream_type_response response;
	uint32 payloadBytes;

	if (words == NULL
			|| wordCapacity < (sizeof(response) + sizeof(words[0]) - 1)
				/ sizeof(words[0])
			|| firmwareResult == NULL) {
		return B_BAD_VALUE;
	}

	/*
	    A successful short reply has no allocation payload. When firmware
	    sends the normal large reply, R52 additionally checks the result in
	    snd_sst_alloc_response.str_type. That result occupies bytes 6 and 7,
	    which are the upper half of the second mailbox word.
	*/
	*firmwareResult = 0;
	if ((header & TERRA_SST_IPC_LARGE) == 0)
		return B_OK;

	payloadBytes = static_cast<uint32>(
		header & TERRA_SST_IPC_PAYLOAD_LENGTH_MASK);
	if (payloadBytes < sizeof(response))
		return B_BAD_DATA;

	memcpy(&response, words, sizeof(response));
	*firmwareResult = response.result;
	return *firmwareResult == 0 ? B_OK : B_ERROR;
}


static status_t
read_sst_response_mailbox(volatile const uint32* mailbox, uint64 header,
	uint32* words, size_t wordCapacity)
{
	uint32 payloadBytes;
	size_t wordCount;

	if (mailbox == NULL || words == NULL || wordCapacity == 0)
		return B_BAD_VALUE;

	memset(words, 0, wordCapacity * sizeof(words[0]));
	if ((header & TERRA_SST_IPC_LARGE) == 0)
		return B_OK;

	payloadBytes = static_cast<uint32>(
		header & TERRA_SST_IPC_PAYLOAD_LENGTH_MASK);
	if (payloadBytes > TERRA_SST_MBOX_SIZE - TERRA_SST_MBOX_RECV_OFFSET)
		return B_BAD_VALUE;

	wordCount = (payloadBytes + sizeof(uint32) - 1) / sizeof(uint32);
	if (wordCount > wordCapacity)
		wordCount = wordCapacity;

	mailbox += kSstMailboxReceiveWordOffset;
	for (size_t i = 0; i < wordCount; i++)
		words[i] = mailbox[i];

	return B_OK;
}


static status_t
validate_sst_firmware_init_message(volatile const uint32* mailbox,
	uint64 header)
{
	volatile const uint32* receiveMailbox;
	uint32 driverId;
	uint32 messageId;
	uint32 payloadBytes;
	uint32 commandWord;
	uint32 initResultWord;
	uint16 commandId;
	uint16 commandPayloadBytes;

	if (mailbox == NULL || (header & TERRA_SST_IPC_LARGE) == 0)
		return B_BAD_VALUE;

	driverId = static_cast<uint32>(
		(header >> TERRA_SST_IPC_DRV_ID_SHIFT) & 0x0f);
	messageId = static_cast<uint32>(
		(header >> TERRA_SST_IPC_MSG_ID_SHIFT) & 0xff);
	if (driverId != 0 || messageId != TERRA_SST_IPC_CMD)
		return B_BAD_VALUE;

	payloadBytes = static_cast<uint32>(
		header & TERRA_SST_IPC_PAYLOAD_LENGTH_MASK);
	if (payloadBytes < sizeof(terra_sst_ipc_dsp_header)
			+ sizeof(terra_sst_ipc_fw_init)
			|| payloadBytes > TERRA_SST_MBOX_SIZE
				- TERRA_SST_MBOX_RECV_OFFSET) {
		return B_BAD_VALUE;
	}

	receiveMailbox = mailbox
		+ (kSstMailboxReceiveWordOffset);
	commandWord = receiveMailbox[1];
	commandId = static_cast<uint16>(commandWord & 0xffff);
	commandPayloadBytes = static_cast<uint16>(commandWord >> 16);
	if (commandId != TERRA_SST_IPC_IA_FW_INIT_COMPLETE_MRFLD
			|| (commandPayloadBytes != 0
				&& (commandPayloadBytes < sizeof(terra_sst_ipc_fw_init)
					|| commandPayloadBytes > payloadBytes
						- sizeof(terra_sst_ipc_dsp_header)))) {
		return B_BAD_VALUE;
	}

	initResultWord = receiveMailbox[
		(sizeof(terra_sst_ipc_dsp_header)
			+ sizeof(terra_sst_fw_version)
			+ sizeof(terra_sst_fw_build_info)) / sizeof(uint32)];
	return (initResultWord & 0xffff) == 0 ? B_OK : B_ERROR;
}


static void
fill_sst_dsp_header(terra_sst_ipc_dsp_header* header, uint16 commandId,
	uint8 pipeId, uint16 payloadLength)
{
	if (header == NULL)
		return;

	/*
	    This header is sent as bytes to the DSP mailbox. Encode all eight
	    bytes explicitly in wire order, including both bytes of each 16-bit
	    field, so serialization does not rely on packed-field object access.
	*/
	uint8* bytes = reinterpret_cast<uint8*>(header);
	bytes[0] = 0xff;
	bytes[1] = pipeId;
	bytes[2] = 0;
	bytes[3] = 0;
	bytes[4] = static_cast<uint8>(commandId & 0xff);
	bytes[5] = static_cast<uint8>(commandId >> 8);
	bytes[6] = static_cast<uint8>(payloadLength & 0xff);
	bytes[7] = static_cast<uint8>(payloadLength >> 8);
}


static void
ack_sst_dsp_to_host_ipc(volatile uint8* shim, uint64 ipcValue,
	uint64 imrxValue, uint64* ackIsrx, uint64* ackIpcd, uint64* ackImrx,
	uint64* postAckIsrx, uint64* postAckIpcd)
{
	uint64 value;

	if (shim == NULL || ackIsrx == NULL || ackIpcd == NULL
			|| ackImrx == NULL || postAckIsrx == NULL
			|| postAckIpcd == NULL) {
		return;
	}

	/*
	    Linux acknowledges DSP-to-host IPC by clearing the SHIM interrupt,
	    turning IPCD busy into done, setting ACK success in the low payload,
	    and unmasking the busy interrupt for the next message.

	    Synchronous setup commands run before the period interrupt handler is
	    active. Keep the busy interrupt masked and poll/ack manually so their
	    replies cannot turn into an unhandled interrupt storm.
	*/
	*ackIsrx = *sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
	value = *ackIsrx | TERRA_SST_ISRX_BUSY_INTERRUPT;
	*sst_mmio64(shim, TERRA_SST_SHIM_ISRX) = value;

	/* Ensure ISRX write is visible before updating IPCD. */
	MemoryBarrier();

	*ackIpcd = ipcValue;
	*ackIpcd &= ~TERRA_SST_IPC_BUSY;
	*ackIpcd |= TERRA_SST_IPC_DONE;
	*ackIpcd &= 0xffffffff00000000ULL;
	*ackIpcd |= TERRA_SST_IPC_ACK_SUCCESS;
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCD) = *ackIpcd;

	/* Ensure IPCD write is visible before potential interrupt mask change. */
	MemoryBarrier();

	*ackImrx = imrxValue | TERRA_SST_ISRX_BUSY_INTERRUPT;
	*sst_mmio64(shim, TERRA_SST_SHIM_IMRX) = *ackImrx;

	/*
	    Linux returns from intel_sst_clear_intr_mrfld() immediately after these
	    writes. The former diagnostic path slept for 100 ms before every
	    post-ack snapshot. A normal playback route uses enough synchronous
	    commands for those sleeps to consume the complete one-second producer
	    window before DMA starts. The barrier above is the ordering guarantee;
	    no hardware settling delay is part of this IPC acknowledgement.
	*/
	*postAckIsrx = *sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
	*postAckIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
}


static void
mask_sst_busy_interrupt(volatile uint8* shim)
{
	uint64 imrx;

	if (shim == NULL)
		return;

	imrx = *sst_mmio64(shim, TERRA_SST_SHIM_IMRX);
	imrx |= TERRA_SST_ISRX_BUSY_INTERRUPT;
	*sst_mmio64(shim, TERRA_SST_SHIM_IMRX) = imrx;
}


static void
unmask_sst_busy_interrupt(volatile uint8* shim)
{
	uint64 imrx;

	if (shim == NULL)
		return;

	imrx = *sst_mmio64(shim, TERRA_SST_SHIM_IMRX);
	imrx &= ~TERRA_SST_ISRX_BUSY_INTERRUPT;
	*sst_mmio64(shim, TERRA_SST_SHIM_IMRX) = imrx;
	MemoryBarrier();
}


/*
    Interrupt acknowledgement

    This is the interrupt-safe form of ack_sst_dsp_to_host_ipc(). It mirrors
    intel_sst_clear_intr_mrfld(): mask the busy source while inspecting the
    message, clear ISRX, turn IPCD busy into done with a successful low
    payload, then unmask the source. It must never sleep or allocate memory.
*/
static void
ack_sst_dsp_to_host_interrupt(uint64 ipcValue)
{
	uint64 imrx;
	uint64 acknowledgement;

	imrx = *sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_IMRX);
	imrx |= TERRA_SST_ISRX_BUSY_INTERRUPT;
	*sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_IMRX) = imrx;

	*sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_ISRX)
		= TERRA_SST_ISRX_BUSY_INTERRUPT;
	MemoryBarrier();

	acknowledgement = ipcValue;
	acknowledgement &= ~TERRA_SST_IPC_BUSY;
	acknowledgement |= TERRA_SST_IPC_DONE;
	acknowledgement &= 0xffffffff00000000ULL;
	acknowledgement |= TERRA_SST_IPC_ACK_SUCCESS;
	*sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_IPCD) = acknowledgement;
	MemoryBarrier();

	imrx &= ~TERRA_SST_ISRX_BUSY_INTERRUPT;
	*sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_IMRX) = imrx;
}


static void
reset_playback_interrupt_state(void)
{
	cpu_status interruptState;
	int32 semaphoreCount;

	interruptState = disable_interrupts();
	acquire_spinlock(&sPlaybackLock);
	/*
	    Haiku reports the buffer which is currently playing. SST begins at
	    buffer zero, so the first period interrupt advances the current buffer
	    to one. Keep the frame counter monotonic because MultiAudioNode uses it
	    to discipline the physical output time source. Resetting it while the
	    node remains alive makes TimeComputer perform unsigned subtraction
	    across the old and new frame bases.

	    Pipeline IPC can keep the exchange thread busy for much longer than one
	    period. Account for that real-time gap before switching the cycle origin
	    to hardware buffer zero.
	*/
	advance_software_playback_clock_locked(system_time());
	sPlaybackBufferCycle = 0;
	sLastPlaybackReportedCycle = -1;
	sPlaybackFaultStatus = B_OK;
	release_spinlock(&sPlaybackLock);
	restore_interrupts(interruptState);

	/*
	    A diagnostic start may have accumulated period notifications before
	    Media Server entered buffer_exchange(). Discard those stale wakeups so
	    the first returned cycle always corresponds to a new DSP period.
	*/
	if (sPlaybackReadySemaphore < B_OK)
		return;

	while (get_sem_count(sPlaybackReadySemaphore, &semaphoreCount) == B_OK
			&& semaphoreCount > 0) {
		if (acquire_sem_etc(sPlaybackReadySemaphore, 1,
				B_RELATIVE_TIMEOUT, 0) != B_OK) {
			break;
		}
	}
}


static int32
terra_sst_interrupt_handler(void* cookie)
{
	uint64 isrx;
	uint64 ipcd;
	uint64 ipcx;
	uint32 payloadBytes;
	uint32 firstWord;
	uint32 secondWord;
	uint32 driverId;
	uint32 messageId;
	uint16 commandId = 0xffff;
	uint8 pipeId = 0xff;
	bool wakePlayback = false;
	bool handled = false;
	bigtime_t now;

	(void)cookie;

	if (sSstInterruptShim == NULL)
		return B_UNHANDLED_INTERRUPT;

	isrx = *sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_ISRX);
	if ((isrx & (TERRA_SST_ISRX_DONE_INTERRUPT
			| TERRA_SST_ISRX_BUSY_INTERRUPT)) == 0) {
		return B_UNHANDLED_INTERRUPT;
	}

	/*
	    A done interrupt means the DSP accepted the host-to-DSP mailbox. Clear
	    the done bit in IPCX before acknowledging ISRX so the next command can
	    use the mailbox.
	*/
	if ((isrx & TERRA_SST_ISRX_DONE_INTERRUPT) != 0) {
		ipcx = *sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_IPCX);
		ipcx &= ~TERRA_SST_IPC_DONE;
		*sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_IPCX) = ipcx;
		*sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_ISRX)
			= TERRA_SST_ISRX_DONE_INTERRUPT;
		handled = true;
	}

	if ((isrx & TERRA_SST_ISRX_BUSY_INTERRUPT) == 0)
		return handled ? B_HANDLED_INTERRUPT : B_UNHANDLED_INTERRUPT;

	ipcd = *sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_IPCD);
	if ((ipcd & TERRA_SST_IPC_BUSY) == 0) {
		/*
		    ISRX can remain asserted briefly after firmware clears IPCD.
		    Acknowledge that stale source so a shared level-triggered IRQ
		    cannot spin forever without an actionable mailbox message.
		*/
		*sst_mmio64(sSstInterruptShim, TERRA_SST_SHIM_ISRX)
			= TERRA_SST_ISRX_BUSY_INTERRUPT;
		return B_HANDLED_INTERRUPT;
	}

	/*
	    Linux copies large DSP messages from the receive mailbox while busy is
	    masked. Terra period and underrun events contain the normal eight-byte
	    DSP header there. Accept the documented short form as a fallback so a
	    firmware revision cannot turn an otherwise valid event into an IRQ
	    storm.
	*/
	mask_sst_busy_interrupt(sSstInterruptShim);
	payloadBytes = static_cast<uint32>(
		ipcd & TERRA_SST_IPC_PAYLOAD_LENGTH_MASK);
	if ((ipcd & TERRA_SST_IPC_LARGE) != 0
			&& sSstInterruptMailbox != NULL
			&& payloadBytes >= sizeof(terra_sst_ipc_dsp_header)
			&& payloadBytes <= TERRA_SST_MBOX_SIZE
				- TERRA_SST_MBOX_RECV_OFFSET) {
		volatile const uint32* receiveMailbox = sSstInterruptMailbox
			+ kSstMailboxReceiveWordOffset;
		firstWord = receiveMailbox[0];
		secondWord = receiveMailbox[1];
		pipeId = static_cast<uint8>((firstWord >> 8) & 0xff);
		commandId = static_cast<uint16>(secondWord & 0xffff);
	} else if ((ipcd & TERRA_SST_IPC_LARGE) == 0) {
		firstWord = static_cast<uint32>(
			ipcd & TERRA_SST_IPC_PAYLOAD_LENGTH_MASK);
		commandId = static_cast<uint16>(firstWord & 0xffff);
		pipeId = static_cast<uint8>((firstWord >> 16) & 0xff);
	}

	driverId = static_cast<uint32>(
		(ipcd >> TERRA_SST_IPC_DRV_ID_SHIFT) & 0x0f);
	messageId = static_cast<uint32>(
		(ipcd >> TERRA_SST_IPC_MSG_ID_SHIFT) & 0xff);

	acquire_spinlock(&sPlaybackLock);
	sLastPlaybackInterruptIpcd = ipcd;
	sLastPlaybackInterruptMessage = messageId;
	sLastPlaybackInterruptCommand = commandId;
	sLastPlaybackInterruptPipe = pipeId;
	if (driverId == 0 && pipeId == TERRA_SST_PIPE_MEDIA1_IN
			&& commandId == TERRA_SST_IPC_PERIOD_ELAPSED_MRFLD) {
		now = system_time();
		sPlaybackBufferCycle++;
		if (sPlaybackBufferCycle
				>= static_cast<int32>(TERRA_SST_TEST_PCM_PERIOD_COUNT)) {
			sPlaybackBufferCycle = 0;
		}
		sPlaybackRealTime = now;
		sPlaybackFramesCount += static_cast<bigtime_t>(
			TERRA_SST_TEST_PCM_PERIOD_FRAMES);
		sPlaybackPeriodInterrupts++;
		wakePlayback = true;
	} else if (driverId == 0 && pipeId == TERRA_SST_PIPE_MEDIA1_IN
			&& commandId == TERRA_SST_IPC_BUFFER_UNDERRUN_MRFLD) {
		sPlaybackFaultStatus = B_DEV_NOT_READY;
		sPlaybackUnderruns++;
		wakePlayback = true;
	} else {
		sPlaybackUnknownMessages++;
	}
	release_spinlock(&sPlaybackLock);

	ack_sst_dsp_to_host_interrupt(ipcd);

	if (wakePlayback && sPlaybackReadySemaphore >= B_OK) {
		release_sem_etc(sPlaybackReadySemaphore, 1, B_DO_NOT_RESCHEDULE);
		return B_INVOKE_SCHEDULER;
	}

	return B_HANDLED_INTERRUPT;
}


static status_t
validate_owned_lpe_resources(terra_sst_lpe_resource_snapshot* _snapshot)
{
	terra_sst_lpe_resource_snapshot snapshot;
	status_t status;

	status = terra_sst_lpe_get_resource_snapshot(&snapshot);
	if (status != B_OK)
		return status;
	if (!snapshot.attached || snapshot.resourceStatus != B_OK
			|| snapshot.mappingStatus != B_OK) {
		return B_NO_INIT;
	}

	/*
	    Firmware copy and interrupt installation are allowed only through the
	    ACPI owner that has already claimed Terra's exact published resources.
	    This prevents a stale or partially attached node from turning a bad
	    physical range into a kernel mapping.
	*/
	if (snapshot.lpeBase != TERRA_SST_LPE_HOST_BASE
			|| snapshot.lpeSize != TERRA_SST_LPE_HOST_SIZE
			|| snapshot.firmwareBase != TERRA_SST_DDR_HOST_BASE
			|| snapshot.firmwareSize != TERRA_SST_DDR_HOST_SIZE
			|| snapshot.iram == NULL
			|| snapshot.iramSize != TERRA_SST_IRAM_SIZE
			|| snapshot.dram == NULL
			|| snapshot.dramSize != TERRA_SST_DRAM_SIZE
			|| snapshot.shim == NULL
			|| snapshot.shimSize != TERRA_SST_SHIM_SIZE
			|| snapshot.mailbox == NULL
			|| snapshot.mailboxSize != TERRA_SST_MBOX_SIZE
			|| snapshot.ddr == NULL
			|| snapshot.ddrSize != TERRA_SST_DDR_HOST_SIZE
			|| snapshot.irqCount <= TERRA_SST_LPE_IPC_IRQ_INDEX) {
		return B_BAD_DATA;
	}

	if (_snapshot != NULL)
		*_snapshot = snapshot;
	return B_OK;
}


static status_t
ensure_sst_interrupt_ready(void)
{
	terra_sst_lpe_resource_snapshot snapshot;
	status_t status;
	uint32 irq;

	if (sSstInterruptInstalled)
		return B_OK;

	status = validate_owned_lpe_resources(&snapshot);
	if (status != B_OK)
		return status;

	irq = snapshot.irqs[TERRA_SST_LPE_IPC_IRQ_INDEX];
	if (irq == 0 || irq > 0x7fffffffU)
		return B_BAD_DATA;

	if (sPlaybackReadySemaphore < B_OK) {
		sPlaybackReadySemaphore = create_sem(0, "terra SST playback ready");
		if (sPlaybackReadySemaphore < B_OK)
			return sPlaybackReadySemaphore;
	}

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE,
		&sSstInterruptShim);
	if (status != B_OK)
		return status;

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE,
		&sSstInterruptMailbox);
	if (status != B_OK) {
		sSstInterruptShim = NULL;
		return status;
	}

	mask_sst_busy_interrupt(sSstInterruptShim);
	sSstInterruptLine = static_cast<int32>(irq);
	status = install_io_interrupt_handler(sSstInterruptLine,
		terra_sst_interrupt_handler, NULL, 0);
	if (status != B_OK) {
		sSstInterruptMailbox = NULL;
		sSstInterruptShim = NULL;
		sSstInterruptLine = -1;
		return status;
	}

	sSstInterruptInstalled = true;
	/*
	    Leave busy masked until START has published sStreamRunning and reset
	    the cycle counters. START performs the matching unmask. This closes
	    the first-period race and prevents an old mailbox notification from
	    entering a half-created stream.
	*/
	dprintf(DRIVER_NAME ": installed SST IPC interrupt handler on IRQ %"
		B_PRId32 "\n", sSstInterruptLine);
	return B_OK;
}


static void
teardown_sst_interrupt(void)
{
	if (sSstInterruptShim != NULL)
		mask_sst_busy_interrupt(sSstInterruptShim);

	if (sSstInterruptInstalled) {
		remove_io_interrupt_handler(sSstInterruptLine,
			terra_sst_interrupt_handler, NULL);
		sSstInterruptInstalled = false;
	}

	sSstInterruptMailbox = NULL;
	sSstInterruptShim = NULL;
	sSstInterruptLine = -1;

	if (sPlaybackReadySemaphore >= B_OK)
		delete_sem(sPlaybackReadySemaphore);
	sPlaybackReadySemaphore = -1;
}


static status_t
start_sst_dsp_after_firmware_copy(void)
{
	volatile uint8* shim;
	volatile uint64* csr;
	status_t status;
	uint64 value;

	/*
	    Every boot must prove its own firmware-ready notification. Leaving any
	    of these fields from an earlier boot could incorrectly promote a timed
	    out DSP to FIRMWARE_RUNNING and allow later mailbox writes to dead or
	    uninitialized firmware.
	*/
	sLastShimStartStatus = B_BUSY;
	sLastShimCsrBeforeStart = 0;
	sLastShimCsrStartAsserted = 0;
	sLastShimCsrStarted = 0;
	sLastShimImrxBeforeStart = 0;
	sLastShimImrxConfigured = 0;
	sLastShimIpcx = 0;
	sLastShimIpcd = 0;
	sLastShimIsrx = 0;
	sLastShimIsrd = 0;
	sLastShimIpcPolls = 0;
	sLastMboxReceiveStatus = B_NO_INIT;
	memset(sLastMboxReceiveWords, 0, sizeof(sLastMboxReceiveWords));
	sLastIpcAckStatus = B_NO_INIT;
	sLastIpcAckIsrx = 0;
	sLastIpcAckIpcd = 0;
	sLastIpcAckImrx = 0;
	sLastPostAckIsrx = 0;
	sLastPostAckIpcd = 0;

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastShimStartStatus = status;
		return status;
	}

	csr = sst_mmio64(shim, TERRA_SST_SHIM_CSR);

	sLastShimImrxBeforeStart =
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX);
	*sst_mmio64(shim, TERRA_SST_SHIM_IMRX)
		= TERRA_SST_IMRX_DIAGNOSTIC_INIT;
	sLastShimImrxConfigured =
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX);

	value = *csr;
	sLastShimCsrBeforeStart = value;

	value |= TERRA_SST_CSR_LPE_RESET | TERRA_SST_CSR_RESET_VECTOR
		| TERRA_SST_CSR_RUNSTALL;
	*csr = value;
	snooze(10);
	sLastShimCsrStartAsserted = *csr;

	value = sLastShimCsrStartAsserted | TERRA_SST_CSR_XT_SNOOP;
	value &= ~(TERRA_SST_CSR_LPE_RESET | TERRA_SST_CSR_RUNSTALL);
	*csr = value;

	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		sLastShimCsrStarted = *csr;
		sLastShimIpcx = *sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
		sLastShimIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
		sLastShimIsrx = *sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
		sLastShimIsrd = *sst_mmio64(shim, TERRA_SST_SHIM_ISRD);
		sLastShimIpcPolls = poll + 1;

		if ((sLastShimIpcd & TERRA_SST_IPC_BUSY) != 0)
			break;
	}

	if ((sLastShimIpcd & TERRA_SST_IPC_BUSY) == 0) {
		sLastShimStartStatus = B_TIMED_OUT;
		return B_TIMED_OUT;
	}

	{
		volatile uint32* mailbox;

		/*
		    Linux's mbox_recv_off is relative to the mailbox block, not the
		    SHIM block. Map the complete mailbox and validate the length in the
		    IPC header before reading the receive portion. The ACPI owner
		    retains the complete mailbox mapping for the device lifetime.
		*/
		status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
			TERRA_SST_MBOX_SIZE, &mailbox);
		if (status != B_OK) {
			sLastMboxReceiveStatus = status;
		} else {
			sLastMboxReceiveStatus = read_sst_response_mailbox(mailbox,
				sLastShimIpcd, sLastMboxReceiveWords,
				sizeof(sLastMboxReceiveWords)
					/ sizeof(sLastMboxReceiveWords[0]));
			if (sLastMboxReceiveStatus == B_OK) {
				sLastMboxReceiveStatus = validate_sst_firmware_init_message(
					mailbox, sLastShimIpcd);
			}
		}

		ack_sst_dsp_to_host_ipc(shim, sLastShimIpcd,
			sLastShimImrxConfigured, &sLastIpcAckIsrx,
			&sLastIpcAckIpcd, &sLastIpcAckImrx,
			&sLastPostAckIsrx, &sLastPostAckIpcd);
		sLastIpcAckStatus = sLastMboxReceiveStatus;
	}

	status = sLastIpcAckStatus;
	if (status != B_OK) {
		sLastShimStartStatus = status;
		return status;
	}

	sLastShimStartStatus = B_OK;
	dprintf(DRIVER_NAME ": SHIM start after firmware copy: before=%"
		B_PRIx64 " asserted=%" B_PRIx64 " started=%" B_PRIx64
		" ipcx=%" B_PRIx64 " ipcd=%" B_PRIx64 "\n",
		sLastShimCsrBeforeStart, sLastShimCsrStartAsserted,
		sLastShimCsrStarted, sLastShimIpcx, sLastShimIpcd);

	return B_OK;
}


static status_t
post_sst_get_fw_version_ipc(void)
{
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_ipc_dsp_header dspHeader = {};
	uint64 header;
	status_t status = B_OK;

	sLastHostIpcStatus = B_BUSY;
	sLastHostIpcMessage = TERRA_SST_IPC_CMD;
	sLastHostIpcCommand = TERRA_SST_IPC_IA_GET_FW_VERSION;
	sLastHostIpcTask = TERRA_SST_TASK_ID_MEDIA;
	sLastHostIpcPipe = TERRA_SST_PIPE_RSVD;
	sLastHostIpcIpcxBefore = 0;
	sLastHostIpcIpcxPosted = 0;
	sLastHostIpcIpcd = 0;
	sLastHostIpcIsrx = 0;
	sLastHostIpcIsrd = 0;
	sLastHostIpcPolls = 0;
	sLastHostIpcMboxStatus = B_NO_INIT;
	memset(sLastHostIpcMboxWords, 0, sizeof(sLastHostIpcMboxWords));
	sLastHostIpcAckIsrx = 0;
	sLastHostIpcAckIpcd = 0;
	sLastHostIpcAckImrx = 0;
	sLastHostIpcPostAckIsrx = 0;
	sLastHostIpcPostAckIpcd = 0;

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, &mailbox);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0
			|| (sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	fill_sst_dsp_header(&dspHeader, TERRA_SST_IPC_IA_GET_FW_VERSION,
		TERRA_SST_PIPE_RSVD, 0);

	/*
	    Large SST IPCs place the DSP command header in the send mailbox
	    before ringing IPCX. Match Linux's memcpy_toio() with 32-bit writes.
	*/
	write_mailbox_payload(mailbox, TERRA_SST_MBOX_SEND_OFFSET, &dspHeader,
		sizeof(dspHeader));

	header = build_sst_ipc_header(TERRA_SST_IPC_CMD, TERRA_SST_TASK_ID_MEDIA,
		TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC, sizeof(dspHeader), true);
	mask_sst_busy_interrupt(shim);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;
	sLastHostIpcIpcxPosted =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);

	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		sLastHostIpcIpcd =
			*sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
		sLastHostIpcIsrx =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
		sLastHostIpcIsrd =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRD);
		sLastHostIpcPolls = poll + 1;

		if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0)
			break;
	}

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) == 0) {
		status = B_TIMED_OUT;
		goto out;
	}

	sLastHostIpcMboxStatus = read_sst_response_mailbox(mailbox,
		sLastHostIpcIpcd, sLastHostIpcMboxWords,
		sizeof(sLastHostIpcMboxWords) / sizeof(sLastHostIpcMboxWords[0]));

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);
	status = sLastHostIpcMboxStatus;
	if (status == B_OK)
		status = sst_ipc_response_status(sLastHostIpcIpcd,
			TERRA_SST_IPC_CMD);

out:
	sLastHostIpcStatus = status;
	return status;
}


static uint16
encode_sst_ssp_slot_mode(void)
{
	uint16 mode;
	uint16 providerMode;

	providerMode = TERRA_SST_SSP_MODE_PROVIDER
		| (TERRA_SST_SSP_PCM_MODE_NETWORK << 1);

	mode = TERRA_SST_SSP_BITS_PER_SLOT & 0x3f;
	mode |= (TERRA_SST_SSP_SLOTS & 0x0f) << 6;
	mode |= (providerMode & 0x07) << 10;
	mode |= (TERRA_SST_SSP_DUPLEX & 0x07) << 13;
	return mode;
}


static void
fill_sst_ssp_command(terra_sst_sba_hw_set_ssp* command, bool enable)
{
	if (command == NULL)
		return;

	memset(command, 0, sizeof(*command));

	/*
	    Linux's sst_fill_ssp_config() programs ssp2-port as the codec SSP
	    backend: 24-bit slots, four slots per frame, 48 kHz, active slots
	    0-3, network-mode PCM. The packed words below mirror the little-endian
	    bitfield layout in struct sst_cmd_sba_hw_set_ssp without relying on C
	    compiler bitfield ordering.
	*/
	command->header.locationId = TERRA_SST_DSP_DEFAULT_LOCATION_ID;
	command->header.moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command->header.commandId = TERRA_SST_SBA_HW_SET_SSP;
	command->header.length = sizeof(*command) - sizeof(command->header);
	command->selection = TERRA_SST_SSP_CODEC;
	command->switchState = enable
		? TERRA_SST_SSP_SWITCH_ON : TERRA_SST_SSP_SWITCH_OFF;
	command->slotMode = encode_sst_ssp_slot_mode();
	command->activeTxSlotMap = 0xff00 | 0x0f;
	command->activeRxSlotMap = 0xff00 | 0x0f;
	command->frameSyncFrequency = TERRA_SST_SSP_FS_48_KHZ;
	command->polarity = TERRA_SST_SSP_FS_ACTIVE_HIGH
		| (TERRA_SST_SSP_DATA_POLARITY << 8);
	command->frameSyncWidth = 1;
	command->protocolStartDelay = TERRA_SST_SSP_MODE_PCM;
}


static status_t
post_sst_hw_set_ssp_ipc(bool enable)
{
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_sba_hw_set_ssp command;
	uint8 ipcPayload[sizeof(terra_sst_sba_hw_set_ssp) + sizeof(uint32)];
	uint64 header;
	uint32 payloadBytes;
	status_t status = B_OK;

	sLastHostIpcStatus = B_BUSY;
	sLastHostIpcMessage = TERRA_SST_IPC_CMD;
	sLastHostIpcTask = TERRA_SST_TASK_ID_SBA;
	sLastHostIpcPipe = 0;
	sLastHostIpcCommand = TERRA_SST_SBA_HW_SET_SSP;
	sLastHostIpcIpcxBefore = 0;
	sLastHostIpcIpcxPosted = 0;
	sLastHostIpcIpcd = 0;
	sLastHostIpcIsrx = 0;
	sLastHostIpcIsrd = 0;
	sLastHostIpcPolls = 0;
	sLastHostIpcMboxStatus = B_NO_INIT;
	memset(sLastHostIpcMboxWords, 0, sizeof(sLastHostIpcMboxWords));
	sLastHostIpcAckIsrx = 0;
	sLastHostIpcAckIpcd = 0;
	sLastHostIpcAckImrx = 0;
	sLastHostIpcPostAckIsrx = 0;
	sLastHostIpcPostAckIpcd = 0;

	fill_sst_ssp_command(&command, enable);

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, &mailbox);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0
			|| (sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	payloadBytes = sizeof(command);
	memset(ipcPayload, 0, sizeof(ipcPayload));
	memcpy(ipcPayload, &command, sizeof(command));
	write_mailbox_payload(mailbox, TERRA_SST_MBOX_SEND_OFFSET, ipcPayload,
		payloadBytes);

	header = build_sst_ipc_header(TERRA_SST_IPC_CMD, TERRA_SST_TASK_ID_SBA,
		TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC, payloadBytes, true);
	mask_sst_busy_interrupt(shim);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;
	sLastHostIpcIpcxPosted =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);

	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		sLastHostIpcIpcd =
			*sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
		sLastHostIpcIsrx =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
		sLastHostIpcIsrd =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRD);
		sLastHostIpcPolls = poll + 1;

		if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0)
			break;
	}

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) == 0) {
		status = B_TIMED_OUT;
		goto out;
	}

	sLastHostIpcMboxStatus = read_sst_response_mailbox(mailbox,
		sLastHostIpcIpcd, sLastHostIpcMboxWords,
		sizeof(sLastHostIpcMboxWords) / sizeof(sLastHostIpcMboxWords[0]));

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);
	status = sLastHostIpcMboxStatus;
	if (status == B_OK)
		status = sst_ipc_response_status(sLastHostIpcIpcd,
			TERRA_SST_IPC_CMD);

out:
	sLastHostIpcStatus = status;
	return status;
}


static void
fill_sst_swm_command(terra_sst_sba_set_swm* command, uint16 outputLocationId,
	uint16 inputLocationId, bool enable)
{
	if (command == NULL)
		return;

	memset(command, 0, sizeof(*command));
	command->header.locationId = TERRA_SST_DSP_DEFAULT_LOCATION_ID;
	command->header.moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command->header.commandId = TERRA_SST_SBA_SET_SWM;
	command->header.length = sizeof(*command) - sizeof(command->header);
	command->outputLocationId = outputLocationId;
	command->outputModuleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command->switchState = enable ? TERRA_SST_SWM_ON : TERRA_SST_SWM_OFF;
	command->inputCount = 1;
	command->input[0].locationId = inputLocationId;
	command->input[0].moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
}


static status_t
post_sst_swm_route_ipc(uint32 taskId, uint16 outputLocationId,
	uint16 inputLocationId, bool enable)
{
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_sba_set_swm command;
	uint64 header;
	uint32 payloadBytes;
	status_t status = B_OK;

	sLastHostIpcStatus = B_BUSY;
	sLastHostIpcMessage = TERRA_SST_IPC_CMD;
	sLastHostIpcTask = taskId;
	sLastHostIpcPipe = 0;
	sLastHostIpcCommand = TERRA_SST_SBA_SET_SWM;
	sLastHostIpcIpcxBefore = 0;
	sLastHostIpcIpcxPosted = 0;
	sLastHostIpcIpcd = 0;
	sLastHostIpcIsrx = 0;
	sLastHostIpcIsrd = 0;
	sLastHostIpcPolls = 0;
	sLastHostIpcMboxStatus = B_NO_INIT;
	memset(sLastHostIpcMboxWords, 0, sizeof(sLastHostIpcMboxWords));
	sLastHostIpcAckIsrx = 0;
	sLastHostIpcAckIpcd = 0;
	sLastHostIpcAckImrx = 0;
	sLastHostIpcPostAckIsrx = 0;
	sLastHostIpcPostAckIpcd = 0;

	fill_sst_swm_command(&command, outputLocationId, inputLocationId, enable);

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, &mailbox);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0
			|| (sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	payloadBytes = sizeof(command);
	write_mailbox_payload(mailbox, TERRA_SST_MBOX_SEND_OFFSET, &command,
		payloadBytes);

	header = build_sst_ipc_header(TERRA_SST_IPC_CMD, taskId,
		TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC, payloadBytes, true);
	mask_sst_busy_interrupt(shim);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;
	sLastHostIpcIpcxPosted =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);

	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		sLastHostIpcIpcd =
			*sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
		sLastHostIpcIsrx =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
		sLastHostIpcIsrd =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRD);
		sLastHostIpcPolls = poll + 1;

		if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0)
			break;
	}

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) == 0) {
		status = B_TIMED_OUT;
		goto out;
	}

	sLastHostIpcMboxStatus = read_sst_response_mailbox(mailbox,
		sLastHostIpcIpcd, sLastHostIpcMboxWords,
		sizeof(sLastHostIpcMboxWords) / sizeof(sLastHostIpcMboxWords[0]));

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);
	status = sLastHostIpcMboxStatus;
	if (status == B_OK)
		status = sst_ipc_response_status(sLastHostIpcIpcd,
			TERRA_SST_IPC_CMD);

out:
	sLastHostIpcStatus = status;
	return status;
}


static status_t
post_sst_blocking_command(uint32 messageId, uint32 taskId, uint16 commandId,
	const void* command, uint32 commandSize)
{
	volatile uint8* shim;
	volatile uint32* mailbox;
	uint64 header;
	status_t status = B_OK;

	if (command == NULL || commandSize < sizeof(terra_sst_sba_header)
			|| commandSize > TERRA_SST_MBOX_RECV_OFFSET) {
		return B_BAD_VALUE;
	}

	sLastHostIpcStatus = B_BUSY;
	sLastHostIpcMessage = messageId;
	sLastHostIpcTask = taskId;
	sLastHostIpcPipe = 0;
	sLastHostIpcCommand = commandId;
	sLastHostIpcIpcxBefore = 0;
	sLastHostIpcIpcxPosted = 0;
	sLastHostIpcIpcd = 0;
	sLastHostIpcIsrx = 0;
	sLastHostIpcIsrd = 0;
	sLastHostIpcPolls = 0;
	sLastHostIpcMboxStatus = B_NO_INIT;
	memset(sLastHostIpcMboxWords, 0, sizeof(sLastHostIpcMboxWords));

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, &mailbox);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	sLastHostIpcIpcxBefore = *sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0
			|| (sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	write_mailbox_payload(mailbox, TERRA_SST_MBOX_SEND_OFFSET, command,
		commandSize);
	header = build_sst_ipc_header(messageId, taskId,
		TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC, commandSize, true);

	/*
	    Synchronous setup responses use the same DSP-to-host busy source as
	    period notifications. Keep it masked while polling and acknowledging
	    the response so the interrupt handler cannot consume the command reply.
	*/
	mask_sst_busy_interrupt(shim);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;
	sLastHostIpcIpcxPosted = *sst_mmio64(shim, TERRA_SST_SHIM_IPCX);

	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
		sLastHostIpcIsrx = *sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
		sLastHostIpcIsrd = *sst_mmio64(shim, TERRA_SST_SHIM_ISRD);
		sLastHostIpcPolls = poll + 1;
		if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0)
			break;
	}

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) == 0) {
		status = B_TIMED_OUT;
		goto out;
	}

	sLastHostIpcMboxStatus = read_sst_response_mailbox(mailbox,
		sLastHostIpcIpcd, sLastHostIpcMboxWords,
		sizeof(sLastHostIpcMboxWords) / sizeof(sLastHostIpcMboxWords[0]));
	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);

	status = sLastHostIpcMboxStatus;
	if (status == B_OK)
		status = sst_ipc_response_status(sLastHostIpcIpcd, messageId);

out:
	sLastHostIpcStatus = status;
	return status;
}


static status_t
post_sst_vb_start_ipc(void)
{
	terra_sst_sba_header command;

	memset(&command, 0, sizeof(command));
	command.locationId = TERRA_SST_DSP_DEFAULT_LOCATION_ID;
	command.moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command.commandId = TERRA_SST_SBA_VB_START;
	command.length = 0;

	return post_sst_blocking_command(TERRA_SST_IPC_CMD,
		TERRA_SST_TASK_ID_SBA, TERRA_SST_SBA_VB_START,
		&command, sizeof(command));
}


static status_t
post_sst_vb_idle_ipc(void)
{
	terra_sst_sba_header command;

	memset(&command, 0, sizeof(command));
	command.locationId = TERRA_SST_DSP_DEFAULT_LOCATION_ID;
	command.moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command.commandId = TERRA_SST_SBA_IDLE;
	command.length = 0;

	return post_sst_blocking_command(TERRA_SST_IPC_CMD,
		TERRA_SST_TASK_ID_SBA, TERRA_SST_SBA_IDLE,
		&command, sizeof(command));
}


static status_t
post_sst_ssp_slot_map_ipc(void)
{
	terra_sst_ssp_slot_map command;
	static const uint8 kSlotMap[8] = {1, 2, 4, 8, 16, 32, 64, 128};

	memset(&command, 0, sizeof(command));
	command.header.locationId = TERRA_SST_DSP_DEFAULT_LOCATION_ID;
	command.header.moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command.header.commandId = TERRA_SST_SBA_SET_SSP_SLOT_MAP;
	command.header.length = sizeof(command) - sizeof(command.header);
	command.parameterId = TERRA_SST_SBA_SET_SSP_SLOT_MAP;
	command.parameterLength = sizeof(command.sspIndex)
		+ sizeof(command.receiveSlotMap) + sizeof(command.transmitSlotMap);
	command.sspIndex = TERRA_SST_SSP_CODEC;
	memcpy(command.receiveSlotMap, kSlotMap, sizeof(kSlotMap));
	memcpy(command.transmitSlotMap, kSlotMap, sizeof(kSlotMap));

	return post_sst_blocking_command(TERRA_SST_IPC_SET_PARAMS,
		TERRA_SST_TASK_ID_SBA, TERRA_SST_SBA_SET_SSP_SLOT_MAP,
		&command, sizeof(command));
}


static status_t
post_sst_configure_ssp_ipc(void)
{
	status_t idleStatus;
	status_t offStatus;
	status_t status;

	status = post_sst_vb_start_ipc();
	if (status != B_OK)
		return status;

	status = post_sst_hw_set_ssp_ipc(true);
	if (status != B_OK) {
		offStatus = post_sst_hw_set_ssp_ipc(false);
		idleStatus = post_sst_vb_idle_ipc();
		if (offStatus != B_OK || idleStatus != B_OK)
			sSstSspConfigured = true;
		return status;
	}

	return B_OK;
}


static status_t
post_sst_media_path_ipc(uint32 taskId, uint16 locationId, bool enable)
{
	terra_sst_sba_set_media_path command;

	memset(&command, 0, sizeof(command));
	command.header.locationId = locationId;
	command.header.moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command.header.commandId = TERRA_SST_SBA_SET_MEDIA_PATH;
	command.header.length = sizeof(command.switchState);
	command.switchState = enable ? TERRA_SST_PATH_ON : TERRA_SST_PATH_OFF;

	return post_sst_blocking_command(TERRA_SST_IPC_CMD, taskId,
		TERRA_SST_SBA_SET_MEDIA_PATH, &command, sizeof(command));
}


static status_t
post_sst_gain_ipc(uint32 taskId, uint16 pathIndex)
{
	terra_sst_set_gain command;
	uint16 locationId;

	/*
	    Linux addresses a gain module with path_index | instance_id. The
	    software-mixer IDs use 0xff in the low byte for the default mixer
	    cell and must not be reused here. Terra only configures gain instance
	    zero, matching the three controls in the chtrt5650 UCM profile.
	*/
	if ((pathIndex & 0x00ff) != 0)
		return B_BAD_VALUE;

	locationId = pathIndex | TERRA_SST_GAIN_INSTANCE_ZERO;

	memset(&command, 0, sizeof(command));
	command.header.locationId = TERRA_SST_DSP_DEFAULT_LOCATION_ID;
	command.header.moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
	command.header.commandId = TERRA_SST_MMX_SET_GAIN;
	command.header.length = sizeof(command) - sizeof(command.header);
	command.gainCellCount = 1;
	command.cell[0].locationId = locationId;
	command.cell[0].moduleId = TERRA_SST_GAIN_MODULE_ID;
	command.cell[0].left = TERRA_SST_GAIN_UNITY;
	command.cell[0].right = TERRA_SST_GAIN_UNITY;
	command.cell[0].rampDuration = TERRA_SST_GAIN_RAMP_DURATION;

	return post_sst_blocking_command(TERRA_SST_IPC_SET_PARAMS, taskId,
		TERRA_SST_MMX_SET_GAIN, &command, sizeof(command));
}


static status_t post_sst_playback_unroute_ipcs(void);


static status_t
post_sst_playback_route_ipcs(void)
{
	bool codecRouteOn = false;
	bool mediaPathOn = false;
	bool mediaRouteOn = false;
	bool pcmPathOn = false;
	status_t rollbackStatus;
	status_t status;

	/*
	    Linux orders powered DAPM widgets by type. codec_out0 is an AIF
	    widget, its software mixers follow, and the media paths are PGA
	    widgets. Preserve those sequence classes here. The codec_out0 event
	    sends the slot map immediately followed by its static gain.
	*/
	status = post_sst_ssp_slot_map_ipc();
	if (status != B_OK)
		goto failed;

	status = post_sst_gain_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_PATH_INDEX_CODEC_OUT0);
	if (status != B_OK)
		goto failed;

	mediaRouteOn = true;
	status = post_sst_swm_route_ipc(TERRA_SST_TASK_ID_MMX,
		TERRA_SST_SWM_OUT_MEDIA0, TERRA_SST_SWM_IN_MEDIA1, true);
	if (status != B_OK)
		goto failed;

	codecRouteOn = true;
	status = post_sst_swm_route_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_SWM_OUT_CODEC0, TERRA_SST_SWM_IN_PCM0, true);
	if (status != B_OK)
		goto failed;

	mediaPathOn = true;
	status = post_sst_media_path_ipc(TERRA_SST_TASK_ID_MMX,
		TERRA_SST_SWM_OUT_MEDIA0, true);
	if (status != B_OK)
		goto failed;

	pcmPathOn = true;
	status = post_sst_media_path_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_SWM_IN_PCM0, true);
	if (status != B_OK)
		goto failed;

	/*
	    R52 sends a path's static module parameters from the same DAPM
	    callback that powers the path. Keep the PCM0 gain adjacent to
	    SET_MEDIA_PATH instead of postponing it until the graph is complete.
	*/
	status = post_sst_gain_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_PATH_INDEX_PCM0_IN);
	if (status == B_OK)
		return B_OK;

failed:
	rollbackStatus = B_OK;
	if (pcmPathOn) {
		rollbackStatus = post_sst_media_path_ipc(TERRA_SST_TASK_ID_SBA,
			TERRA_SST_SWM_IN_PCM0, false);
	}
	if (mediaPathOn && rollbackStatus == B_OK) {
		rollbackStatus = post_sst_media_path_ipc(TERRA_SST_TASK_ID_MMX,
			TERRA_SST_SWM_OUT_MEDIA0, false);
	}
	if (codecRouteOn && rollbackStatus == B_OK) {
		rollbackStatus = post_sst_swm_route_ipc(TERRA_SST_TASK_ID_SBA,
			TERRA_SST_SWM_OUT_CODEC0, TERRA_SST_SWM_IN_PCM0, false);
	}
	if (mediaRouteOn && rollbackStatus == B_OK) {
		rollbackStatus = post_sst_swm_route_ipc(TERRA_SST_TASK_ID_MMX,
			TERRA_SST_SWM_OUT_MEDIA0, TERRA_SST_SWM_IN_MEDIA1, false);
	}
	if (rollbackStatus != B_OK)
		sSstPlaybackRouted = true;
	return status;
}


static status_t
post_sst_playback_unroute_ipcs(void)
{
	status_t status;

	/*
	    Linux's DAPM down sequence powers PGA path widgets down before mixer
	    widgets. The pcm0 input uses PRE_PMD, while media0 output uses
	    POST_PMD, so PCM0 is disabled first. Mixer commands then remove the
	    codec and media connections. codec_out0 has no power-down IPC.
	*/
	status = post_sst_media_path_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_SWM_IN_PCM0, false);
	if (status != B_OK)
		return status;

	status = post_sst_media_path_ipc(TERRA_SST_TASK_ID_MMX,
		TERRA_SST_SWM_OUT_MEDIA0, false);
	if (status != B_OK)
		return status;

	status = post_sst_swm_route_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_SWM_OUT_CODEC0, TERRA_SST_SWM_IN_PCM0, false);
	if (status != B_OK)
		return status;

	return post_sst_swm_route_ipc(TERRA_SST_TASK_ID_MMX,
		TERRA_SST_SWM_OUT_MEDIA0, TERRA_SST_SWM_IN_MEDIA1, false);
}


static void
fill_sst_pcm_codec_params(uint8* codecParams, size_t codecParamsSize)
{
	if (codecParams == NULL || codecParamsSize < 16)
		return;

	memset(codecParams, 0, codecParamsSize);

	codecParams[0] = 2;
	codecParams[1] = 16;
	codecParams[2] = 0;
	codecParams[3] = 0;

	write_uint32_le(codecParams + 4, 48000);

	codecParams[8] = 0;
	codecParams[9] = 1;
	for (uint32 i = 2; i < 8; i++)
		codecParams[8 + i] = 0xff;
}


static void
write_stream_test_sample(uint8* sample, int16 value)
{
	uint16 encoded;

	if (sample == NULL)
		return;

	encoded = static_cast<uint16>(value);
	sample[0] = static_cast<uint8>(encoded & 0xff);
	sample[1] = static_cast<uint8>(encoded >> 8);
}


static void
fill_stream_test_tone(void)
{
	uint8* buffer;
	uint32 phase;
	uint32 frames;

	if (sStreamTestBuffer == NULL)
		return;

	/*
	    The diagnostic stream matches Linux's media-cpu-dai front end:
	    S16_LE stereo at 48 kHz. The separate SSP backend expands that stream
	    into four 24-bit wire slots inside firmware.

	    Earlier bring-up intentionally filled this buffer with zeroes while
	    proving the SST IPC path. That was useful for safety, but it also
	    guaranteed silence even if the DSP and codec route were correct. The
	    square wave is generated with a small fixed-point phase counter.
	    This keeps the diagnostic free of floating point while still producing
	    middle C closely enough for a microphone-side frequency detector.
	*/

	buffer = static_cast<uint8*>(sStreamTestBuffer);
	phase = 0;
	frames = TERRA_SST_TEST_PCM_BUFFER_SIZE / TERRA_SST_TEST_PCM_FRAME_BYTES;

	for (uint32 frame = 0; frame < frames; frame++) {
		int16 sample = phase < ((TERRA_SST_TEST_SAMPLE_RATE * 100) / 2)
			? TERRA_SST_TEST_TONE_AMPLITUDE
			: -TERRA_SST_TEST_TONE_AMPLITUDE;
		size_t frameOffset = static_cast<size_t>(frame)
			* TERRA_SST_TEST_PCM_FRAME_BYTES;
		uint8* output = buffer + frameOffset;

		write_stream_test_sample(output, sample);
		write_stream_test_sample(output + TERRA_SST_TEST_PCM_SAMPLE_BYTES,
			sample);

		phase += TERRA_SST_TEST_TONE_HZ_X100;
		if (phase >= TERRA_SST_TEST_SAMPLE_RATE * 100)
			phase -= TERRA_SST_TEST_SAMPLE_RATE * 100;
	}
}


static void
release_stream_buffer(void)
{
	if (sStreamTestArea >= B_OK && sStreamUserTeam >= B_OK)
		vm_delete_area(sStreamUserTeam, sStreamTestArea, true);
	if (sStreamKernelArea >= B_OK)
		delete_area(sStreamKernelArea);

	sStreamKernelArea = B_ERROR;
	sStreamTestArea = B_ERROR;
	sStreamUserTeam = -1;
	sStreamUserBuffer = NULL;
	sStreamTestBuffer = NULL;
	sLastStreamBufferAddress = 0;
	sLastStreamBufferSize = 0;
	sLastStreamFragmentSize = 0;
	sLastStreamTimestampAddress = 0;
	sMultiAudioBuffersConfigured = false;
	sPlaybackExchangePrimed = false;
}


static status_t
prepare_stream_test_buffer(bool diagnosticTone)
{
	physical_entry entry;
	thread_info threadInfo;
	int32 mapStatus;
	team_id currentTeam;
	status_t status;

	/*
	    Exact ChromiumOS R52 does not constrain the front-end period to 240
	    frames. Haiku deliberately uses that geometry because it gives a
	    bounded 5 ms multi_audio exchange. Linux's SST platform converts front
	    end frames to bytes before filling snd_sst_alloc_mrfld.frag_size.
	    At 48 kHz stereo S16_LE, each 240-frame period is 960 bytes.

	    multi_audio requires the returned addresses to be valid in Media
	    Server's team, while SST DMA requires a stable kernel mapping of the
	    same physical pages.

	    The kernel owns the contiguous area and explicitly clones its pages
	    into the ioctl caller's team with vm_clone_area(). Device-manager
	    callbacks cannot rely on create_area() choosing that team implicitly.
	    The operation semaphore prevents owner close from deleting either
	    mapping while a multi_audio request uses it.
	*/
	status = get_thread_info(find_thread(NULL), &threadInfo);
	if (status != B_OK)
		return status;
	currentTeam = threadInfo.team;
	sLastStreamAreaTeam = currentTeam;
	if (sStreamTestArea >= B_OK) {
		if (sStreamTestBuffer == NULL
				|| sStreamUserBuffer == NULL
				|| sStreamKernelArea < B_OK
				|| sLastStreamBufferSize != TERRA_SST_TEST_PCM_BUFFER_SIZE
				|| sLastStreamBufferAddress == 0) {
			sLastStreamAreaStatus = B_BAD_VALUE;
			return B_BAD_VALUE;
		}

		if (sStreamUserTeam != currentTeam)
			return B_BUSY;

		if (diagnosticTone)
			fill_stream_test_tone();
		MemoryBarrier();
		sLastStreamAreaStatus = B_OK;
		sLastStreamMapStatus = B_OK;
		return B_OK;
	}

	sStreamUserBuffer = NULL;
	sStreamTestBuffer = NULL;
	sLastStreamUserVirtual = 0;
	sLastStreamKernelVirtual = 0;
	/*
	    Device-manager control callbacks execute with the system team as the
	    implicit area owner even when the ioctl originated in media_addon.
	    create_area(B_ANY_ADDRESS) therefore produced a kernel address and made
	    the add-on discard this device at B_MULTI_GET_BUFFERS.

	    Allocate the physically contiguous DMA area in the kernel explicitly,
	    then clone the same pages into the team that issued the ioctl. This is
	    the team-aware form of the kernel/user shared-buffer model used by
	    Haiku graphics and audio drivers.
	*/
	sStreamKernelArea = create_area("terra_sst_pcm_kernel",
		&sStreamTestBuffer, B_ANY_KERNEL_ADDRESS,
		TERRA_SST_TEST_PCM_AREA_SIZE, B_32_BIT_CONTIGUOUS,
		B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA);
	sLastStreamKernelVirtual
		= reinterpret_cast<addr_t>(sStreamTestBuffer);
	if (sStreamKernelArea < B_OK) {
		status = sStreamKernelArea;
		sLastStreamAreaStatus = status;
		release_stream_buffer();
		return status;
	}
	if (sStreamTestBuffer == NULL
			|| reinterpret_cast<addr_t>(sStreamTestBuffer)
				< TERRA_KERNEL_BASE) {
		sLastStreamAreaStatus = B_BAD_ADDRESS;
		release_stream_buffer();
		return B_BAD_ADDRESS;
	}

	sStreamUserTeam = currentTeam;
	sStreamTestArea = vm_clone_area(currentTeam, "terra_sst_pcm_user",
		&sStreamUserBuffer, B_ANY_ADDRESS, B_READ_AREA | B_WRITE_AREA,
		TERRA_VM_SHARED_MAPPING, sStreamKernelArea, true);
	sLastStreamUserVirtual
		= reinterpret_cast<addr_t>(sStreamUserBuffer);
	sLastStreamAreaStatus = sStreamTestArea < B_OK
		? sStreamTestArea : B_OK;
	if (sStreamTestArea < B_OK) {
		status = sStreamTestArea;
		release_stream_buffer();
		return status;
	}
	if (sStreamUserBuffer == NULL
			|| reinterpret_cast<addr_t>(sStreamUserBuffer)
				>= TERRA_KERNEL_BASE) {
		sLastStreamAreaStatus = B_BAD_ADDRESS;
		release_stream_buffer();
		return B_BAD_ADDRESS;
	}

	if (diagnosticTone)
		fill_stream_test_tone();
	else
		memset(sStreamTestBuffer, 0, TERRA_SST_TEST_PCM_AREA_SIZE);

	memset(&entry, 0, sizeof(entry));
	mapStatus = get_memory_map(sStreamTestBuffer,
		TERRA_SST_TEST_PCM_AREA_SIZE, &entry, 1);
	if (mapStatus < B_OK) {
		status = mapStatus;
		sLastStreamMapStatus = status;
		release_stream_buffer();
		return status;
	}

	if (entry.address < B_PAGE_SIZE
			|| entry.size < TERRA_SST_TEST_PCM_AREA_SIZE
			|| entry.address > 0xffffffffULL
				- (TERRA_SST_TEST_PCM_BUFFER_SIZE - 1)) {
		sLastStreamMapStatus = B_BAD_VALUE;
		release_stream_buffer();
		return B_BAD_VALUE;
	}

	sLastStreamMapStatus = B_OK;
	sLastStreamBufferAddress = static_cast<uint32>(entry.address);
	sLastStreamBufferSize = TERRA_SST_TEST_PCM_BUFFER_SIZE;
	sLastStreamFragmentSize = TERRA_SST_TEST_PCM_PERIOD_SIZE;
	sLastStreamTimestampAddress = TERRA_SST_MBOX_DSP_BASE
		+ TERRA_SST_FW_TIMESTAMP_OFFSET
		+ (TERRA_SST_STREAM_ID_MEDIA1_PLAYBACK
			* TERRA_SST_FW_TIMESTAMP_SIZE);
	MemoryBarrier();

	return B_OK;
}


static void
fill_sst_alloc_stream_params(terra_sst_alloc_mrfld* params)
{
	if (params == NULL)
		return;

	memset(params, 0, sizeof(*params));
	params->codecType = TERRA_SST_CODEC_TYPE_PCM;
	params->operation = TERRA_SST_STREAM_PLAYBACK;
	params->scatterGatherCount = 1;
	params->ringBufferInfo[0].address = sLastStreamBufferAddress;
	params->ringBufferInfo[0].size = sLastStreamBufferSize;
	params->fragmentSize = sLastStreamFragmentSize;
	params->timestampAddress = sLastStreamTimestampAddress;

	fill_sst_pcm_codec_params(params->codecParams,
		sizeof(params->codecParams));
}


static status_t
post_sst_alloc_stream_ipc(void)
{
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_ipc_dsp_header dspHeader = {};
	terra_sst_alloc_mrfld allocParams;
	uint8 ipcPayload[sizeof(terra_sst_ipc_dsp_header)
		+ sizeof(terra_sst_alloc_mrfld)];
	uint64 header;
	uint32 payloadBytes;
	status_t status;

	if (sStreamAllocated || sStreamRunning)
		return B_BUSY;
	if (!sSstPlaybackRouted)
		return B_NOT_ALLOWED;

	status = prepare_stream_test_buffer(!sMultiAudioBuffersConfigured);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	fill_sst_alloc_stream_params(&allocParams);

	sLastHostIpcStatus = B_BUSY;
	sLastHostIpcMessage = TERRA_SST_IPC_CMD;
	sLastHostIpcCommand = TERRA_SST_IPC_IA_ALLOC_STREAM_MRFLD;
	sLastHostIpcTask = TERRA_SST_TASK_ID_MEDIA;
	sLastHostIpcPipe = TERRA_SST_PIPE_MEDIA1_IN;
	sLastHostIpcIpcxBefore = 0;
	sLastHostIpcIpcxPosted = 0;
	sLastHostIpcIpcd = 0;
	sLastHostIpcIsrx = 0;
	sLastHostIpcIsrd = 0;
	sLastHostIpcPolls = 0;
	sLastHostIpcMboxStatus = B_NO_INIT;
	memset(sLastHostIpcMboxWords, 0, sizeof(sLastHostIpcMboxWords));
	sLastHostIpcAckIsrx = 0;
	sLastHostIpcAckIpcd = 0;
	sLastHostIpcAckImrx = 0;
	sLastHostIpcPostAckIsrx = 0;
	sLastHostIpcPostAckIpcd = 0;
	sLastStreamAllocPayloadSize = sizeof(allocParams);
	sLastStreamAllocResponseStatus = B_NO_INIT;
	sLastStreamAllocResponseResult = 0xffff;

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, &mailbox);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0
			|| (sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	fill_sst_dsp_header(&dspHeader, TERRA_SST_IPC_IA_ALLOC_STREAM_MRFLD,
		TERRA_SST_PIPE_MEDIA1_IN, sizeof(allocParams));
	memcpy(ipcPayload, &dspHeader, sizeof(dspHeader));
	memcpy(ipcPayload + sizeof(dspHeader), &allocParams,
		sizeof(allocParams));

	payloadBytes = sizeof(ipcPayload);
	write_mailbox_payload(mailbox, TERRA_SST_MBOX_SEND_OFFSET, ipcPayload,
		payloadBytes);

	header = build_sst_ipc_header(TERRA_SST_IPC_CMD, TERRA_SST_TASK_ID_MEDIA,
		TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC, payloadBytes, true);
	mask_sst_busy_interrupt(shim);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;
	sLastHostIpcIpcxPosted =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);

	/*
	    Once IPCX is written, a lost or malformed response cannot prove that
	    firmware rejected the ring. Treat the allocation as owned by the DSP
	    so every later failure retains the pages until FREE or reset succeeds.
	*/
	sStreamAllocated = true;

	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		sLastHostIpcIpcd =
			*sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
		sLastHostIpcIsrx =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
		sLastHostIpcIsrd =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRD);
		sLastHostIpcPolls = poll + 1;

		if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0)
			break;
	}

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) == 0) {
		status = B_TIMED_OUT;
		goto out;
	}


	sLastHostIpcMboxStatus = read_sst_response_mailbox(mailbox,
		sLastHostIpcIpcd, sLastHostIpcMboxWords,
		sizeof(sLastHostIpcMboxWords) / sizeof(sLastHostIpcMboxWords[0]));

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);
	status = sLastHostIpcMboxStatus;
	if (status == B_OK)
		status = sst_ipc_response_status(sLastHostIpcIpcd,
			TERRA_SST_IPC_CMD);
	if (status == B_OK) {
		status = sst_alloc_response_status(sLastHostIpcIpcd,
			sLastHostIpcMboxWords,
			sizeof(sLastHostIpcMboxWords)
				/ sizeof(sLastHostIpcMboxWords[0]),
			&sLastStreamAllocResponseResult);
		sLastStreamAllocResponseStatus = status;
	}
out:
	sLastHostIpcStatus = status;
	return status;
}


static status_t
post_sst_start_stream_ipc(void)
{
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_ipc_dsp_header dspHeader = {};
	uint16 startData = 0;
	uint8 ipcPayload[12];
	uint64 header;
	uint64 ipcxAfter;
	uint32 payloadBytes;
	status_t status = B_OK;

	if (!sStreamAllocated)
		return B_NOT_ALLOWED;
	if (sStreamRunning)
		return B_BUSY;
	if (!sSstInterruptInstalled) {
		status_t interruptStatus = ensure_sst_interrupt_ready();
		if (interruptStatus != B_OK)
			return interruptStatus;
	}

	sLastHostIpcStatus = B_BUSY;
	sLastHostIpcMessage = TERRA_SST_IPC_CMD;
	sLastHostIpcCommand = TERRA_SST_IPC_IA_START_STREAM_MRFLD;
	sLastHostIpcTask = TERRA_SST_TASK_ID_MEDIA;
	sLastHostIpcPipe = TERRA_SST_PIPE_MEDIA1_IN;
	sLastHostIpcIpcxBefore = 0;
	sLastHostIpcIpcxPosted = 0;
	sLastHostIpcIpcd = 0;
	sLastHostIpcIsrx = 0;
	sLastHostIpcIsrd = 0;
	sLastHostIpcPolls = 0;
	sLastHostIpcMboxStatus = B_NO_INIT;
	memset(sLastHostIpcMboxWords, 0, sizeof(sLastHostIpcMboxWords));
	sLastHostIpcAckIsrx = 0;
	sLastHostIpcAckIpcd = 0;
	sLastHostIpcAckImrx = 0;
	sLastHostIpcPostAckIsrx = 0;
	sLastHostIpcPostAckIpcd = 0;

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, &mailbox);
	if (status != B_OK) {
		sLastHostIpcStatus = status;
		return status;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0
			|| (sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	fill_sst_dsp_header(&dspHeader, TERRA_SST_IPC_IA_START_STREAM_MRFLD,
		TERRA_SST_PIPE_MEDIA1_IN, sizeof(startData));
	memset(ipcPayload, 0, sizeof(ipcPayload));
	memcpy(ipcPayload, &dspHeader, sizeof(dspHeader));
	memcpy(ipcPayload + sizeof(dspHeader), &startData, sizeof(startData));

	payloadBytes = sizeof(dspHeader) + sizeof(startData);
	write_mailbox_payload(mailbox, TERRA_SST_MBOX_SEND_OFFSET, ipcPayload,
		payloadBytes);

	header = build_sst_ipc_header(TERRA_SST_IPC_CMD, TERRA_SST_TASK_ID_MEDIA,
		TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC, payloadBytes, false);
	reset_playback_interrupt_state();
	mask_sst_busy_interrupt(shim);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;
	sLastHostIpcIpcxPosted =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	ipcxAfter = sLastHostIpcIpcxPosted;

	/*
	    START has no response. Once posted, firmware may be running even if
	    host-side IPCX polling later times out. Publish the conservative state
	    while busy is masked so cleanup always sends DROP before FREE.
	*/
	sStreamRunning = true;

	/*
	    START_STREAM_MRFLD does not request a command response. Firmware
	    consumes IPCX and then reports playback progress asynchronously through
	    IPCD. Keep DSP-to-host busy masked until the bookkeeping state is ready;
	    otherwise the first period interrupt can race stream initialization.
	*/
	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		ipcxAfter = *sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
		sLastHostIpcPolls = poll + 1;

		if ((ipcxAfter & TERRA_SST_IPC_BUSY) == 0)
			break;
	}

	sLastHostIpcIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	sLastHostIpcIsrx = *sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
	sLastHostIpcIsrd = *sst_mmio64(shim, TERRA_SST_SHIM_ISRD);

	if ((ipcxAfter & TERRA_SST_IPC_BUSY) != 0) {
		status = B_TIMED_OUT;
	} else {
		unmask_sst_busy_interrupt(shim);
	}

out:
	sLastHostIpcStatus = status;
	return status;
}


static status_t
post_sst_drop_stream_ipc(void)
{
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_ipc_dsp_header dspHeader = {};
	uint64 header;
	uint64 ipcxAfter;
	uint64 pendingIpcd;
	uint64 discardedAckIsrx;
	uint64 discardedAckIpcd;
	uint64 discardedAckImrx;
	uint64 discardedPostAckIsrx;
	uint64 discardedPostAckIpcd;
	uint32 payloadBytes;
	status_t status = B_OK;

	if (!sStreamRunning)
		return B_OK;

	status = get_lpe_resource_mapping(TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, &shim);
	if (status != B_OK)
		return status;

	status = get_lpe_resource_mapping(TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, &mailbox);
	if (status != B_OK)
		return status;

	mask_sst_busy_interrupt(shim);
	pendingIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((pendingIpcd & TERRA_SST_IPC_BUSY) != 0) {
		/*
		    A final period notification can already be latched when Media
		    Server asks us to stop. It is no longer useful, but it must be
		    acknowledged before the command mailbox is reused.
		*/
		ack_sst_dsp_to_host_ipc(shim, pendingIpcd,
			*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
			&discardedAckIsrx, &discardedAckIpcd, &discardedAckImrx,
			&discardedPostAckIsrx, &discardedPostAckIpcd);
	}

	ipcxAfter = *sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	if ((ipcxAfter & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	fill_sst_dsp_header(&dspHeader, TERRA_SST_IPC_IA_DROP_STREAM_MRFLD,
		TERRA_SST_PIPE_MEDIA1_IN, 0);
	payloadBytes = sizeof(dspHeader);
	write_mailbox_payload(mailbox, TERRA_SST_MBOX_SEND_OFFSET, &dspHeader,
		payloadBytes);

	header = build_sst_ipc_header(TERRA_SST_IPC_CMD, TERRA_SST_TASK_ID_MEDIA,
		TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC, payloadBytes, false);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;

	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		ipcxAfter = *sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
		if ((ipcxAfter & TERRA_SST_IPC_BUSY) == 0)
			break;
	}

	if ((ipcxAfter & TERRA_SST_IPC_BUSY) != 0) {
		status = B_TIMED_OUT;
		goto out;
	}

	/*
	    Firmware can latch one final period notification between the initial
	    mailbox drain and completion of DROP. Consume it while busy remains
	    masked so the following FREE command cannot mistake an asynchronous
	    notification for its response.
	*/
	pendingIpcd = *sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
	if ((pendingIpcd & TERRA_SST_IPC_BUSY) != 0) {
		ack_sst_dsp_to_host_ipc(shim, pendingIpcd,
			*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
			&discardedAckIsrx, &discardedAckIpcd, &discardedAckImrx,
			&discardedPostAckIsrx, &discardedPostAckIpcd);
	}

	sStreamRunning = false;
	reset_playback_interrupt_state();

out:
	return status;
}


static status_t
post_sst_free_stream_ipc(void)
{
	terra_sst_ipc_dsp_header dspHeader = {};
	status_t status;

	if (!sStreamAllocated)
		return B_OK;
	if (sStreamRunning)
		return B_BUSY;

	/*
	    R52 FREE is a large IPC containing only the eight-byte DSP header.
	    It is blocking and response-required. No stream-data word follows it.
	*/
	fill_sst_dsp_header(&dspHeader, TERRA_SST_IPC_IA_FREE_STREAM_MRFLD,
		TERRA_SST_PIPE_MEDIA1_IN, 0);
	status = post_sst_blocking_command(TERRA_SST_IPC_CMD,
		TERRA_SST_TASK_ID_MEDIA, TERRA_SST_IPC_IA_FREE_STREAM_MRFLD,
		&dspHeader, sizeof(dspHeader));
	sLastHostIpcPipe = TERRA_SST_PIPE_MEDIA1_IN;
	if (status == B_OK)
		sStreamAllocated = false;
	return status;
}


static status_t
copy_sst_firmware_image(const uint8* firmware, size_t firmwareSize,
	uint32 copyFlags, uint32 selectedBlock, uint32 byteLimit,
	uint32 byteOffset)
{
	uint64 iramBytes = 0;
	uint64 dramBytes = 0;
	uint64 ddrBytes = 0;
	uint32 iramEnd = 0;
	uint32 dramEnd = 0;
	uint32 ddrEnd = 0;
	status_t status;
	bool dryRun;
	bool linuxLoad;
	bool sessionCopy;
	bool safeImage;
	bool headerOnly;
	uint32 postBootFlags;

	/*
	    Production firmware interface

	    The selected-block, map-only, reset-only, and post-boot write modes
	    belong to the historical crash-boundary campaign. Playback needs only
	    parser validation and the complete guarded Linux-format load. Refuse
	    every other write request before resource validation, reset, or MMIO.
	*/
	if (copyFlags != TERRA_SST_COPY_FLAG_DRY_RUN
			&& copyFlags != TERRA_SST_COPY_FLAG_SAFE_LOAD) {
		return B_NOT_ALLOWED;
	}
	if (selectedBlock != 0xffffffffU || byteLimit != 0xffffffffU
			|| byteOffset != 0) {
		return B_BAD_VALUE;
	}
	if (firmware == NULL)
		return B_BAD_VALUE;

	/*
	    Header-only operations: commands that should only be sent after
	    the firmware is already loaded and running.
	*/
	postBootFlags = copyFlags & TERRA_SST_COPY_FLAG_POST_BOOT;
	headerOnly = postBootFlags != 0 && copyFlags == postBootFlags;

	/*
	    Firmware loading and post-boot mailbox commands are separate
	    transactions. Combining them used to make the request look header-only,
	    silently discard the firmware payload, and execute only the first set
	    flag. Reject the mixed form so each stage has an unambiguous lifetime.
	*/
	if (postBootFlags != 0 && !headerOnly)
		return B_BAD_VALUE;

	if (headerOnly) {
		/*
		    These operations intentionally do not parse or copy firmware.
		    They may only run after a previous request has successfully
		    started the DSP and acknowledged init IPC.
		*/
		/* The production entry gate currently forbids this historical path.
		   Retain its input guard while the old diagnostic implementation exists. */
		// cppcheck-suppress knownConditionTrueFalse
		if (firmware != NULL || firmwareSize != 0
				|| selectedBlock != 0xffffffff
				|| byteLimit != 0xffffffff || byteOffset != 0) {
			return B_BAD_VALUE;
		}

		if (sSstRuntimeState < TERRA_SST_STATE_FIRMWARE_RUNNING)
			return B_NOT_ALLOWED;

		sLastFirmwareCopyFlags = copyFlags;
		sLastFirmwareSelectedBlock = selectedBlock;
		sLastFirmwareCopyStatus = B_OK;

		if ((copyFlags & TERRA_SST_COPY_FLAG_CONFIGURE_SSP) != 0
				&& !sSstSspConfigured) {
			status = post_sst_configure_ssp_ipc();
			if (status != B_OK)
				goto post_boot_failed;

			sSstSspConfigured = true;
			sSstRuntimeState = TERRA_SST_STATE_SSP_CONFIGURED;
		}

		if ((copyFlags & TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK) != 0
				&& !sSstPlaybackRouted) {
			if (!sSstSspConfigured) {
				status = B_NOT_ALLOWED;
				goto post_boot_failed;
			}

			status = post_sst_playback_route_ipcs();
			if (status != B_OK)
				goto post_boot_failed;

			sSstPlaybackRouted = true;
		}

		if ((copyFlags & TERRA_SST_COPY_FLAG_ALLOC_STREAM) != 0
				&& !sStreamAllocated) {
			status = post_sst_alloc_stream_ipc();
			if (status != B_OK)
				goto post_boot_failed;
		}

		if ((copyFlags & TERRA_SST_COPY_FLAG_START_STREAM) != 0
				&& !sStreamRunning) {
			status = post_sst_start_stream_ipc();
			if (status != B_OK)
				goto post_boot_failed;
		}

		if ((copyFlags & TERRA_SST_COPY_FLAG_START_STREAM) != 0) {
			status = ensure_sst_interrupt_ready();
			if (status != B_OK)
				goto post_boot_failed;
		}

		sLastFirmwareCopyStatus = B_OK;
		return B_OK;

post_boot_failed:
		sLastFirmwareCopyStatus = status;
		return status;
	}

	dryRun = (copyFlags & TERRA_SST_COPY_FLAG_DRY_RUN) != 0;
	linuxLoad = (copyFlags & TERRA_SST_COPY_FLAG_LINUX_LOAD) != 0;
	sessionCopy = (copyFlags & TERRA_SST_COPY_FLAG_SESSION_COPY) != 0;
	safeImage = (copyFlags & TERRA_SST_COPY_FLAG_SAFE_IMAGE) != 0;

	/*
	    Parser-only validation must be incapable of reaching hardware.
	    Requiring the dry-run flag by itself also prevents future action flags
	    from accidentally falling through to the reset, start, or IPC paths.
	*/
	if (dryRun
			&& (copyFlags != TERRA_SST_COPY_FLAG_DRY_RUN
				|| selectedBlock != 0xffffffff
				|| byteLimit != 0xffffffff || byteOffset != 0)) {
		return B_BAD_VALUE;
	}

	/*
	    Raw DRAM/DDR mapping safety

	    The 2026-07-22 KDL was first attributed to physical DRAM mapping, but
	    its stack later proved that set_resource_snapshot() took a write
	    spinlock with interrupts enabled. That locking bug is fixed in the LPE
	    owner. Broad firmware memory is enabled only for Linux-shaped or
	    explicitly guarded image transactions after validating the exact
	    ACPI-owned LPE and firmware resources. Experimental selected mappings
	    remain subject to the conservative bring-up restrictions.
	*/
	if (!dryRun && (copyFlags
			& (TERRA_SST_COPY_FLAG_DRAM | TERRA_SST_COPY_FLAG_DDR)) != 0) {
		if ((!linuxLoad && !safeImage)
				|| validate_owned_lpe_resources(NULL) != B_OK) {
			return B_NOT_ALLOWED;
		}
	}

	if ((copyFlags & ~TERRA_SST_COPY_FLAG_VALID) != 0
			|| ((copyFlags & TERRA_SST_COPY_FLAG_ALL) == 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) == 0
				&& !dryRun
				&& copyFlags != TERRA_SST_COPY_FLAG_RESET_FIRST)
			|| (!dryRun
				&& (copyFlags & TERRA_SST_COPY_FLAG_ALL) != 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) == 0
				&& !sessionCopy)
			|| (!dryRun
				&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) != 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) == 0)
			|| (!dryRun
				&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) != 0
				&& ((copyFlags & TERRA_SST_COPY_FLAG_ALL)
					!= TERRA_SST_COPY_FLAG_ALL
					|| (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) == 0))
			|| ((copyFlags & TERRA_SST_COPY_FLAG_IPC_VERSION) != 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) == 0)
			|| ((copyFlags & TERRA_SST_COPY_FLAG_ALLOC_STREAM) != 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) == 0)
			|| ((copyFlags & TERRA_SST_COPY_FLAG_START_STREAM) != 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) == 0)
			|| ((copyFlags & TERRA_SST_COPY_FLAG_CONFIGURE_SSP) != 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) == 0)
			|| ((copyFlags & TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK) != 0
				&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) == 0)) {
		return B_BAD_VALUE;
	}

	if (sessionCopy
			&& ((copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) != 0
				|| selectedBlock == 0xffffffff
				|| (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_IPC_VERSION) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ALLOC_STREAM) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_START_STREAM) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK) != 0)) {
		return B_BAD_VALUE;
	}

	if (sessionCopy && sLastShimResetStatus != B_OK)
		return B_NOT_ALLOWED;

	if (linuxLoad
			&& (byteLimit != 0xffffffff
				|| byteOffset != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ALL)
					!= TERRA_SST_COPY_FLAG_ALL
				|| (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) == 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_SESSION_COPY) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_DRY_RUN) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ALLOC_STREAM) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_START_STREAM) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK) != 0)) {
		return B_BAD_VALUE;
	}

	if (linuxLoad
			&& (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) != 0
			&& selectedBlock != 0xffffffff) {
		return B_BAD_VALUE;
	}

	/*
	    Broad all-block Linux copy sequences are still unsafe in this
	    Haiku-owned path. Keep this refusal to match the proven recovery
	    behavior: use selected-block or selected-range write steps after
	    validating each target region, or use the guarded Terra request whose
	    SAFE_IMAGE flag authorizes the exact proven Linux word-copy sequence.
	    That guarded Linux sequence must not inspect or rewrite payload blocks.
	*/
	if (!dryRun && !safeImage && (copyFlags & TERRA_SST_COPY_FLAG_LINUX_LOAD) != 0
			&& selectedBlock == 0xffffffff
			&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0
			&& byteLimit == 0xffffffffU
			&& byteOffset == 0) {
		return B_NOT_ALLOWED;
	}

	if (safeImage
			&& (byteLimit != 0xffffffff
				|| byteOffset != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ALL)
					!= TERRA_SST_COPY_FLAG_ALL
				|| (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) == 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_SESSION_COPY) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_DRY_RUN) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_IPC_VERSION) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ALLOC_STREAM) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_START_STREAM) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_CONFIGURE_SSP) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK) != 0)) {
		return B_BAD_VALUE;
	}

	/*
	    Full DDR-only copying is disabled until block 2 is isolated. The last
	    full-DDR attempt reached copy_firmware_block() and faulted in kernel
	    space, while selected block 1 and block 18 copies survived. Keeping DDR
	    writes selected-only makes the next target run recoverable and keeps the
	    fault line narrow.
	*/
	if (!dryRun
			&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0
			&& !safeImage
			&& !linuxLoad
			&& (copyFlags & TERRA_SST_COPY_FLAG_DDR) != 0
			&& selectedBlock == 0xffffffff) {
		return B_NOT_ALLOWED;
	}

	/*
	    Keep experimental broad-copy modes selected-block-only. The real
	    Linux-load transaction is the exception because it has already passed
	    exact ACPI-owner validation above and must copy the complete image
	    before releasing DSP reset.
	*/
	if (!dryRun
			&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0
			&& !safeImage
			&& !linuxLoad
			&& selectedBlock == 0xffffffff
			&& (copyFlags & TERRA_SST_COPY_FLAG_ALL) != 0) {
		return B_NOT_ALLOWED;
	}

	sLastFirmwareCopyFlags = copyFlags;
	sLastFirmwareSelectedBlock = selectedBlock;
	sLastFirmwareCopyStatus = B_BUSY;
	sLastFirmwareModuleIndex = 0xffffffff;
	sLastFirmwareBlockIndex = 0xffffffff;
	sLastFirmwareBlockType = 0xffffffff;
	sLastFirmwareBlockOffset = 0xffffffff;
	sLastFirmwareBlockSize = 0;
	sLastFirmwareBlockByteLimit = byteLimit;
	sLastFirmwareBlockByteOffset = byteOffset;
	sLastFirmwareCopyProgress = 0;
	sLastFirmwareCopyProgressTarget = 0;
	sLastFirmwareCopyPhysicalAddress = 0;
	sLastHostIpcStatus = B_NO_INIT;
	sLastHostIpcMboxStatus = B_NO_INIT;
	sLastFirmwareIramBytes = 0;
	sLastFirmwareDramBytes = 0;
	sLastFirmwareDdrBytes = 0;
	sLastFirmwareIramEnd = 0;
	sLastFirmwareDramEnd = 0;
	sLastFirmwareDdrEnd = 0;
	sLastFirmwareZeroFillBytes = 0;
	sLastFirmwareZeroFillWrittenBytes = 0;
	sLastFirmwareZeroFillSkippedBytes = 0;
	sLastFirmwareZeroFillLastType = 0xffffffff;
	sLastFirmwareZeroFillLastOffset = 0xffffffff;
	sLastFirmwareZeroFillLastSize = 0;
	sLastFirmwareZeroFillLastFileOffset = 0;
	sLastFirmwareMapStatus = B_NO_INIT;
	sLastFirmwareMapPhysical = 0;
	sLastFirmwareMapVirtual = 0;
	sLastFirmwareMapSize = 0;
	sLastFirmwareWriteVirtual = 0;
	sLastFirmwareMapPageOffset = 0;

	status = build_sst_firmware_copy_plan(firmware, firmwareSize, copyFlags,
		selectedBlock, byteLimit, byteOffset);
	if (status != B_OK) {
		sLastFirmwarePlanStatus = status;
		return status;
	}

	/*
	    Linux builds its firmware memcpy list before resetting the DSP, then
	    consumes that list without parsing firmware headers again. The fixed
	    Terra plan above serves the same purpose. The ACPI owner has already
	    established Linux-shaped lifetime mappings for every SST resource.
	    After reset, this request copies complete dwords from its kernel-owned
	    firmware buffer through those stable mappings.
	*/
	if (!dryRun && (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) != 0) {
		status = reset_sst_dsp_for_firmware_copy();
		if (status != B_OK)
			return status;

		sSstRuntimeState = TERRA_SST_STATE_RESET;
	}

	for (uint32 planIndex = 0; planIndex < sFirmwareCopyPlanCount;
			planIndex++) {
		const terra_sst_firmware_plan_entry* entry
			= &sFirmwareCopyPlan[planIndex];
		uint32 copiedBlockOffset;
		uint32 copiedBlockSize;
		uint32 copiedBlockEnd;
		size_t copiedSourceOffset;
		bool zeroFill;

		if (safeImage && selectedBlock != 0xffffffff
				&& entry->blockIndex > selectedBlock) {
			continue;
		}

		if (!safeImage && selectedBlock != 0xffffffff
				&& entry->blockIndex != selectedBlock) {
			continue;
		}

		/*
		    Custom-info blocks carry firmware metadata rather than a RAM
		    destination. Their offset is the 0xffffffff sentinel, so it must
		    not participate in copy-range arithmetic during parser-only
		    validation.
		*/
		if (entry->blockType == TERRA_SST_RAM_CUSTOM_INFO)
			continue;

		if (!dryRun
				&& !should_copy_firmware_block(entry->blockType, copyFlags)) {
			continue;
		}

		sLastFirmwareModuleIndex = entry->moduleIndex;
		sLastFirmwareBlockIndex = entry->blockIndex;
		sLastFirmwareBlockType = entry->blockType;
		sLastFirmwareBlockOffset = entry->ramOffset;
		sLastFirmwareBlockSize = entry->size;

		copiedBlockOffset = entry->ramOffset;
		copiedBlockSize = entry->size;
		copiedSourceOffset = entry->sourceOffset;
		zeroFill = false;

		if (!dryRun) {
			if (linuxLoad) {
				/*
				    Match Linux __iowrite32_copy(): only complete dwords
				    contribute to the hardware copy and accounting.
				*/
				copiedBlockSize &= ~TERRA_SST_MMIO_WORD_MASK;
			} else {
				uint32 windowOffset;

				status = get_firmware_copy_window(entry->size, byteLimit,
					byteOffset, &windowOffset, &copiedBlockSize);
				if (status != B_OK)
					return status;

				if (windowOffset > 0xffffffffU - copiedBlockOffset)
					return B_BAD_VALUE;
				copiedBlockOffset += windowOffset;

				if (static_cast<size_t>(windowOffset)
						> static_cast<size_t>(-1) - copiedSourceOffset) {
					return B_BAD_VALUE;
				}
				copiedSourceOffset += static_cast<size_t>(windowOffset);
			}

			/*
			    Linux mode must not classify or rewrite firmware payloads.
			    The proven 2026-05-18 loader copied size / 4 words for every
			    non-custom block. Later safe-image code added a whole-block
			    zero scan here; KDL now confirms that scan faulted before
			    reset or MMIO. Keep zero-fill experiments outside the Linux
			    loader path.
			*/
			if (!linuxLoad && copiedBlockSize != 0) {
				uint32 zeroFillWriteSize;

				status = get_firmware_zero_fill_write_size(firmware,
					firmwareSize, copiedSourceOffset, entry->blockType,
					copiedBlockOffset, copiedBlockSize, false,
					selectedBlock != 0xffffffff && !safeImage, &zeroFill,
					&zeroFillWriteSize);
				if (status != B_OK)
					return status;
				if (zeroFill)
					copiedBlockSize = zeroFillWriteSize;
			}

			if (!linuxLoad && safeImage && copiedBlockSize != 0
					&& entry->blockType == TERRA_SST_RAM_DDR) {
				status = limit_known_safe_ddr_write_size(copiedBlockOffset,
					copiedBlockSize, byteOffset, &copiedBlockSize);
				if (status != B_OK)
					return status;
			}

			status = copy_firmware_block(firmware, firmwareSize,
				entry->sourceOffset, entry->blockType, entry->ramOffset,
				entry->size, copyFlags, byteLimit, byteOffset,
				selectedBlock != 0xffffffff && !safeImage);
			if (status != B_OK)
				return status;

			if (zeroFill) {
				sLastFirmwareCopyProgressTarget = copiedBlockSize;
				sLastFirmwareCopyProgress = copiedBlockSize;
			}
		}

		if (copiedBlockOffset > 0xffffffffU - copiedBlockSize)
			return B_BAD_VALUE;
		copiedBlockEnd = copiedBlockOffset + copiedBlockSize;

		switch (entry->blockType) {
			case TERRA_SST_RAM_IRAM:
				iramBytes += copiedBlockSize;
				if (copiedBlockEnd > iramEnd)
					iramEnd = copiedBlockEnd;
				break;
			case TERRA_SST_RAM_DRAM:
				dramBytes += copiedBlockSize;
				if (copiedBlockEnd > dramEnd)
					dramEnd = copiedBlockEnd;
				break;
			case TERRA_SST_RAM_DDR:
				ddrBytes += copiedBlockSize;
				if (copiedBlockEnd > ddrEnd)
					ddrEnd = copiedBlockEnd;
				break;
			default:
				break;
		}
	}

	if (!dryRun && (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) != 0) {
		status = write_sst_dccm_config();
		if (status != B_OK)
			return status;

		status = start_sst_dsp_after_firmware_copy();
		if (status != B_OK)
			return status;

		if (sLastIpcAckStatus == B_OK)
			sSstRuntimeState = TERRA_SST_STATE_FIRMWARE_RUNNING;
	}

	if (!dryRun && (copyFlags & TERRA_SST_COPY_FLAG_IPC_VERSION) != 0)
		(void)post_sst_get_fw_version_ipc();

	/*
	    Note: post-boot IPCs moved to header-only section above to
	    ensure they don't trigger firmware parsing/copying regressions.
	*/

	sLastFirmwareIramBytes = iramBytes;
	sLastFirmwareDramBytes = dramBytes;
	sLastFirmwareDdrBytes = ddrBytes;
	sLastFirmwareIramEnd = iramEnd;
	sLastFirmwareDramEnd = dramEnd;
	sLastFirmwareDdrEnd = ddrEnd;
	sLastFirmwareCopyStatus = B_OK;
	if (!dryRun && (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) == 0
			&& (copyFlags & TERRA_SST_COPY_FLAG_ALL) != 0) {
		sSstRuntimeState = TERRA_SST_STATE_FIRMWARE_COPIED;
	}

	if (dryRun) {
		dprintf(DRIVER_NAME ": validated SST firmware image: iram=%" B_PRIu64
			" dram=%" B_PRIu64 " ddr=%" B_PRIu64 "\n",
			iramBytes, dramBytes, ddrBytes);
	} else {
		dprintf(DRIVER_NAME ": copied SST firmware blocks: iram=%" B_PRIu64
			" dram=%" B_PRIu64 " ddr=%" B_PRIu64 "\n",
			iramBytes, dramBytes, ddrBytes);
	}

	return B_OK;
}


/*
    Normal Media Kit startup reaches GET_BUFFERS before BUFFER_EXCHANGE.
    Load the installed image there, while file I/O cannot delay the period
    exchange loop. Diagnostic opens and reads never start or reset the DSP.

    The operation semaphore covers the whole transaction. Latch a failed
    attempt so repeated setup requests cannot hammer a stalled DSP. An
    explicit safe-load after correcting the firmware remains the recovery
    path: a running image always takes precedence over the failed latch.
*/
static status_t
ensure_firmware_loaded_locked(void)
{
	if (sSstRuntimeState >= TERRA_SST_STATE_FIRMWARE_RUNNING)
		return B_OK;
	if (sStreamAllocated || sStreamRunning)
		return B_BUSY;
	if (sFirmwareAutoLoadAttempted)
		return sFirmwareAutoLoadStatus == B_OK ? B_NO_INIT : sFirmwareAutoLoadStatus;

	/* An unattached resource owner can become available on a later open. */
	status_t status = validate_owned_lpe_resources(NULL);
	if (status != B_OK)
		return status;

	sFirmwareAutoLoadAttempted = true;
	sFirmwareAutoLoadStatus = B_BUSY;
	uint8* firmware = NULL;
	size_t size = 0;
	status = terra_read_sst_firmware(&firmware, &size, sFirmwareAutoLoadPath,
		sizeof(sFirmwareAutoLoadPath));
	if (status == B_OK) {
		status = copy_sst_firmware_image(firmware, size,
			TERRA_SST_COPY_FLAG_SAFE_LOAD, 0xffffffffU, 0xffffffffU, 0);
	}
	free(firmware);
	sFirmwareAutoLoadStatus = status;
	dprintf(DRIVER_NAME ": firmware autoload: status=0x%08" B_PRIx32
		" path=%s\n", status_to_report_word(status), sFirmwareAutoLoadPath);
	return status;
}


static status_t TERRA_MAYBE_UNUSED
// cppcheck-suppress unusedFunction
append_lpe_mmio_snapshot(char* buffer, size_t bufferSize)
{
	terra_sst_lpe_resource_snapshot snapshot;
	size_t offset;
	int written;
	status_t status;

	if (buffer == NULL || bufferSize == 0)
		return B_BAD_VALUE;
	status = terra_sst_lpe_get_resource_snapshot(&snapshot);
	if (status != B_OK)
		return status;
	if (!snapshot.attached || snapshot.resourceStatus != B_OK)
		return B_NO_INIT;

	offset = strlen(buffer);
	if (offset >= bufferSize)
		return B_BUFFER_OVERFLOW;

	written = snprintf(buffer + offset, bufferSize - offset,
		"lpe_acpi_path: \\\\_SB.PCI0.LPEA\n"
		"lpe_base: base=0x%016" B_PRIxPHYSADDR
		" length=0x%016" B_PRIxPHYSADDR
		"\n"
		"lpe_ddr_resource: base=0x%016" B_PRIxPHYSADDR
		" length=0x%016" B_PRIxPHYSADDR "\n"
		"lpe_irq_count: %" B_PRIu32 "\n"
		"lpe_offsets: dma0=0x%05x dma1=0x%05x ssp2=0x%05x "
		"iram=0x%05x dram=0x%05x shim=0x%05x mbox=0x%05x\n",
		snapshot.lpeBase, snapshot.lpeSize,
		snapshot.firmwareBase, snapshot.firmwareSize, snapshot.irqCount,
		TERRASOUND_LPE_DMA0_OFFSET, TERRASOUND_LPE_DMA1_OFFSET,
		TERRASOUND_LPE_SSP2_OFFSET, TERRASOUND_LPE_IRAM_OFFSET,
		TERRASOUND_LPE_DRAM_OFFSET, TERRASOUND_LPE_SHIM_OFFSET,
		TERRASOUND_LPE_MBOX_OFFSET);
	if (written < 0 || static_cast<size_t>(written) >= bufferSize - offset)
		return B_BUFFER_OVERFLOW;

	/*
	    Read-only MMIO snapshots

	    Linux's Atom SST driver treats the first ACPI memory resource as the
	    LPE base and maps functional blocks at fixed offsets. We only read a
	    few 32-bit words from those blocks so we can identify which areas are
	    live before implementing firmware loading or SSP2 transport.

	    The C202S uses the Cherry Trail/Braswell SST path. Linux selects the
	    cht-bsw-rt5645 machine driver, maps this hardware through the Atom SST
	    ACPI driver, and names the required firmware image
	    intel/fw_sst_22a8.bin. Keeping these facts in the report makes each
	    boot log useful even when the driver is copied away from these notes.
	*/
	status = append_register_block(buffer, bufferSize, "lpe_shim_snapshot",
		snapshot.lpeBase + TERRASOUND_LPE_SHIM_OFFSET,
		B_PAGE_SIZE);
	if (status != B_OK)
		return status;

	status = append_register_block(buffer, bufferSize, "lpe_ssp2_snapshot",
		snapshot.lpeBase + TERRASOUND_LPE_SSP2_OFFSET,
		B_PAGE_SIZE);
	if (status != B_OK)
		return status;

	return append_register_block(buffer, bufferSize, "lpe_mbox_snapshot",
		snapshot.lpeBase + TERRASOUND_LPE_MBOX_OFFSET,
		B_PAGE_SIZE);
}


/* ------------------------------------------------------------------------- */
/* Device module                                                             */
/* ------------------------------------------------------------------------- */

static status_t legacy_write_locked(void* cookie, off_t position,
	const void* buffer, size_t* _numBytes);


static status_t
initialize_sst_operation_lock(void)
{
	if (sSstOperationLockInitialized)
		return B_OK;

	sSstOperationSemaphore = create_sem(1, "terra SST operations");
	if (sSstOperationSemaphore < B_OK)
		return sSstOperationSemaphore;

	sSstOperationLockInitialized = true;
	/* A new attachment gets one automatic attempt; a close/open pair does not. */
	sFirmwareAutoLoadAttempted = false;
	sFirmwareAutoLoadStatus = B_NO_INIT;
	sFirmwareAutoLoadPath[0] = '\0';
	sPlaybackOwner = NULL;
	return B_OK;
}


static status_t
terra_sound_init_device(void* cookie, void** _device)
{
	if (cookie == NULL || _device == NULL)
		return B_BAD_VALUE;

	*_device = cookie;
	return B_OK;
}


static void
terra_sound_uninit_device(void* cookie)
{
	(void)cookie;
}


static status_t
terra_sound_open(void* cookie, const char* path, int flags, void** _cookie)
{
	(void)path;
	(void)flags;
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);
	status_t status;

	if (device == NULL || _cookie == NULL)
		return B_BAD_VALUE;
	*_cookie = NULL;
	if (!sSstOperationLockInitialized)
		return B_NO_INIT;

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK)
		return status;
	status = confirm_codec_serialized(device);
	if (status != B_OK) {
		release_sem(sSstOperationSemaphore);
		dprintf(DRIVER_NAME ": RT5650 confirmation failed: %" B_PRId32 "\n",
			status);
		return status;
	}

	if (device->openCount == 0xffffffffU) {
		release_sem(sSstOperationSemaphore);
		return B_BUSY;
	}
	terra_sound_cookie* opened = static_cast<terra_sound_cookie*>(
		calloc(1, sizeof(terra_sound_cookie)));
	if (opened == NULL) {
		release_sem(sSstOperationSemaphore);
		return B_NO_MEMORY;
	}
	opened->device = device;
	device->openCount++;
	release_sem(sSstOperationSemaphore);
	*_cookie = opened;
	return B_OK;
}


/*
    Final-close playback shutdown

    This function is called with sSstOperationSemaphore held. The codec is
    powered down first while its transport clocks remain available. DROP
    then stops DMA, FREE transfers ownership of the ring back to the host,
    and DAPM-equivalent commands remove the route and SSP.

    The interrupt handler is removed before DROP. This gives the polling
    cleanup path sole ownership of IPCD while it drains the last period
    notification and waits for command responses.

    DMA pages are released only after FREE succeeds. If DROP or FREE fails,
    the pages remain allocated because firmware may still own their physical
    addresses.
*/
static status_t
shutdown_playback_locked(terra_sound_device* device)
{
	status_t firstError = B_OK;
	status_t codecStatus;
	status_t status;

	if (device == NULL)
		return B_BAD_VALUE;

	/*
	    Codec mute, depop, and amplifier shutdown require the existing clock
	    and signal path. Finish them before DROP/FREE and route/SSP teardown.
	    The operation lock precedes the codec lock, as it does at startup.
	    Even if I2C fails, stop DMA, but retain the route and clocks until a
	    later explicit shutdown can finish the analog sequence.
	*/
	codecStatus = stop_codec_playback_serialized(device);
	if (codecStatus != B_OK)
		firstError = codecStatus;
	teardown_sst_interrupt();

	status = post_sst_drop_stream_ipc();
	if (status != B_OK) {
		if (firstError == B_OK)
			firstError = status;
	} else {
		status = post_sst_free_stream_ipc();
		if (status != B_OK) {
			if (firstError == B_OK)
				firstError = status;
		} else if (firstError == B_OK && sSstPlaybackRouted) {
			status = post_sst_playback_unroute_ipcs();
			if (status == B_OK)
				sSstPlaybackRouted = false;
			else
				firstError = status;
		}

		if (firstError == B_OK && sSstSspConfigured) {
			status = post_sst_hw_set_ssp_ipc(false);
			if (status == B_OK)
				status = post_sst_vb_idle_ipc();
			if (status == B_OK)
				sSstSspConfigured = false;
			else
				firstError = status;
		}
	}

	if (!sStreamAllocated && !sStreamRunning)
		release_stream_buffer();

	if (firstError == B_OK) {
		sSstPipelineAttempted = false;
		sSstPipelineStatus = B_NO_INIT;
		sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_NONE;
		if (sSstRuntimeState >= TERRA_SST_STATE_FIRMWARE_RUNNING)
			sSstRuntimeState = TERRA_SST_STATE_FIRMWARE_RUNNING;
	} else {
		sSstPipelineAttempted = true;
		sSstPipelineStatus = firstError;
	}

	return firstError;
}


static status_t
terra_sound_close(void* cookie)
{
	terra_sound_cookie* opened = static_cast<terra_sound_cookie*>(cookie);
	status_t status;

	if (opened == NULL || opened->device == NULL)
		return B_BAD_VALUE;
	terra_sound_device* device = opened->device;
	if (!sSstOperationLockInitialized)
		return B_NO_INIT;

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK)
		return status;

	if (opened->closed || device->openCount == 0) {
		release_sem(sSstOperationSemaphore);
		return B_BAD_VALUE;
	}

	opened->closed = true;
	device->openCount--;
	if (sPlaybackOwner == opened || device->openCount == 0)
		status = shutdown_playback_locked(device);
	else
		status = B_OK;
	/*
	    A diagnostic reader must not prolong the PCM owner's DMA lifetime.
	    Failed shutdown retains the pages and stream flags, but never a
	    pointer to a cookie that devfs is about to free. GET_BUFFERS rejects
	    an orphaned live stream until shutdown or explicit recovery succeeds.
	*/
	if (sPlaybackOwner == opened)
		sPlaybackOwner = NULL;

	release_sem(sSstOperationSemaphore);
	return status;
}


static status_t
terra_sound_free(void* cookie)
{
	free(cookie);
	return B_OK;
}


static status_t
terra_sound_read(void* cookie, off_t position, void* buffer, size_t* _numBytes)
{
	terra_sound_cookie* opened = static_cast<terra_sound_cookie*>(cookie);
	if (opened == NULL || opened->device == NULL)
		return B_BAD_VALUE;
	terra_sound_device* device = opened->device;
	char* report = sDeviceReport;
	size_t reportLength;
	size_t available;
	status_t status;

	if (_numBytes == NULL)
		return B_BAD_VALUE;
	if (*_numBytes == 0)
		return B_OK;
	if (buffer == NULL) {
		*_numBytes = 0;
		return B_BAD_VALUE;
	}
	if (!sSstOperationLockInitialized) {
		*_numBytes = 0;
		return B_NO_INIT;
	}
	if (position < 0) {
		*_numBytes = 0;
		return B_BAD_VALUE;
	}

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK) {
		*_numBytes = 0;
		return status;
	}
	memset(report, 0, TERRA_SOUND_DEVICE_REPORT_SIZE);
	status = build_report(device, report, TERRA_SOUND_DEVICE_REPORT_SIZE);
	if (status != B_OK) {
		release_sem(sSstOperationSemaphore);
		return status;
	}

	reportLength = strlen(report);
	if (static_cast<uint64>(position) >= reportLength) {
		*_numBytes = 0;
		release_sem(sSstOperationSemaphore);
		return B_OK;
	}

	available = reportLength - static_cast<size_t>(position);
	if (*_numBytes > available)
		*_numBytes = available;

	status = terra_copy_to_user(buffer, report + position, *_numBytes);
	if (status != B_OK) {
		*_numBytes = 0;
		release_sem(sSstOperationSemaphore);
		return B_BAD_ADDRESS;
	}

	release_sem(sSstOperationSemaphore);
	return B_OK;
}


static status_t
terra_multi_get_description(void* arg)
{
	multi_description description;
	multi_channel_info channels[2];
	multi_channel_info* userChannels;
	int32 requestedChannels;
	int32 returnedChannels;

	if (arg == NULL
			|| terra_copy_from_user(&description, arg, sizeof(description)) != B_OK) {
		return B_BAD_ADDRESS;
	}

	userChannels = description.channels;
	requestedChannels = description.request_channel_count;
	if (requestedChannels < 0)
		return B_BAD_VALUE;

	description = multi_description();
	description.info_size = sizeof(description);
	description.interface_version = B_CURRENT_INTERFACE_VERSION;
	description.interface_minimum = B_MINIMUM_INTERFACE_VERSION;
	strlcpy(description.friendly_name, "Terra internal audio",
		sizeof(description.friendly_name));
	strlcpy(description.vendor_info, "Intel SST / Realtek RT5650",
		sizeof(description.vendor_info));
	description.output_channel_count = 2;
	description.output_rates = B_SR_48000;
	description.output_formats = B_FMT_16BIT;
	description.lock_sources = B_MULTI_LOCK_INTERNAL;
	description.interface_flags = B_MULTI_INTERFACE_PLAYBACK;
	description.start_latency = TERRA_SST_TEST_PCM_PERIOD_FRAMES * 1000000LL
		/ TERRA_SST_TEST_SAMPLE_RATE;
	description.channels = userChannels;

	returnedChannels = requestedChannels < 2 ? requestedChannels : 2;
	description.request_channel_count = returnedChannels;

	memset(channels, 0, sizeof(channels));
	channels[0].channel_id = 0;
	channels[0].kind = B_MULTI_OUTPUT_CHANNEL;
	channels[0].designations = B_CHANNEL_LEFT | B_CHANNEL_STEREO_BUS;
	channels[0].connectors = B_CHANNEL_ANALOG_HEADER;
	channels[1].channel_id = 1;
	channels[1].kind = B_MULTI_OUTPUT_CHANNEL;
	channels[1].designations = B_CHANNEL_RIGHT | B_CHANNEL_STEREO_BUS;
	channels[1].connectors = B_CHANNEL_ANALOG_HEADER;

	if (terra_copy_to_user(arg, &description, sizeof(description)) != B_OK)
		return B_BAD_ADDRESS;
	if (returnedChannels > 0
			&& (userChannels == NULL
				|| terra_copy_to_user(userChannels, channels,
					static_cast<size_t>(returnedChannels)
						* sizeof(channels[0])) != B_OK)) {
		return B_BAD_ADDRESS;
	}

	return B_OK;
}


static status_t
terra_multi_get_enabled_channels(void* arg)
{
	multi_channel_enable enable;
	uchar* userBits;
	uchar bits = 0x03;

	if (arg == NULL || terra_copy_from_user(&enable, arg, sizeof(enable)) != B_OK)
		return B_BAD_ADDRESS;

	userBits = enable.enable_bits;
	if (userBits == NULL || terra_copy_to_user(userBits, &bits, sizeof(bits)) != B_OK)
		return B_BAD_ADDRESS;

	enable.info_size = sizeof(enable);
	enable.lock_source = B_MULTI_LOCK_INTERNAL;
	enable.lock_data = 0;
	enable.timecode_source = 0;
	if (terra_copy_to_user(arg, &enable, sizeof(enable)) != B_OK)
		return B_BAD_ADDRESS;

	return B_OK;
}


static status_t
terra_multi_set_enabled_channels(const void* arg)
{
	multi_channel_enable enable;
	uchar bits;

	if (arg == NULL || terra_copy_from_user(&enable, arg, sizeof(enable)) != B_OK)
		return B_BAD_ADDRESS;
	if (enable.enable_bits == NULL
			|| terra_copy_from_user(&bits, enable.enable_bits, sizeof(bits)) != B_OK) {
		return B_BAD_ADDRESS;
	}

	/*
	    Terra's internal speaker path is a fixed stereo SSP link. The DSP
	    route cannot independently disable one side without rebuilding the
	    firmware graph, so both channels must remain enabled.
	*/
	if ((bits & 0x03) != 0x03)
		return B_NOT_SUPPORTED;

	return B_OK;
}


static status_t
terra_multi_get_global_format(void* arg)
{
	multi_format_info format;

	if (arg == NULL || terra_copy_from_user(&format, arg, sizeof(format)) != B_OK)
		return B_BAD_ADDRESS;

	format = multi_format_info();
	format.info_size = sizeof(format);
	format.output_latency = TERRA_SST_TEST_PCM_PERIOD_FRAMES * 1000000LL
		/ TERRA_SST_TEST_SAMPLE_RATE;
	format.output.rate = B_SR_48000;
	format.output.cvsr = TERRA_SST_TEST_SAMPLE_RATE;
	format.output.format = B_FMT_16BIT;

	if (terra_copy_to_user(arg, &format, sizeof(format)) != B_OK)
		return B_BAD_ADDRESS;
	return B_OK;
}


static status_t
terra_multi_set_global_format(void* arg)
{
	multi_format_info format;

	if (arg == NULL || terra_copy_from_user(&format, arg, sizeof(format)) != B_OK)
		return B_BAD_ADDRESS;
	if (format.output.rate != B_SR_48000
			|| format.output.format != B_FMT_16BIT) {
		return B_NOT_SUPPORTED;
	}

	format.output_latency = TERRA_SST_TEST_PCM_PERIOD_FRAMES * 1000000LL
		/ TERRA_SST_TEST_SAMPLE_RATE;
	format.output.cvsr = TERRA_SST_TEST_SAMPLE_RATE;
	if (terra_copy_to_user(arg, &format, sizeof(format)) != B_OK)
		return B_BAD_ADDRESS;
	return B_OK;
}


static status_t
terra_multi_list_mix_controls(void* arg)
{
	multi_mix_control_info controls;

	if (arg == NULL || terra_copy_from_user(&controls, arg, sizeof(controls)) != B_OK)
		return B_BAD_ADDRESS;

	/*
	    Route setup uses unity SST/DAC gain and independent board-limited
	    output gains: -6 dB for speakers, -13.5 dB for headphones. These are
	    programmed directly; there is no separate Media Kit hardware-mixer
	    state that can leave the speaker control muted. Mutable controls need
	    serialized codec setters and the speaker-volume RC-clock sequence
	    before they can be advertised here.
	*/
	controls.control_count = 0;
	if (terra_copy_to_user(arg, &controls, sizeof(controls)) != B_OK)
		return B_BAD_ADDRESS;
	return B_OK;
}


static status_t
terra_multi_get_buffers(terra_sound_cookie* opened, void* arg)
{
	multi_buffer_list list;
	buffer_desc* userRows[TERRA_SST_TEST_PCM_PERIOD_COUNT];
	buffer_desc descriptors[2];
	if (!sSstOperationLockInitialized)
		return B_NO_INIT;
	status_t status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK)
		return status;

	sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_COPY_REQUEST;
	sLastMultiBufferSetupStatus = B_BUSY;
	if (opened == NULL || opened->closed) {
		status = B_BAD_VALUE;
		goto out;
	}
	if ((sPlaybackOwner != NULL && sPlaybackOwner != opened)
			|| sStreamRunning || (sPlaybackOwner == NULL && sStreamAllocated)) {
		status = B_BUSY;
		goto out;
	}
	if (arg == NULL || terra_copy_from_user(&list, arg, sizeof(list)) != B_OK) {
		status = B_BAD_ADDRESS;
		goto out;
	}
	if (list.request_playback_buffers
			< static_cast<int32>(TERRA_SST_TEST_PCM_PERIOD_COUNT)
			|| list.request_playback_channels < 2
			|| list.playback_buffers == NULL) {
		status = B_BAD_VALUE;
		goto out;
	}

	sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_COPY_ROWS;
	if (terra_copy_from_user(static_cast<void*>(userRows),
			static_cast<const void*>(list.playback_buffers),
			sizeof(userRows)) != B_OK) {
		status = B_BAD_ADDRESS;
		goto out;
	}

	sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_VALIDATE_ROW;
	for (uint32 index = 0; index < TERRA_SST_TEST_PCM_PERIOD_COUNT; index++) {
		if (userRows[index] == NULL) {
			status = B_BAD_ADDRESS;
			goto out;
		}
	}

	sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_FIRMWARE;
	status = ensure_firmware_loaded_locked();
	if (status != B_OK)
		goto out;

	sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_PREPARE_AREA;
	status = prepare_stream_test_buffer(false);
	if (status != B_OK) {
		sLastMultiBufferSetupStatus = status;
		goto out;
	}
	/* Even a later user-copy failure must leave the area owned until close. */
	sPlaybackOwner = opened;

	for (uint32 bufferIndex = 0;
			bufferIndex < TERRA_SST_TEST_PCM_PERIOD_COUNT; bufferIndex++) {
		memset(descriptors, 0, sizeof(descriptors));
		descriptors[0].base = static_cast<char*>(sStreamUserBuffer)
			+ static_cast<size_t>(bufferIndex) * TERRA_SST_TEST_PCM_PERIOD_SIZE;
		descriptors[0].stride = TERRA_SST_TEST_PCM_FRAME_BYTES;
		descriptors[1].base = descriptors[0].base
			+ TERRA_SST_TEST_PCM_SAMPLE_BYTES;
		descriptors[1].stride = TERRA_SST_TEST_PCM_FRAME_BYTES;
		sLastMultiBufferSetupStage
			= TERRA_MULTI_BUFFER_STAGE_COPY_DESCRIPTORS;
		if (terra_copy_to_user(userRows[bufferIndex], descriptors,
				sizeof(descriptors)) != B_OK) {
			status = B_BAD_ADDRESS;
			sLastMultiBufferSetupStatus = status;
			goto out;
		}
	}

	list.flags = B_MULTI_BUFFER_PLAYBACK;
	list.return_playback_buffers = TERRA_SST_TEST_PCM_PERIOD_COUNT;
	list.return_playback_channels = 2;
	list.return_playback_buffer_size = TERRA_SST_TEST_PCM_PERIOD_FRAMES;
	list.return_record_buffers = 0;
	list.return_record_channels = 0;
	list.return_record_buffer_size = 0;

	sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_COPY_RESPONSE;
	if (terra_copy_to_user(arg, &list, sizeof(list)) != B_OK) {
		status = B_BAD_ADDRESS;
		sLastMultiBufferSetupStatus = status;
		goto out;
	}

	/*
	    Publish the configuration only after Media Server has received every
	    descriptor and the completed list. A short or invalid user mapping
	    must not make BUFFER_EXCHANGE believe that setup succeeded.
	*/
	sMultiAudioBuffersConfigured = true;
	sPlaybackExchangePrimed = false;
	sLastMultiBufferSetupStage = TERRA_MULTI_BUFFER_STAGE_COMPLETE;
	sLastMultiBufferSetupStatus = B_OK;

out:
	sLastMultiBufferSetupStatus = status;
	/*
	    Keep the operation semaphore until every exported address has been
	    copied. Final close uses the same semaphore before releasing the
	    cloned stream area, so it cannot invalidate these descriptors midway
	    through GET_BUFFERS.
	*/
	release_sem(sSstOperationSemaphore);
	return status;
}


/*
    Initial playback owns the SST operation lock, then the codec lock. These
    callbacks run synchronously at the codec's power boundaries; neither takes
    either lock again. The jack worker never uses them: codec-reset recovery
    retains the already-running transport and must not issue another VB_START.
*/
static status_t
enable_playback_transport_clocks(void* cookie)
{
	if (cookie == NULL)
		return B_BAD_VALUE;
	if (!sSstSspConfigured) {
		sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_SSP;
		status_t status = post_sst_configure_ssp_ipc();
		if (status != B_OK)
			return status;
		sSstSspConfigured = true;
		sSstRuntimeState = TERRA_SST_STATE_SSP_CONFIGURED;
	}
	sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_CODEC;
	return B_OK;
}


static status_t
configure_playback_transport_route(void* cookie)
{
	if (cookie == NULL || !sSstSspConfigured)
		return B_NO_INIT;
	if (!sSstPlaybackRouted) {
		sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_ROUTE;
		status_t status = post_sst_playback_route_ipcs();
		if (status != B_OK)
			return status;
		sSstPlaybackRouted = true;
	}
	sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_CODEC;
	return B_OK;
}


/*
    This function is called with sSstOperationSemaphore held. It deliberately
    performs no firmware file I/O. Firmware must already have been loaded into
    the device instance, after which the normal Media Server exchange path can
    finish configuration and start playback exactly once.
*/
static status_t
terra_multi_ensure_pipeline(terra_sound_device* device)
{
	bigtime_t setupStarted;
	status_t status;

	if (device == NULL)
		return B_BAD_VALUE;
	if (!sMultiAudioBuffersConfigured || sStreamTestBuffer == NULL)
		return B_NO_INIT;
	if (sSstRuntimeState < TERRA_SST_STATE_FIRMWARE_RUNNING)
		return B_NO_INIT;
	if (sSstPipelineAttempted)
		return sSstPipelineStatus;

	/*
	    Media Server can immediately request another exchange after an error.
	    A failed SST setup command must not therefore restart the entire
	    hardware sequence for every 5 ms period. Apart from violating Linux's
	    one-shot VB_START rule, that retry loop can flood a wedged DSP until
	    the machine becomes unresponsive. A firmware reload or a clean force
	    stop resets this latch.
	*/
	sSstPipelineAttempted = true;
	sSstPipelineStatus = B_BUSY;
	sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_CODEC;
	setupStarted = system_time();

	/*
	    R52 enables SSP during backend hw_params, before codec DAPM power-up.
	    The codec's synchronous hooks establish those clocks while the output
	    is still muted, then configure the digital route after codec supplies
	    are ready. DAC and amplifier power follow. No stream is allocated or
	    started until this complete transaction succeeds.
	*/
	status = prepare_codec_playback_serialized(device);
	if (status != B_OK)
		goto failed;

	if (!sStreamAllocated) {
		sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_ALLOCATE;
		status = post_sst_alloc_stream_ipc();
		if (status != B_OK)
			goto failed;
	}

	/*
	    R52 creates media1_in with ALLOC_STREAM. Its ASoC core then invokes
	    sst_media_digital_mute() after prepare, which sends the front-end gain
	    only after that dynamic pipe exists and before the START trigger.
	    Sending this valid destination during route setup can address a
	    not-yet-created firmware module.
	*/
	sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_GAIN;
	status = post_sst_gain_ipc(TERRA_SST_TASK_ID_MMX,
		TERRA_SST_PATH_INDEX_MEDIA1_IN);
	if (status != B_OK)
		goto failed;

	if (!sStreamRunning) {
		sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_START;
		status = post_sst_start_stream_ipc();
		if (status != B_OK)
			goto failed;
	}

	sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_INTERRUPT;
	status = ensure_sst_interrupt_ready();
	if (status != B_OK)
		goto failed;

	sSstPipelineStatus = B_OK;
	sSstPipelineFailureStage = TERRA_SST_PIPELINE_STAGE_NONE;
	sSstPipelineSetupDuration = system_time() - setupStarted;
	return B_OK;

failed:
	stop_codec_playback_serialized(device);
	sSstPipelineStatus = status;
	sSstPipelineSetupDuration = system_time() - setupStarted;
	dprintf(DRIVER_NAME ": SST playback pipeline stopped after stage %"
		B_PRIu32 ", status 0x%08" B_PRIx32 ", command 0x%02" B_PRIx32
		", codec stage %" B_PRIu8 ", codec register 0x%02" B_PRIx8
		", codec status 0x%08" B_PRIx32 "\n",
		static_cast<uint32>(sSstPipelineFailureStage),
		static_cast<uint32>(status), sLastHostIpcCommand,
		device->codec.lastPlaybackFailureStage,
		device->codec.lastPlaybackFailureRegister,
		static_cast<uint32>(device->codec.lastPlaybackFailureStatus));
	return status;
}


/*
    multi_audio exchange clock

    Haiku's MultiAudioNode currently ignores the return value from
    B_MULTI_BUFFER_EXCHANGE and continues using the structure passed to the
    driver. Returning B_NO_INIT before firmware is loaded therefore exposes
    uninitialized timestamps to TimeComputer and also creates a tight
    real-time-priority retry loop.

    A hardware-less exchange supplies a complete, 5 ms paced clock record
    while leaving SST, the codec, and the DMA engine untouched. The same
    fallback keeps Media Server's time source valid after a bounded hardware
    timeout. The report retains the underlying failure status.
*/
static void
fill_playback_buffer_info_locked(multi_buffer_info* info)
{
	if (info == NULL)
		return;

	info->flags = B_MULTI_BUFFER_PLAYBACK;
	info->playback_buffer_cycle = sPlaybackBufferCycle;
	info->played_real_time = sPlaybackRealTime;
	info->played_frames_count = sPlaybackFramesCount;
	info->record_buffer_cycle = -1;
	info->recorded_real_time = 0;
	info->recorded_frames_count = 0;
}


static void
advance_software_playback_clock_locked(bigtime_t now)
{
	uint64 periods = 1;

	if (sPlaybackRealTime > 0 && now > sPlaybackRealTime) {
		uint64 elapsed = static_cast<uint64>(now - sPlaybackRealTime);

		periods = (elapsed + TERRA_SST_PLAYBACK_PERIOD_US / 2)
			/ TERRA_SST_PLAYBACK_PERIOD_US;
		if (periods == 0)
			periods = 1;
		if (periods > 0xffffffffULL)
			periods = 0xffffffffULL;
	}

	if (sPlaybackBufferCycle < 0) {
		sPlaybackBufferCycle = 0;
	} else {
		sPlaybackBufferCycle = static_cast<int32>(
			(static_cast<uint64>(sPlaybackBufferCycle)
				+ periods % TERRA_SST_TEST_PCM_PERIOD_COUNT)
			% TERRA_SST_TEST_PCM_PERIOD_COUNT);
	}

	if (periods > static_cast<uint64>(0x7fffffffffffffffLL
			- sPlaybackFramesCount)
			/ TERRA_SST_TEST_PCM_PERIOD_FRAMES) {
		sPlaybackFramesCount = 0x7fffffffffffffffLL;
	} else {
		sPlaybackFramesCount += static_cast<bigtime_t>(
			periods * TERRA_SST_TEST_PCM_PERIOD_FRAMES);
	}
	sPlaybackRealTime = now;
}


static status_t
terra_multi_software_exchange(multi_buffer_info* info, void* arg,
	status_t reason)
{
	cpu_status interruptState;
	status_t status;

	if (info == NULL || arg == NULL)
		return B_BAD_VALUE;

	status = snooze(TERRA_SST_PLAYBACK_PERIOD_US);
	if (status != B_OK && status != B_INTERRUPTED)
		return status;

	interruptState = disable_interrupts();
	acquire_spinlock(&sPlaybackLock);
	advance_software_playback_clock_locked(system_time());
	sPlaybackSoftwareExchanges++;
	if (reason != B_OK && reason != B_NO_INIT)
		sPlaybackFallbackExchanges++;
	sLastPlaybackExchangeStatus = reason;
	fill_playback_buffer_info_locked(info);
	release_spinlock(&sPlaybackLock);
	restore_interrupts(interruptState);

	if (terra_copy_to_user(arg, info, sizeof(*info)) != B_OK)
		return B_BAD_ADDRESS;
	return B_OK;
}


static void
inspect_filled_playback_buffer(int32 filledCycle)
{
	const uint8* bytes;
	cpu_status interruptState;
	terra_pcm_levels levels;
	uint32 checksum = 0;
	uint32 nonzeroBytes = 0;

	if (sStreamTestBuffer == NULL || filledCycle < 0
			|| filledCycle
				>= static_cast<int32>(TERRA_SST_TEST_PCM_PERIOD_COUNT)) {
		return;
	}

	/*
	    MultiAudioNode fills cycle (reportedCycle - 1) after an exchange
	    returns. Sampling that exact cycle on the following exchange proves
	    what userland supplied without mistaking the next empty cycle for the
	    completed one. It is also safely behind the DSP's current position.
	*/
	bytes = static_cast<const uint8*>(sStreamTestBuffer)
		+ static_cast<size_t>(filledCycle)
			* TERRA_SST_TEST_PCM_PERIOD_SIZE;

	for (uint32 index = 0; index < TERRA_SST_TEST_PCM_PERIOD_SIZE; index++) {
		uint8 value = bytes[index];

		if (value != 0)
			nonzeroBytes++;
		checksum = checksum * 16777619U ^ value;
	}
	/* A nonzero byte alone cannot distinguish useful PCM from DC or -90 dBFS. */
	terra_measure_stereo_s16le(bytes, TERRA_SST_TEST_PCM_PERIOD_FRAMES, &levels);

	interruptState = disable_interrupts();
	acquire_spinlock(&sPlaybackLock);
	sLastPlaybackInspectedCycle = filledCycle;
	sLastPlaybackNonzeroBytes = nonzeroBytes;
	sLastPlaybackChecksum = checksum;
	sLastPlaybackLevels = levels;
	if (nonzeroBytes > 0)
		sPlaybackNonzeroPeriods++;
	release_spinlock(&sPlaybackLock);
	restore_interrupts(interruptState);
}


/* Check both the open handle and the team into which the PCM ring was cloned. */
static status_t
validate_playback_owner_locked(const terra_sound_cookie* opened)
{
	if (opened == NULL || opened->closed || sPlaybackOwner != opened)
		return B_NOT_ALLOWED;
	thread_info info;
	status_t status = get_thread_info(find_thread(NULL), &info);
	if (status != B_OK)
		return status;
	return info.team == sStreamUserTeam ? B_OK : B_NOT_ALLOWED;
}


static status_t
terra_multi_buffer_exchange(const terra_sound_cookie* opened, void* arg)
{
	multi_buffer_info info;
	cpu_status interruptState;
	int32 previousReportedCycle;
	status_t faultStatus;
	status_t status;

	if (arg == NULL || terra_copy_from_user(&info, arg, sizeof(info)) != B_OK)
		return B_BAD_ADDRESS;
	if (!sSstOperationLockInitialized)
		return B_NO_INIT;

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK)
		return status;
	status = validate_playback_owner_locked(opened);
	if (status != B_OK) {
		release_sem(sSstOperationSemaphore);
		return status;
	}
	if (!sPlaybackExchangePrimed) {
		/*
		    Return one complete clock record before terra_multi_ensure_pipeline()
		    can spend time in codec settling and SST IPC. Keep the operation
		    semaphore held across this single 5 ms exchange so a concurrent
		    firmware or close request cannot invalidate the new buffer setup.
		*/
		status = terra_multi_software_exchange(&info, arg, B_OK);
		if (status == B_OK)
			sPlaybackExchangePrimed = true;
		release_sem(sSstOperationSemaphore);
		return status;
	}
	status = terra_multi_ensure_pipeline(opened->device);
	if (status != B_OK) {
		release_sem(sSstOperationSemaphore);
		return terra_multi_software_exchange(&info, arg, status);
	}
	if (sPlaybackReadySemaphore < B_OK) {
		release_sem(sSstOperationSemaphore);
		return terra_multi_software_exchange(&info, arg, B_NO_INIT);
	}

	/*
	    Final close removes the interrupt handler, deletes the period
	    semaphore, and releases the DMA area while holding the operation
	    semaphore. Retain it across this bounded wait and the subsequent
	    buffer inspection so none of those objects can disappear under an
	    active exchange.
	*/
	status = acquire_sem_etc(sPlaybackReadySemaphore, 1,
		B_CAN_INTERRUPT | B_RELATIVE_TIMEOUT, TERRA_SST_PLAYBACK_WAIT_US);
	if (status != B_OK) {
		release_sem(sSstOperationSemaphore);
		return terra_multi_software_exchange(&info, arg, status);
	}

	interruptState = disable_interrupts();
	acquire_spinlock(&sPlaybackLock);
	faultStatus = sPlaybackFaultStatus;
	sPlaybackFaultStatus = B_OK;
	sLastPlaybackExchangeStatus = faultStatus;
	fill_playback_buffer_info_locked(&info);
	previousReportedCycle = sLastPlaybackReportedCycle;
	sLastPlaybackReportedCycle = info.playback_buffer_cycle;
	sPlaybackHardwareExchanges++;
	release_spinlock(&sPlaybackLock);
	restore_interrupts(interruptState);

	if (info.playback_buffer_cycle < 0
			|| info.playback_buffer_cycle
				>= static_cast<int32>(TERRA_SST_TEST_PCM_PERIOD_COUNT)) {
		release_sem(sSstOperationSemaphore);
		return terra_multi_software_exchange(&info, arg, B_BAD_DATA);
	}

	if (previousReportedCycle >= 0) {
		int32 filledCycle = (previousReportedCycle - 1
				+ static_cast<int32>(TERRA_SST_TEST_PCM_PERIOD_COUNT))
			% static_cast<int32>(TERRA_SST_TEST_PCM_PERIOD_COUNT);
		inspect_filled_playback_buffer(filledCycle);
	}

	status = terra_copy_to_user(arg, &info, sizeof(info)) == B_OK
		? B_OK : B_BAD_ADDRESS;
	release_sem(sSstOperationSemaphore);
	if (status != B_OK)
		return status;
	/*
	    MultiAudioNode does not consume a buffer-exchange error status. Keep
	    its clock input valid and expose an underrun through the diagnostic
	    counters and last_status field instead.
	*/
	(void)faultStatus;
	return B_OK;
}


static status_t
terra_multi_force_stop(const terra_sound_cookie* opened)
{
	bool cleanRestart;
	status_t codecStatus;
	status_t status;

	if (opened == NULL || opened->device == NULL)
		return B_BAD_VALUE;
	terra_sound_device* device = opened->device;
	if (!sSstOperationLockInitialized)
		return B_NO_INIT;

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK)
		return status;
	status = validate_playback_owner_locked(opened);
	if (status != B_OK) {
		release_sem(sSstOperationSemaphore);
		return status;
	}
	cleanRestart = sStreamRunning && sSstPipelineStatus == B_OK;
	/* Retain the running transport until the output's depop has completed. */
	codecStatus = stop_codec_playback_serialized(device);
	/*
	    DROP polls and acknowledges IPCD directly. Remove the period handler
	    first so it cannot consume the same final notification concurrently.
	    A later clean restart installs a fresh handler before START.
	*/
	teardown_sst_interrupt();
	status = post_sst_drop_stream_ipc();
	if (status == B_OK && codecStatus != B_OK)
		status = codecStatus;
	if (status == B_OK && cleanRestart) {
		sSstPipelineAttempted = false;
		sSstPipelineStatus = B_NO_INIT;
	} else if (status != B_OK) {
		sSstPipelineAttempted = true;
		sSstPipelineStatus = status;
	}
	release_sem(sSstOperationSemaphore);
	return status;
}


static status_t
terra_sound_write(void* cookie, off_t position, const void* buffer,
	size_t* _numBytes)
{
	status_t status;

	if (cookie == NULL)
		return B_BAD_VALUE;
	if (_numBytes == NULL)
		return B_BAD_VALUE;
	if (!sSstOperationLockInitialized) {
		*_numBytes = 0;
		return B_NO_INIT;
	}

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK) {
		*_numBytes = 0;
		return status;
	}

	status = legacy_write_locked(cookie, position, buffer, _numBytes);
	release_sem(sSstOperationSemaphore);
	return status;
}


static status_t
terra_sound_control(void* cookie, uint32 op, void* arg, size_t length)
{
	terra_sound_cookie* opened = static_cast<terra_sound_cookie*>(cookie);

	if (opened == NULL || opened->device == NULL)
		return B_BAD_VALUE;
	terra_sound_device* device = opened->device;

	switch (op) {
		case B_MULTI_GET_DESCRIPTION:
			if (length < sizeof(multi_description))
				return B_BAD_VALUE;
			return terra_multi_get_description(arg);
		case B_MULTI_GET_ENABLED_CHANNELS:
			if (length < sizeof(multi_channel_enable))
				return B_BAD_VALUE;
			return terra_multi_get_enabled_channels(arg);
		case B_MULTI_SET_ENABLED_CHANNELS:
			if (length < sizeof(multi_channel_enable))
				return B_BAD_VALUE;
			return terra_multi_set_enabled_channels(arg);
		case B_MULTI_GET_GLOBAL_FORMAT:
			if (length < sizeof(multi_format_info))
				return B_BAD_VALUE;
			return terra_multi_get_global_format(arg);
		case B_MULTI_SET_GLOBAL_FORMAT:
			if (length < sizeof(multi_format_info))
				return B_BAD_VALUE;
			return terra_multi_set_global_format(arg);
		case B_MULTI_LIST_MIX_CONTROLS:
			if (length < sizeof(multi_mix_control_info))
				return B_BAD_VALUE;
			return terra_multi_list_mix_controls(arg);
		case B_MULTI_GET_BUFFERS:
			if (length < sizeof(multi_buffer_list))
				return B_BAD_VALUE;
			return terra_multi_get_buffers(opened, arg);
		case B_MULTI_BUFFER_EXCHANGE:
			if (length < sizeof(multi_buffer_info))
				return B_BAD_VALUE;
			return terra_multi_buffer_exchange(opened, arg);
		case B_MULTI_BUFFER_FORCE_STOP:
			return terra_multi_force_stop(opened);
		case TERRA_SOUND_RUN_SPEAKER_SELF_TEST:
			if (arg != NULL || length != 0)
				return B_BAD_VALUE;
			return run_codec_speaker_self_test_serialized(device);
		case TERRA_SOUND_RUN_SPEAKER_MIXER_BYPASS_TEST:
			if (arg != NULL || length != 0)
				return B_BAD_VALUE;
			return run_codec_speaker_mixer_bypass_test_serialized(device);
		default:
			return B_DEV_INVALID_IOCTL;
	}
}


static device_module_info sTerraSoundDeviceModule = {
	{
		DEVICE_MODULE_NAME,
		0,
		NULL
	},

	terra_sound_init_device,
	terra_sound_uninit_device,
	NULL,

	terra_sound_open,
	terra_sound_close,
	terra_sound_free,
	terra_sound_read,
	terra_sound_write,
	NULL,
	terra_sound_control,

	NULL,
	NULL
};


/* ------------------------------------------------------------------------- */
/* Legacy devfs hooks                                                        */
/* ------------------------------------------------------------------------- */

static status_t
legacy_open(const char* name, uint32 flags, void** _cookie)
{
	(void)flags;
	if (name == NULL || _cookie == NULL)
		return B_BAD_VALUE;
	if (strcmp(name, sLegacyDevices[0]) != 0)
		return B_ENTRY_NOT_FOUND;

	*_cookie = const_cast<char*>(sLegacyDevices[0]);
	return B_OK;
}


static status_t
legacy_close(void* cookie)
{
	(void)cookie;
	return B_OK;
}


static status_t
legacy_free(void* cookie)
{
	(void)cookie;
	return B_OK;
}


static status_t
legacy_read_locked(void* cookie, off_t position, void* buffer,
	size_t* _numBytes)
{
	(void)cookie;
	char* report = sLegacyReport;
	int reportBytes;
	size_t reportLength;
	size_t available;
	status_t status;

	if (_numBytes == NULL)
		return B_BAD_VALUE;
	if (*_numBytes == 0)
		return B_OK;
	if (buffer == NULL) {
		*_numBytes = 0;
		return B_BAD_VALUE;
	}

	memset(report, 0, TERRA_SST_LEGACY_REPORT_SIZE);
	reportBytes = snprintf(report, TERRA_SST_LEGACY_REPORT_SIZE,
		"Terra sound driver\n"
		"driver_build_tag: " TERRA_SOUND_BUILD_TAG "\n"
		"devfs_attachment: legacy\n"
		"codec: RT5650\n"
		"hid: 10EC5650\n"
		"confirmed_i2c_raw_bus: /dev/bus/i2c/1/bus_raw\n"
		"confirmed_i2c_address: 0x1a\n"
		"terra_coreboot_lpe_firmware: base=0x%08" B_PRIx32
		" size=0x%08" B_PRIx32 " pci_resource=0x%02" B_PRIx32
		"\n"
		"terra_coreboot_codec_clock: source=19.2 MHz"
		" clock=PMC_PLT_CLK[%" B_PRIu32 "]\n"
		"terra_coreboot_codec_i2c: controller=I2C%" B_PRIu32
		" address=0x%02" B_PRIx32 " jack_gpio=%" B_PRIu32
		"\n"
		"confirmed_vendor_id1: 0x10ec\n"
		"confirmed_vendor_id2: 0x6419\n"
		"linux_card: chtrt5650\n"
		"codec_dai: rt5645-aif1\n"
		"cpu_dai: ssp2-port\n"
		"backend_format: 48000 Hz stereo S24_LE, 4 slots, 24 bits\n"
		"required_firmware: intel/fw_sst_22a8.bin\n"
		"sst_runtime_state: %" B_PRIu32 "\n"
		"firmware_cache_status: 0x%08" B_PRIx32 "\n"
		"firmware_cache_size: %" B_PRIu64 "\n"
		"firmware_copy_status: 0x%08" B_PRIx32 "\n"
		"firmware_copy_flags: 0x%08" B_PRIx32 "\n"
		"firmware_copy_selected_block: %" B_PRIu32 "\n"
		"firmware_plan_status: 0x%08" B_PRIx32 "\n"
		"firmware_plan: modules=%" B_PRIu32 " blocks=%" B_PRIu32
		" selected=%" B_PRIu32 " copy=%" B_PRIu32 "\n"
		"firmware_plan_debug: stage=%" B_PRIu32 " cursor=%" B_PRIu64
		" module=%" B_PRIu32 " block=%" B_PRIu32
		" file_size=%" B_PRIu32 " module_count=%" B_PRIu32
		" module_size=%" B_PRIu32 " module_blocks=%" B_PRIu32
		" block_type=%" B_PRIu32 " block_size=%" B_PRIu32
		" block_offset=0x%08" B_PRIx32 "\n"
		"firmware_plan_totals: iram=%" B_PRIu64 " dram=%" B_PRIu64
		" ddr=%" B_PRIu64 "\n"
		"firmware_plan_extents: iram_end=0x%08" B_PRIx32
		" dram_end=0x%08" B_PRIx32 " ddr_end=0x%08" B_PRIx32
		"\n"
		"firmware_copy_last_block: module=%" B_PRIu32 " block=%" B_PRIu32
		" type=%" B_PRIu32 " offset=0x%08" B_PRIx32
		" size=%" B_PRIu32 "\n"
		"firmware_copy_progress: byte_offset=%" B_PRIu32
		" byte_limit=%" B_PRIu32
		" target=%" B_PRIu32 " copied=%" B_PRIu32 "\n"
		"firmware_copy_physical: 0x%016" B_PRIx64 "\n"
		"firmware_map_status: 0x%08" B_PRIx32 "\n"
		"firmware_map: phys=0x%016" B_PRIx64
		" virt=0x%016" B_PRIx64 " size=%" B_PRIu64
		" page_offset=%" B_PRIu32 " write_virt=0x%016"
		B_PRIx64 "\n"
		"shim_reset_status: 0x%08" B_PRIx32 "\n"
		"shim_reset_csr: before=0x%016" B_PRIx64
		" asserted=0x%016" B_PRIx64 " released=0x%016"
		B_PRIx64 "\n"
		"dccm_config_status: 0x%08" B_PRIx32 "\n"
		"dccm_config: ddr_base=0x%08" B_PRIx32
		" feature=0x%08" B_PRIx32 "\n"
		"shim_start_status: 0x%08" B_PRIx32 "\n"
		"shim_start_csr: before=0x%016" B_PRIx64
		" asserted=0x%016" B_PRIx64 " started=0x%016"
		B_PRIx64 "\n"
		"shim_start_imrx: before=0x%016" B_PRIx64
		" configured=0x%016" B_PRIx64 "\n"
		"shim_start_ipc: ipcx=0x%016" B_PRIx64
		" ipcd=0x%016" B_PRIx64 " isrx=0x%016"
		B_PRIx64 " isrd=0x%016" B_PRIx64
		" polls=%" B_PRIu32 "\n"
		"mbox_recv_status: 0x%08" B_PRIx32 "\n"
		"mbox_recv_words: %08" B_PRIx32 " %08" B_PRIx32
		" %08" B_PRIx32 " %08" B_PRIx32 " %08" B_PRIx32
		" %08" B_PRIx32 " %08" B_PRIx32 " %08" B_PRIx32 "\n"
		"ipc_ack_status: 0x%08" B_PRIx32 "\n"
		"ipc_ack: isrx=0x%016" B_PRIx64 " ipcd=0x%016"
		B_PRIx64 " imrx=0x%016" B_PRIx64 "\n"
		"ipc_post_ack: isrx=0x%016" B_PRIx64
		" ipcd=0x%016" B_PRIx64 "\n"
		"host_ipc_status: 0x%08" B_PRIx32 "\n"
		"host_ipc_command: ipc_msg=0x%02" B_PRIx32
		" dsp_cmd=0x%02" B_PRIx32 " task=%" B_PRIu32
		" pipe=0x%02" B_PRIx32 "\n"
		"host_ipc_header: ipcx_before=0x%016" B_PRIx64
		" ipcx_posted=0x%016" B_PRIx64 "\n"
		"host_ipc_response: ipcd=0x%016" B_PRIx64
		" isrx=0x%016" B_PRIx64 " isrd=0x%016" B_PRIx64
		" polls=%" B_PRIu32 "\n"
		"host_ipc_mbox_status: 0x%08" B_PRIx32 "\n"
		"host_ipc_mbox_words: %08" B_PRIx32 " %08" B_PRIx32
		" %08" B_PRIx32 " %08" B_PRIx32 " %08" B_PRIx32
		" %08" B_PRIx32 " %08" B_PRIx32 " %08" B_PRIx32 "\n"
		"host_ipc_ack: isrx=0x%016" B_PRIx64 " ipcd=0x%016"
		B_PRIx64 " imrx=0x%016" B_PRIx64 "\n"
		"host_ipc_post_ack: isrx=0x%016" B_PRIx64
		" ipcd=0x%016" B_PRIx64 "\n"
		"stream_test_area_status: 0x%08" B_PRIx32 "\n"
		"stream_test_map_status: 0x%08" B_PRIx32 "\n"
		"stream_test_buffer: phys=0x%08" B_PRIx32
		" size=%" B_PRIu32 " fragment=%" B_PRIu32
		" timestamp=0x%08" B_PRIx32 " alloc_payload=%" B_PRIu32 "\n"
		"stream_test_state: ssp=%s route=%s allocated=%s running=%s\n"
		"firmware_copy_totals: iram=%" B_PRIu64 " dram=%" B_PRIu64
		" ddr=%" B_PRIu64 "\n"
		"firmware_copy_extents: iram_end=0x%08" B_PRIx32
		" dram_end=0x%08" B_PRIx32 " ddr_end=0x%08" B_PRIx32 "\n"
		"firmware_zero_fill: bytes=%" B_PRIu64 " written=%" B_PRIu64
		" skipped=%" B_PRIu64 " last_type=%" B_PRIu32
		" last_offset=0x%08" B_PRIx32
		" last_size=%" B_PRIu32 " last_file_offset=%" B_PRIu64 "\n"
		"pcm_transport: Intel SST multi_audio playback\n",
		TERRASOUND_LPE_SRAM_BASE, TERRASOUND_LPE_SRAM_LENGTH,
		TERRASOUND_LPE_FW_RESOURCE_INDEX,
		TERRASOUND_TERRA_LPE_CODEC_CLOCK_NUM,
		TERRASOUND_TERRA_I2C_CONTROLLER, TERRASOUND_CODEC_ADDR,
		TERRASOUND_TERRA_JACK_DETECT_GPIO_INDEX,
		sSstRuntimeState,
		status_to_report_word(sLastFirmwareCacheStatus),
		static_cast<uint64>(sCachedFirmwareSize),
		status_to_report_word(sLastFirmwareCopyStatus),
		sLastFirmwareCopyFlags,
		sLastFirmwareSelectedBlock,
		status_to_report_word(sLastFirmwarePlanStatus),
		sLastFirmwarePlanModules, sLastFirmwarePlanBlocks,
		sLastFirmwarePlanSelectedBlocks, sLastFirmwarePlanCopyBlocks,
		sLastFirmwarePlanStage, sLastFirmwarePlanCursor,
		sLastFirmwarePlanModuleIndex, sLastFirmwarePlanBlockIndex,
		sLastFirmwarePlanFileSize, sLastFirmwarePlanModuleCountRaw,
		sLastFirmwarePlanModuleSize, sLastFirmwarePlanModuleBlocks,
		sLastFirmwarePlanBlockType, sLastFirmwarePlanBlockSize,
		sLastFirmwarePlanBlockOffset,
		sLastFirmwarePlanIramBytes, sLastFirmwarePlanDramBytes,
		sLastFirmwarePlanDdrBytes,
		sLastFirmwarePlanIramEnd, sLastFirmwarePlanDramEnd,
		sLastFirmwarePlanDdrEnd,
		sLastFirmwareModuleIndex, sLastFirmwareBlockIndex,
		sLastFirmwareBlockType, sLastFirmwareBlockOffset,
		sLastFirmwareBlockSize,
		sLastFirmwareBlockByteOffset, sLastFirmwareBlockByteLimit,
		sLastFirmwareCopyProgressTarget, sLastFirmwareCopyProgress,
		sLastFirmwareCopyPhysicalAddress,
		status_to_report_word(sLastFirmwareMapStatus),
		sLastFirmwareMapPhysical, sLastFirmwareMapVirtual,
		sLastFirmwareMapSize, sLastFirmwareMapPageOffset,
		sLastFirmwareWriteVirtual,
		status_to_report_word(sLastShimResetStatus),
		sLastShimCsrBeforeReset, sLastShimCsrAsserted,
		sLastShimCsrReleased,
		status_to_report_word(sLastDccmConfigStatus), sLastDccmDdrBase,
		sLastDccmFeature,
		status_to_report_word(sLastShimStartStatus), sLastShimCsrBeforeStart,
		sLastShimCsrStartAsserted, sLastShimCsrStarted,
		sLastShimImrxBeforeStart, sLastShimImrxConfigured,
		sLastShimIpcx, sLastShimIpcd, sLastShimIsrx,
		sLastShimIsrd, sLastShimIpcPolls,
		status_to_report_word(sLastMboxReceiveStatus),
		sLastMboxReceiveWords[0], sLastMboxReceiveWords[1],
		sLastMboxReceiveWords[2], sLastMboxReceiveWords[3],
		sLastMboxReceiveWords[4], sLastMboxReceiveWords[5],
		sLastMboxReceiveWords[6], sLastMboxReceiveWords[7],
		status_to_report_word(sLastIpcAckStatus), sLastIpcAckIsrx, sLastIpcAckIpcd,
		sLastIpcAckImrx, sLastPostAckIsrx, sLastPostAckIpcd,
		status_to_report_word(sLastHostIpcStatus), sLastHostIpcMessage, sLastHostIpcCommand,
		sLastHostIpcTask, sLastHostIpcPipe,
		sLastHostIpcIpcxBefore, sLastHostIpcIpcxPosted,
		sLastHostIpcIpcd, sLastHostIpcIsrx, sLastHostIpcIsrd,
		sLastHostIpcPolls, status_to_report_word(sLastHostIpcMboxStatus),
		sLastHostIpcMboxWords[0], sLastHostIpcMboxWords[1],
		sLastHostIpcMboxWords[2], sLastHostIpcMboxWords[3],
		sLastHostIpcMboxWords[4], sLastHostIpcMboxWords[5],
		sLastHostIpcMboxWords[6], sLastHostIpcMboxWords[7],
		sLastHostIpcAckIsrx, sLastHostIpcAckIpcd,
		sLastHostIpcAckImrx, sLastHostIpcPostAckIsrx,
		sLastHostIpcPostAckIpcd,
		status_to_report_word(sLastStreamAreaStatus), status_to_report_word(sLastStreamMapStatus),
		sLastStreamBufferAddress, sLastStreamBufferSize,
		sLastStreamFragmentSize, sLastStreamTimestampAddress,
		sLastStreamAllocPayloadSize,
		sSstSspConfigured ? "yes" : "no",
		sSstPlaybackRouted ? "yes" : "no",
		sStreamAllocated ? "yes" : "no",
		sStreamRunning ? "yes" : "no",
		sLastFirmwareIramBytes, sLastFirmwareDramBytes,
		sLastFirmwareDdrBytes,
		sLastFirmwareIramEnd, sLastFirmwareDramEnd,
		sLastFirmwareDdrEnd,
		sLastFirmwareZeroFillBytes, sLastFirmwareZeroFillWrittenBytes,
		sLastFirmwareZeroFillSkippedBytes,
		sLastFirmwareZeroFillLastType, sLastFirmwareZeroFillLastOffset,
		sLastFirmwareZeroFillLastSize, sLastFirmwareZeroFillLastFileOffset);
	if (reportBytes < 0
			|| static_cast<size_t>(reportBytes)
				>= TERRA_SST_LEGACY_REPORT_SIZE) {
		return B_BUFFER_OVERFLOW;
	}

	status = terra_sst_lpe_append_report(report,
		TERRA_SST_LEGACY_REPORT_SIZE);
	if (status != B_OK)
		return status;

	/*
	    Ordinary reads must not map or touch LPE MMIO. A report read should be
	    safe even when the SST hardware is wedged, powered down, or not fully
	    described by Haiku's current resource ownership. Earlier builds appended
	    live SHIM/SSP/mailbox snapshots here, but the first target read after
	    the user-copy hardening blocked in this path. Keep MMIO snapshots behind
	    explicit diagnostic operations instead of the harmless report path.
	*/

	reportLength = strlen(report);
	if (position < 0)
		return B_BAD_VALUE;

	if (static_cast<uint64>(position) >= reportLength) {
		*_numBytes = 0;
		return B_OK;
	}

	available = reportLength - static_cast<size_t>(position);
	if (*_numBytes > available)
		*_numBytes = available;

	status = terra_copy_to_user(buffer, report + position, *_numBytes);
	if (status != B_OK) {
		*_numBytes = 0;
		return B_BAD_ADDRESS;
	}

	return B_OK;
}


static status_t
legacy_read(void* cookie, off_t position, void* buffer, size_t* _numBytes)
{
	status_t status;

	if (_numBytes == NULL)
		return B_BAD_VALUE;
	if (!sSstOperationLockInitialized) {
		*_numBytes = 0;
		return B_NO_INIT;
	}

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK) {
		*_numBytes = 0;
		return status;
	}

	status = legacy_read_locked(cookie, position, buffer, _numBytes);
	release_sem(sSstOperationSemaphore);
	return status;
}


static status_t
legacy_write_locked(void* cookie, off_t position, const void* buffer,
	size_t* _numBytes)
{
	(void)cookie;
	status_t status;
	terra_sst_copy_request request;
	const uint8* firmware;
	uint8* kernelFirmware;
	size_t firmwareSize;
	uint32 copyFlags;
	uint32 postBootFlags;
	bool headerOnly;
	addr_t bufferAddress;
	addr_t firmwareAddress;

	if (_numBytes == NULL)
		return B_BAD_VALUE;
	/* Raw firmware/IPC diagnostics do not own a verified codec shutdown path. */
	if (kTerraRt5650SpeakerQuarantined) {
		*_numBytes = 0;
		return B_NOT_ALLOWED;
	}

	kernelFirmware = NULL;

	if (position != 0 || buffer == NULL)
		return B_BAD_VALUE;

	if (*_numBytes < sizeof(terra_sst_copy_request))
		return B_BAD_VALUE;

	/*
	    Devfs write buffers come from the caller's address space. Touching
	    them directly from kernel mode can fault. Copy the request header
	    first, validate the declared payload size, then copy the complete
	    firmware image into kernel-owned memory before parsing or writing any
	    SST block.
	*/
	status = terra_copy_from_user(&request, buffer, sizeof(request));
	if (status != B_OK) {
		sLastFirmwareCopyStatus = status;
		*_numBytes = 0;
		return status;
	}

	if (request.magic != TERRA_SST_COPY_MAGIC)
		return B_BAD_VALUE;

	copyFlags = request.flags;
	firmwareSize = request.firmwareSize;
	postBootFlags = copyFlags & TERRA_SST_COPY_FLAG_POST_BOOT;
	headerOnly = postBootFlags != 0 && copyFlags == postBootFlags;
	if (postBootFlags != 0 && !headerOnly) {
		sLastFirmwareCopyStatus = B_BAD_VALUE;
		*_numBytes = 0;
		return B_BAD_VALUE;
	}

	if (copyFlags != TERRA_SST_COPY_FLAG_DRY_RUN) {
		/* A diagnostic reload must not reset DMA owned by Media Server. */
		if (sStreamAllocated || sStreamRunning) {
			sLastFirmwareCopyStatus = B_BUSY;
			*_numBytes = 0;
			return B_BUSY;
		}
		/*
		    Firmware updates should be blocked unless the LPE resources are
		    proven to be owned by this platform snapshot. The ownership check
		    covers both legacy and device-manager attachment paths.
		*/
		/*
		    Firmware init is a synchronous DSP-to-host message polled by the
		    loader. Installing the runtime handler before that exchange lets a
		    pending init interrupt race the loader and steal its mailbox.
		    Validate ownership here, but defer handler installation until
		    post-boot routing or multi_audio startup.
		*/
		status = validate_owned_lpe_resources(NULL);
		if (status != B_OK) {
			sLastFirmwareCopyStatus = status;
			*_numBytes = 0;
			return status;
		}

	}

	/*
	    Handle header-only commands before any firmware allocation.
	*/
	if (headerOnly) {

		if (firmwareSize != 0 || *_numBytes != sizeof(terra_sst_copy_request)) {
			sLastFirmwareCopyStatus = B_BAD_VALUE;
			*_numBytes = 0;
			return B_BAD_VALUE;
		}

		status = copy_sst_firmware_image(NULL, 0, copyFlags,
			request.selectedBlock, request.byteLimit, request.byteOffset);

		if (status != B_OK) {
			sLastFirmwareCopyStatus = status;
			*_numBytes = 0;
			return status;
		}

		return B_OK;
	}

	if (firmwareSize != *_numBytes - sizeof(terra_sst_copy_request))
		return B_BAD_VALUE;

	if (firmwareSize != TERRASOUND_EXPECTED_FW_SIZE)
		return B_BAD_VALUE;

	bufferAddress = reinterpret_cast<addr_t>(buffer);
	if (sizeof(terra_sst_copy_request) > ~bufferAddress)
		return B_BAD_VALUE;

	firmwareAddress = bufferAddress + sizeof(terra_sst_copy_request);
	firmware = reinterpret_cast<const uint8*>(firmwareAddress);
	kernelFirmware = static_cast<uint8*>(malloc(firmwareSize));
	if (kernelFirmware == NULL) {
		sLastFirmwareCopyStatus = B_NO_MEMORY;
		*_numBytes = 0;
		return B_NO_MEMORY;
	}
	if (reinterpret_cast<addr_t>(kernelFirmware) < TERRA_KERNEL_BASE) {
		free(kernelFirmware);
		sLastFirmwareCopyStatus = B_BAD_ADDRESS;
		*_numBytes = 0;
		return B_BAD_ADDRESS;
	}

	status = terra_copy_from_user(kernelFirmware, firmware, firmwareSize);
	if (status != B_OK) {
		free(kernelFirmware);
		sLastFirmwareCopyStatus = status;
		*_numBytes = 0;
		return status;
	}

	/*
	    Keep normal firmware loads on the proven path.

	    Build 2026-05-18-linux-word-count-1 successfully loaded and booted the
	    SST image by copying the caller payload once into this kernel buffer and
	    then feeding that buffer directly to the SST loader. The later persistent
	    cache experiment added a second large allocation/copy before every load
	    and regressed into the firmware-copy KDL path again.

	    Leave the cache fields visible in the report for now, but do not make
	    normal firmware writes depend on a second retained image.
	*/
	free_cached_firmware();
	sLastFirmwareCacheStatus = B_NOT_ALLOWED;

	status = copy_sst_firmware_image(kernelFirmware, firmwareSize, copyFlags,
		request.selectedBlock, request.byteLimit, request.byteOffset);
	free(kernelFirmware);
	if (status != B_OK) {
		sLastFirmwareCopyStatus = status;
		*_numBytes = 0;
		return status;
	}

	return B_OK;
}


static status_t
legacy_write(void* cookie, off_t position, const void* buffer,
	size_t* _numBytes)
{
	status_t status;

	if (_numBytes == NULL)
		return B_BAD_VALUE;
	if (!sSstOperationLockInitialized) {
		*_numBytes = 0;
		return B_NO_INIT;
	}

	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK) {
		*_numBytes = 0;
		return status;
	}

	status = legacy_write_locked(cookie, position, buffer, _numBytes);
	release_sem(sSstOperationSemaphore);
	return status;
}


static status_t
legacy_control(void* cookie, uint32 op, void* arg, size_t length)
{
	(void)cookie;
	(void)op;
	(void)arg;
	(void)length;
	return B_DEV_INVALID_IOCTL;
}


static device_hooks sLegacyHooks = {
	legacy_open,
	legacy_close,
	legacy_free,
	legacy_control,
	legacy_read,
	legacy_write,
	NULL,
	NULL,
	NULL,
	NULL
};


extern "C" status_t
init_hardware(void)
{
	return B_OK;
}


extern "C" status_t
init_driver(void)
{
	status_t status;

	/*
	    The legacy devfs loader calls these entry points directly and does not
	    populate module_dependencies[]. Hold an explicit reference so report
	    and firmware requests can safely call the standalone LPE owner.
	*/
	status = terra_sst_lpe_acquire_legacy_resource();
	if (status != B_OK) {
		dprintf(DRIVER_NAME ": cannot acquire LPE resource module: 0x%08"
			B_PRIx32 "\n", static_cast<uint32>(status));
		return status;
	}

	status = initialize_sst_operation_lock();
	if (status != B_OK) {
		terra_sst_lpe_release_legacy_resource();
		return status;
	}

	return B_OK;
}


extern "C" void
uninit_driver(void)
{
	status_t lockStatus;
	bool dspResetRequired;
	bool releaseStreamArea;

	if (!sSstOperationLockInitialized)
		return;

	lockStatus = acquire_sem(sSstOperationSemaphore);
	if (lockStatus != B_OK)
		return;

	dspResetRequired = sSstRuntimeState >= TERRA_SST_STATE_FIRMWARE_RUNNING
		|| sStreamAllocated || sStreamRunning;
	releaseStreamArea = !sStreamAllocated && !sStreamRunning;
	if (dspResetRequired) {
		if (reset_sst_dsp_for_firmware_copy() == B_OK) {
			sSstRuntimeState = TERRA_SST_STATE_RESET;
			releaseStreamArea = true;
		} else if (sStreamAllocated || sStreamRunning) {
			releaseStreamArea = false;
		}
	}

	/*
	    Never free a buffer that the DSP may still be using for DMA. If the
	    reset cannot be proved, retaining the area is safer than returning its
	    pages to the kernel allocator while the hardware still has the address.
	*/
	if (releaseStreamArea)
		release_stream_buffer();

	teardown_sst_interrupt();
	free_cached_firmware();
	release_sem(sSstOperationSemaphore);
	delete_sem(sSstOperationSemaphore);
	sSstOperationSemaphore = -1;
	sSstOperationLockInitialized = false;
	terra_sst_lpe_release_legacy_resource();
}


extern "C" const char**
publish_devices(void)
{
	return sLegacyDevices;
}


extern "C" device_hooks*
find_device(const char* name)
{
	if (name == NULL || strcmp(name, sLegacyDevices[0]) != 0)
		return NULL;

	return &sLegacyHooks;
}


/* ------------------------------------------------------------------------- */
/* Driver module                                                             */
/* ------------------------------------------------------------------------- */

static float
terra_sound_support(device_node* parent)
{
	const char* bus = NULL;
	const char* hid = NULL;
	uint16 i2cAddress = 0;
	if (parent == NULL || sDeviceManager == NULL)
		return -1.0f;

	if (sDeviceManager->get_attr_string(parent, B_DEVICE_BUS, &bus, false)
			!= B_OK) {
		return -1.0f;
	}

	if (bus == NULL || strcmp(bus, "i2c") != 0)
		return 0.0f;

	if (sDeviceManager->get_attr_string(parent, ACPI_DEVICE_HID_ITEM, &hid,
			false) != B_OK) {
		return 0.0f;
	}

	if (hid == NULL || strcmp(hid, TERRASOUND_CODEC_HID) != 0)
		return 0.0f;

	if (sDeviceManager->get_attr_uint16(parent, I2C_DEVICE_SLAVE_ADDR_ITEM,
			&i2cAddress, false) == B_OK
		&& i2cAddress != TERRASOUND_CODEC_ADDR) {
		dprintf(DRIVER_NAME ": refusing %s at unexpected address 0x%04"
			B_PRIx16 "\n", hid, i2cAddress);
		return 0.0f;
	}

	return 0.7f;
}


static device_attr
make_string_device_attr(const char* name, const char* value)
{
	device_attr attr;

	memset(&attr, 0, sizeof(attr));
	attr.name = name;
	attr.type = B_STRING_TYPE;
	attr.value.string = value;
	return attr;
}


static status_t
terra_sound_register_device(device_node* node)
{
	device_attr attrs[4];
	if (node == NULL || sDeviceManager == NULL)
		return B_BAD_VALUE;

	attrs[0] = make_string_device_attr(B_DEVICE_PRETTY_NAME,
		"Terra RT5650 sound");
	attrs[1] = make_string_device_attr("terra_sound/codec", "RT5650");
	attrs[2] = make_string_device_attr("terra_sound/linux_card", "chtrt5650");
	memset(&attrs[3], 0, sizeof(attrs[3]));

	return sDeviceManager->register_node(node, DRIVER_MODULE_NAME, attrs,
		NULL, NULL);
}


/* ------------------------------------------------------------------------- */
/* Polled RT5650 jack worker                                                 */
/* ------------------------------------------------------------------------- */

static int32
terra_sound_jack_worker(void* cookie)
{
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);
	status_t lastLoggedStatus = B_OK;

	if (device == NULL)
		return B_BAD_VALUE;

	while (atomic_get(&device->jackWorkerStop) == 0) {
		bool changed = false;
		status_t status;

		snooze(TERRA_CODEC_JACK_POLL_INTERVAL_US);
		if (atomic_get(&device->jackWorkerStop) != 0)
			break;

		status = acquire_sem(device->codecSemaphore);
		if (status != B_OK) {
			device->jackWorkerStatus = status;
			break;
		}

		if (!device->codec.playbackEnabled) {
			device->jackWorkerStatus = B_OK;
			release_sem(device->codecSemaphore);
			continue;
		}

		device->jackPollCount++;
		status = terra_rt5650_update_output(&device->codec, &changed);
		device->jackWorkerStatus = status;
		if (changed) {
			dprintf(DRIVER_NAME ": jack route changed to %s after poll %"
				B_PRIu32 "\n",
				codec_output_route_name(device->codec.outputRoute),
				device->jackPollCount);
		} else if (status != B_OK && status != lastLoggedStatus) {
			dprintf(DRIVER_NAME ": jack poll failed with status 0x%08"
				B_PRIx32 ", register 0x%02" B_PRIx8 "\n",
				static_cast<uint32>(status), device->codec.lastRegister);
		}
		lastLoggedStatus = status;
		release_sem(device->codecSemaphore);
	}

	return B_OK;
}


static status_t
start_jack_worker(terra_sound_device* device)
{
	status_t status;

	if (device == NULL || device->codecSemaphore < B_OK)
		return B_BAD_VALUE;
	if (device->jackWorkerThread >= B_OK)
		return B_OK;

	atomic_set(&device->jackWorkerStop, 0);
	device->jackWorkerThread = spawn_kernel_thread(terra_sound_jack_worker,
		"terra_sound jack poll", B_LOW_PRIORITY, device);
	if (device->jackWorkerThread < B_OK)
		return device->jackWorkerThread;

	status = resume_thread(device->jackWorkerThread);
	if (status != B_OK) {
		atomic_set(&device->jackWorkerStop, 1);
		kill_thread(device->jackWorkerThread);
		device->jackWorkerThread = -1;
		return status;
	}

	device->jackWorkerStatus = B_OK;
	return B_OK;
}


static status_t
stop_jack_worker(terra_sound_device* device)
{
	status_t threadResult;
	status_t status;

	if (device == NULL)
		return B_BAD_VALUE;
	if (device->jackWorkerThread < B_OK)
		return B_OK;

	atomic_set(&device->jackWorkerStop, 1);
	status = wait_for_thread(device->jackWorkerThread, &threadResult);
	device->jackWorkerThread = -1;
	if (status != B_OK)
		return status;

	return threadResult;
}


static status_t
terra_sound_init_driver(device_node* node, void** _cookie)
{
	terra_sound_device* device;
	device_node* parent;
	i2c_device_interface* i2c;
	i2c_device i2cCookie;
	status_t status;
	uint16 i2cAddress;
	if (node == NULL || _cookie == NULL || sDeviceManager == NULL)
		return B_BAD_VALUE;

	device = static_cast<terra_sound_device*>(calloc(1, sizeof(*device)));
	if (device == NULL)
		return B_NO_MEMORY;

	device->node = node;
	device->codecSemaphore = -1;
	device->jackWorkerThread = -1;
	device->jackWorkerStatus = B_NO_INIT;
	i2c = NULL;
	i2cAddress = TERRASOUND_CODEC_ADDR;

	parent = sDeviceManager->get_parent_node(node);
	if (parent == NULL) {
		free(device);
		return B_DEVICE_NOT_FOUND;
	}

	if (sDeviceManager->get_attr_uint16(parent, I2C_DEVICE_SLAVE_ADDR_ITEM,
			&i2cAddress, false) != B_OK) {
		i2cAddress = TERRASOUND_CODEC_ADDR;
	}

	status = sDeviceManager->get_driver(parent,
		reinterpret_cast<driver_module_info**>(&i2c), &i2cCookie);
	sDeviceManager->put_node(parent);

	if (status != B_OK) {
		free(device);
		return status;
	}

	terra_rt5650_bind(&device->codec, i2c, i2cCookie, i2cAddress);
	device->codecSemaphore = create_sem(1, "terra RT5650 codec");
	if (device->codecSemaphore < B_OK) {
		status = device->codecSemaphore;
		free(device);
		return status;
	}

	status = stop_codec_playback_serialized(device);
	if (status != B_OK) {
		dprintf(DRIVER_NAME ": codec quiesce failed during attach: %"
			B_PRId32 "\n", status);
		delete_sem(device->codecSemaphore);
		free(device);
		return status;
	}

	status = start_jack_worker(device);
	if (status != B_OK) {
		delete_sem(device->codecSemaphore);
		free(device);
		return status;
	}

	status = initialize_sst_operation_lock();
	if (status != B_OK) {
		stop_jack_worker(device);
		delete_sem(device->codecSemaphore);
		free(device);
		return status;
	}
	status = acquire_sem(sSstOperationSemaphore);
	if (status != B_OK) {
		stop_jack_worker(device);
		delete_sem(device->codecSemaphore);
		free(device);
		return status;
	}
	if (sResetCodecDevice != NULL) {
		release_sem(sSstOperationSemaphore);
		stop_jack_worker(device);
		delete_sem(device->codecSemaphore);
		free(device);
		return B_BUSY;
	}
	sResetCodecDevice = device;
	sDeviceModuleRuntime = true;
	release_sem(sSstOperationSemaphore);

	dprintf(DRIVER_NAME ": attached RT5650 at I2C address 0x%02"
		B_PRIx16 "\n", device->codec.address);

	*_cookie = device;
	return B_OK;
}


static void
terra_sound_uninit_driver(void* cookie)
{
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);
	status_t lockStatus;
	bool releaseStreamArea;

	/*
	    Stop and join the only codec-only caller before taking the SST lock.
	    This mirrors Linux cancel_delayed_work_sync() and prevents the worker
	    from observing a freed codec or semaphore during driver teardown.
	*/
	stop_jack_worker(device);

	releaseStreamArea = !sStreamAllocated && !sStreamRunning;
	if (sSstOperationLockInitialized) {
		lockStatus = acquire_sem(sSstOperationSemaphore);
		if (lockStatus != B_OK) {
			/* Retain the binding rather than leave a dangling reset-guard pointer. */
			dprintf(DRIVER_NAME ": teardown lock failed; retaining codec state: %"
				B_PRId32 "\n", lockStatus);
			return;
		}
		if (lockStatus == B_OK) {
			shutdown_playback_locked(device);

			if (sSstRuntimeState >= TERRA_SST_STATE_FIRMWARE_RUNNING
					|| sStreamAllocated || sStreamRunning) {
				if (reset_sst_dsp_for_firmware_copy() == B_OK) {
					sSstRuntimeState = TERRA_SST_STATE_RESET;
					sStreamAllocated = false;
					sStreamRunning = false;
					releaseStreamArea = true;
				}
			}

			teardown_sst_interrupt();
			if (releaseStreamArea)
				release_stream_buffer();
			free_cached_firmware();
			sResetCodecDevice = NULL;
			release_sem(sSstOperationSemaphore);
		}

		delete_sem(sSstOperationSemaphore);
		sSstOperationSemaphore = -1;
		sSstOperationLockInitialized = false;
	}

	sDeviceModuleRuntime = false;
	if (device != NULL && device->codecSemaphore >= B_OK) {
		delete_sem(device->codecSemaphore);
		device->codecSemaphore = -1;
	}
	free(device);
}


static status_t
terra_sound_register_child_devices(void* cookie)
{
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);
	int32 id;
	int written;
	char path[B_DEV_NAME_LENGTH];

	if (device == NULL)
		return B_BAD_VALUE;

	id = sDeviceManager->create_id("terra_sound/device_id");
	if (id < 0)
		return id;

	written = snprintf(path, sizeof(path), DEVICE_PATH_FORMAT,
		static_cast<uint32>(id));
	if (written < 0 || static_cast<size_t>(written) >= sizeof(path))
		return B_BUFFER_OVERFLOW;

	return sDeviceManager->publish_device(device->node, path,
		DEVICE_MODULE_NAME);
}


static driver_module_info sTerraSoundDriverModule = {
	{
		DRIVER_MODULE_NAME,
		0,
		NULL
	},

	terra_sound_support,
	terra_sound_register_device,
	terra_sound_init_driver,
	terra_sound_uninit_driver,
	terra_sound_register_child_devices,
	NULL,
	NULL,
	NULL,
	NULL,
};


module_dependency module_dependencies[] = {
	{ B_DEVICE_MANAGER_MODULE_NAME, reinterpret_cast<module_info**>(&sDeviceManager) },
	{ TERRA_SST_LPE_RESOURCE_MODULE_NAME,
		reinterpret_cast<module_info**>(&gTerraSstLpeResource) },
	{}
};


module_info* modules[] = {
	reinterpret_cast<module_info*>(&sTerraSoundDeviceModule),
	reinterpret_cast<module_info*>(&sTerraSoundDriverModule),
	NULL
};

/* end of TerraSound.cpp */
