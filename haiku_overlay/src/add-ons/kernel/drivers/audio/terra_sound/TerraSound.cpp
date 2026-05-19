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
        - keep RT5650 register access isolated from Intel SST transport work
        - provide explicit diagnostic SST firmware and IPC bring-up hooks
        - publish a small diagnostic audio device while PCM support is built

    This file intentionally does NOT contain:

        - SSP2 DMA or PCM ring-buffer management
        - Haiku multi_audio buffer exchange
        - speculative codec power/routing writes
*/


#include <ACPI.h>
#include <KernelExport.h>
#include <device_manager.h>
#include <i2c.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "TerraSstRegisters.h"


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
#define DEVICE_PATH_FORMAT "audio/terra_sound/%" B_PRIu32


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

#define RT5645_VENDOR_ID 0xfd
#define RT5645_VENDOR_ID1 0xfe
#define RT5645_VENDOR_ID2 0xff
#define RT5650_DEVICE_ID 0x6419

#define TERRASOUND_LPE_MMIO_BASE 0x91000000U
#define TERRASOUND_LPE_MMIO_LENGTH 0x00200000U
#define TERRASOUND_LPE_SHIM_BASE 0x9131e000U
#define TERRASOUND_LPE_SHIM_LENGTH 0x00001000U
#define TERRASOUND_LPE_SRAM_BASE 0x20000000U
#define TERRASOUND_LPE_SRAM_LENGTH 0x00100000U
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

#define TERRASOUND_EXPECTED_FW_SIZE 701694
#define TERRA_SOUND_BUILD_TAG "2026-05-19-transport-stabilization-1"
#define TERRA_KERNEL_BASE 0xffffffff80000000ULL
#define TERRA_SST_MMIO_WORD_BYTES 4U
#define TERRA_SST_MMIO_WORD_MASK (TERRA_SST_MMIO_WORD_BYTES - 1U)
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

#define TERRA_SST_TEST_PCM_BUFFER_SIZE 24576
#define TERRA_SST_TEST_PCM_PERIOD_SIZE 6144
#define TERRA_SST_TEST_PCM_FRAME_BYTES 8
#define TERRA_SST_TEST_SAMPLE_RATE 48000
#define TERRA_SST_TEST_TONE_HZ_X100 26163
#define TERRA_SST_TEST_TONE_AMPLITUDE 0x00300000
#define TERRA_SOUND_MIN_DEVICE_REPORT_SIZE 512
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

struct terra_sst_ipc_dsp_header {
	uint8 moduleIndexId;
	uint8 pipeId;
	uint16 moduleId;
	uint16 commandId;
	uint16 payloadLength;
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

#pragma pack(pop)


/* ------------------------------------------------------------------------- */
/* Device state                                                              */
/* ------------------------------------------------------------------------- */

struct terra_sound_device {
	device_node* node;
	i2c_device_interface* i2c;
	i2c_device i2cCookie;
	uint16 i2cAddress;
	uint16 vendor;
	uint16 vendor1;
	uint16 deviceId;
	uint32 openCount;
	bool codecConfirmed;
};


/* ------------------------------------------------------------------------- */
/* Global modules                                                            */
/* ------------------------------------------------------------------------- */

static device_manager_info* sDeviceManager;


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
static void* sStreamTestBuffer;
static uint32 sLastStreamBufferAddress;
static uint32 sLastStreamBufferSize;
static uint32 sLastStreamFragmentSize;
static uint32 sLastStreamTimestampAddress;
static uint32 sLastStreamAllocPayloadSize;
static status_t sLastStreamAreaStatus = B_NO_INIT;
static status_t sLastStreamMapStatus = B_NO_INIT;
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
static area_id sSstIramArea = B_ERROR;
static area_id sSstDramArea = B_ERROR;
static area_id sSstDdrArea = B_ERROR;
static volatile uint8* sSstIram;
static volatile uint8* sSstDram;
static volatile uint8* sSstDdr;
static uint8* sCachedFirmware;
static size_t sCachedFirmwareSize;
static status_t sLastFirmwareCacheStatus = B_NO_INIT;
static uint32 sSstRuntimeState = TERRA_SST_STATE_EMPTY;

/*
    DDR fault windows

    The Terra ACPI LPEA firmware resource reports a contiguous 1 MiB region,
    but live
    Haiku probes have shown that selected pages inside that resource can hang
    or panic the kernel when mapped. Keep these ranges centralized so map-only
    and write operations both reject known crash-class windows before calling
    map_physical_memory().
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
	"audio/terra_sound/0",
	NULL
};


/* ------------------------------------------------------------------------- */
/* RT5650 register access                                                    */
/* ------------------------------------------------------------------------- */

/*
    RT5645/RT5650 register I/O

    The Realtek codec uses 8-bit register addresses and 16-bit big-endian
    register values. Haiku's I2C device interface accepts a command buffer
    followed by a read or write data buffer, which maps directly to the
    register-index-then-value transaction used by the Linux regmap driver.
*/

static status_t
rt5650_read(terra_sound_device* device, uint8 reg, uint16* value)
{
	uint8 buffer[2] = { 0, 0 };
	status_t status;

	if (device == NULL || device->i2c == NULL || value == NULL)
		return B_BAD_VALUE;

	status = device->i2c->exec_command(device->i2cCookie, I2C_OP_READ_STOP,
		&reg, sizeof(reg), buffer, sizeof(buffer));
	if (status != B_OK)
		return status;

	*value = static_cast<uint16>((static_cast<uint16>(buffer[0]) << 8)
		| static_cast<uint16>(buffer[1]));
	return B_OK;
}


static status_t TERRA_MAYBE_UNUSED
// cppcheck-suppress unusedFunction
rt5650_write(terra_sound_device* device, uint8 reg, uint16 value)
{
	uint8 buffer[2];

	if (device == NULL || device->i2c == NULL)
		return B_BAD_VALUE;

	buffer[0] = static_cast<uint8>(value >> 8);
	buffer[1] = static_cast<uint8>(value & 0xff);

	return device->i2c->exec_command(device->i2cCookie, I2C_OP_WRITE_STOP,
		&reg, sizeof(reg), buffer, sizeof(buffer));
}


static status_t
rt5650_confirm(terra_sound_device* device)
{
	status_t status;

	status = rt5650_read(device, RT5645_VENDOR_ID, &device->vendor);
	if (status != B_OK)
		return status;

	status = rt5650_read(device, RT5645_VENDOR_ID1, &device->vendor1);
	if (status != B_OK)
		return status;

	status = rt5650_read(device, RT5645_VENDOR_ID2, &device->deviceId);
	if (status != B_OK)
		return status;

	device->codecConfirmed = device->vendor1 == 0x10ec
		&& device->deviceId == RT5650_DEVICE_ID;

	return device->codecConfirmed ? B_OK : B_ERROR;
}


static area_id
map_volatile_physical_memory(const char* name, phys_addr_t physicalAddress,
	size_t size, uint32 protection, volatile uint8** _address)
{
	void* address = NULL;
	area_id area;

	if (_address == NULL)
		return B_BAD_VALUE;

	area = map_physical_memory(name, physicalAddress, size,
		B_ANY_KERNEL_ADDRESS, protection, &address);
	if (area >= B_OK) {
		if (reinterpret_cast<addr_t>(address) < TERRA_KERNEL_BASE) {
			delete_area(area);
			*_address = NULL;
			return B_BAD_ADDRESS;
		}
		*_address = static_cast<volatile uint8*>(address);
	} else {
		*_address = NULL;
	}

	return area;
}


static area_id
map_volatile_physical_memory(const char* name, phys_addr_t physicalAddress,
	size_t size, uint32 protection, volatile uint32** _address)
{
	void* address = NULL;
	area_id area;

	if (_address == NULL)
		return B_BAD_VALUE;

	area = map_physical_memory(name, physicalAddress, size,
		B_ANY_KERNEL_ADDRESS, protection, &address);
	if (area >= B_OK) {
		if (reinterpret_cast<addr_t>(address) < TERRA_KERNEL_BASE) {
			delete_area(area);
			*_address = NULL;
			return B_BAD_ADDRESS;
		}
		*_address = static_cast<volatile uint32*>(address);
	} else {
		*_address = NULL;
	}

	return area;
}


static volatile uint32*
sst_mmio32(volatile uint8* base, uint32 offset)
{
	return static_cast<volatile uint32*>(
		static_cast<volatile void*>(base + offset));
}


static volatile uint64*
sst_mmio64(volatile uint8* base, uint32 offset)
{
	return static_cast<volatile uint64*>(
		static_cast<volatile void*>(base + offset));
}


static uint32
status_to_report_word(status_t status)
{
	return static_cast<uint32>(status);
}


static uint32
read_uint32_le_padded(const uint8* bytes, size_t byteCount)
{
	uint32 value = 0;

	if (bytes == NULL || reinterpret_cast<addr_t>(bytes) < B_PAGE_SIZE)
		return 0;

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
build_report(terra_sound_device* device, char* buffer, size_t bufferSize)
{
	int written;

	if (device == NULL || buffer == NULL || bufferSize == 0)
		return B_BAD_VALUE;
	if (bufferSize < TERRA_SOUND_MIN_DEVICE_REPORT_SIZE)
		return B_BUFFER_OVERFLOW;

	written = snprintf(buffer, bufferSize,
		"Terra sound driver\n"
		"driver_build_tag: " TERRA_SOUND_BUILD_TAG "\n"
		"codec: RT5650\n"
		"hid: %s\n"
		"i2c_address: 0x%02" B_PRIx16 "\n"
		"vendor_id: 0x%04" B_PRIx16 "\n"
		"vendor_id1: 0x%04" B_PRIx16 "\n"
		"vendor_id2: 0x%04" B_PRIx16 "\n"
		"codec_confirmed: %s\n"
		"linux_card: chtrt5650\n"
		"codec_dai: rt5645-aif1\n"
		"cpu_dai: ssp2-port\n"
		"backend_format: 48000 Hz stereo S24_LE, 4 slots, 24 bits\n"
		"pcm_transport: pending Intel SST/LPE support\n",
		TERRASOUND_CODEC_HID,
		device->i2cAddress,
		device->vendor,
		device->vendor1,
		device->deviceId,
		device->codecConfirmed ? "yes" : "no");

	if (written < 0 || static_cast<size_t>(written) >= bufferSize)
		return B_BUFFER_OVERFLOW;

	return B_OK;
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
	if (firmwareAddress < B_PAGE_SIZE)
		return B_BAD_ADDRESS;

	if (offset > ~firmwareAddress)
		return B_BAD_ADDRESS;

	source = firmware + offset;
	sourceAddress = reinterpret_cast<addr_t>(source);
	if (sourceAddress < B_PAGE_SIZE || sourceAddress < firmwareAddress)
		return B_BAD_ADDRESS;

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
	if (firmware == NULL || allZero == NULL)
		return B_BAD_VALUE;

	*allZero = false;
	if (size > firmwareSize || sourceOffset > firmwareSize - size)
		return B_BAD_VALUE;

	for (size_t index = 0; index < static_cast<size_t>(size); index++) {
		if (firmware[sourceOffset + index] != 0)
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
	    writes explicit: selected block 17 may write the known-good prefix, but
	    all-block requests skip zero-fill and report the skipped range.
	    DDR zero-fill is still skip-only until we have an equivalent safe range.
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
	if (base == NULL || limit == NULL || name == NULL)
		return B_BAD_VALUE;

	switch (blockType) {
		case TERRA_SST_RAM_IRAM:
			*base = TERRA_SST_LPE_HOST_BASE + TERRA_SST_IRAM_OFFSET;
			*limit = TERRA_SST_IRAM_SIZE;
			*name = "terra_sst_iram_copy";
			return B_OK;

		case TERRA_SST_RAM_DRAM:
			*base = TERRA_SST_LPE_HOST_BASE + TERRA_SST_DRAM_OFFSET;
			*limit = TERRA_SST_DRAM_SIZE;
			*name = "terra_sst_dram_copy";
			return B_OK;

		case TERRA_SST_RAM_DDR:
			*base = TERRA_SST_DDR_HOST_BASE;
			*limit = TERRA_SST_DDR_HOST_SIZE;
			*name = "terra_sst_ddr_copy";
			return B_OK;

		case TERRA_SST_RAM_CUSTOM_INFO:
			return B_OK;

		default:
			return B_BAD_VALUE;
	}
}


static void
unmap_sst_firmware_memory(void)
{
	if (sSstDdrArea >= B_OK) {
		delete_area(sSstDdrArea);
		sSstDdrArea = B_ERROR;
		sSstDdr = NULL;
	}

	if (sSstDramArea >= B_OK) {
		delete_area(sSstDramArea);
		sSstDramArea = B_ERROR;
		sSstDram = NULL;
	}

	if (sSstIramArea >= B_OK) {
		delete_area(sSstIramArea);
		sSstIramArea = B_ERROR;
		sSstIram = NULL;
	}
}


static status_t TERRA_MAYBE_UNUSED
ensure_sst_firmware_memory_mapped(void)
{
	status_t status;

	/*
	    Linux maps the SST IRAM, DRAM, and DDR resources once during ACPI
	    probe and then copies firmware through those stable __iomem pointers.
	    The diagnostic Terra loader used to map and unmap physical windows for
	    each request. That made bring-up convenient, but it is not the Linux
	    shape and it repeatedly exposed DDR page faults. Keep the persistent
	    mapping behind explicit firmware-load operations for now.
	*/
	if (sSstIramArea < B_OK) {
		status = map_volatile_physical_memory("terra_sst_iram_resource",
			TERRA_SST_LPE_HOST_BASE + TERRA_SST_IRAM_OFFSET,
			TERRA_SST_IRAM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA,
			&sSstIram);
		if (status < B_OK)
			return status;

		sSstIramArea = status;
	}

	if (sSstDramArea < B_OK) {
		status = map_volatile_physical_memory("terra_sst_dram_resource",
			TERRA_SST_LPE_HOST_BASE + TERRA_SST_DRAM_OFFSET,
			TERRA_SST_DRAM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA,
			&sSstDram);
		if (status < B_OK)
			return status;

		sSstDramArea = status;
	}

	if (sSstDdrArea < B_OK) {
		status = map_volatile_physical_memory("terra_sst_ddr_resource",
			TERRA_SST_DDR_HOST_BASE, TERRA_SST_DDR_HOST_SIZE,
			B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &sSstDdr);
		if (status < B_OK)
			return status;

		sSstDdrArea = status;
	}

	return B_OK;
}


static volatile uint8*
firmware_resource_base_for_type(uint32 blockType)
{
	switch (blockType) {
		case TERRA_SST_RAM_IRAM:
			return sSstIram;

		case TERRA_SST_RAM_DRAM:
			return sSstDram;

		case TERRA_SST_RAM_DDR:
			return sSstDdr;

		default:
			return NULL;
	}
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
	phys_addr_t mappedPhysicalAddress;
	phys_addr_t physicalPageOffset;
	uint32 accessSize;
	uint32 limit;
	const char* name;
	area_id area;
	volatile uint8* mappedBase;
	size_t pageOffset;
	size_t mappedSize;
	uint32 copiedBytes;
	uint32 chunkLimit;
	status_t status;
	bool ddrCopy;
	bool linuxLoad;
	bool persistentMapping;
	bool zeroFill;

	if (firmware == NULL)
		return B_BAD_VALUE;

	linuxLoad = (copyFlags & TERRA_SST_COPY_FLAG_LINUX_LOAD) != 0;
	persistentMapping = false;

	if (!should_copy_firmware_block(blockType, copyFlags))
		return B_OK;

	status = validate_firmware_copy_window(blockType, ramOffset, size,
		byteLimit, byteOffset);
	if (status != B_OK)
		return status;

	sourceOffset += byteOffset;
	if (sourceOffset < byteOffset)
		return B_BAD_VALUE;

	ramOffset += byteOffset;
	if (ramOffset < byteOffset)
		return B_BAD_VALUE;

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
	if (!linuxLoad && (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0) {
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

	if (!linuxLoad && (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0) {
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

	    The linux-load mode intentionally means "Linux firmware semantics",
	    not "try every Linux implementation detail in a half-attached Haiku
	    diagnostic driver". Linux maps resources during the 808622A8 ACPI
	    probe, after the OS owns that device. Terra does not own the LPEA node
	    yet, and the persistent raw-mapping experiment crashed the target.

	    Until this driver attaches to the LPE ACPI device directly, keep the
	    proven Haiku-safe block mapping shape while preserving the Linux copy
	    semantics: reset in the same request, table order, and complete
	    32-bit firmware words only.
	*/
	physicalAddress = base + ramOffset;
	if (physicalAddress < base)
		return B_BAD_VALUE;
	sLastFirmwareCopyPhysicalAddress = static_cast<uint64>(physicalAddress);

	physicalPageOffset = physicalAddress % B_PAGE_SIZE;
	pageOffset = static_cast<size_t>(physicalPageOffset);
	mappedPhysicalAddress = physicalAddress - physicalPageOffset;
	mappedSize = pageOffset + static_cast<size_t>(accessSize);
	if (mappedSize < pageOffset)
		return B_BAD_VALUE;

	if ((mappedSize % B_PAGE_SIZE) != 0) {
		size_t extraBytes;
		size_t roundedSize;

		extraBytes = B_PAGE_SIZE - (mappedSize % B_PAGE_SIZE);
		roundedSize = mappedSize + extraBytes;
		if (roundedSize < mappedSize)
			return B_BAD_VALUE;

		mappedSize = roundedSize;
	}

	if (persistentMapping) {
		mappedBase = firmware_resource_base_for_type(blockType);
		if (mappedBase == NULL)
			return B_NO_INIT;

		area = B_ERROR;
		mappedPhysicalAddress = base;
		pageOffset = static_cast<size_t>(ramOffset);
		mappedSize = static_cast<size_t>(limit);
		sLastFirmwareMapPhysical = static_cast<uint64>(mappedPhysicalAddress);
		sLastFirmwareMapSize = static_cast<uint64>(mappedSize);
		sLastFirmwareMapPageOffset = static_cast<uint32>(pageOffset);
		sLastFirmwareMapVirtual = reinterpret_cast<addr_t>(
			const_cast<uint8*>(mappedBase));
	} else {
		area = map_volatile_physical_memory(name, mappedPhysicalAddress,
			mappedSize, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &mappedBase);
		sLastFirmwareMapPhysical = static_cast<uint64>(mappedPhysicalAddress);
		sLastFirmwareMapSize = static_cast<uint64>(mappedSize);
		sLastFirmwareMapPageOffset = static_cast<uint32>(pageOffset);
		if (area < B_OK) {
			sLastFirmwareMapStatus = area;
			return area;
		}

		sLastFirmwareMapVirtual = reinterpret_cast<addr_t>(
			const_cast<uint8*>(mappedBase));
	}

	status = validate_firmware_mapping(mappedBase, mappedSize, pageOffset);
	if (status != B_OK) {
		sLastFirmwareMapStatus = status;
		if (!persistentMapping)
			delete_area(area);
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
			uint32 value;

			payloadBytes = chunkSize - chunkOffset;
			if (payloadBytes > TERRA_SST_MMIO_WORD_BYTES)
				payloadBytes = TERRA_SST_MMIO_WORD_BYTES;

			blockByteOffset = copiedBytes + chunkOffset;
			sLastFirmwareCopyProgress = blockByteOffset;
			sLastFirmwareCopyPhysicalAddress =
				physicalAddress + chunkOffset;

			if (blockByteOffset > accessSize) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				if (!persistentMapping)
					delete_area(area);
				return B_BAD_ADDRESS;
			}

			mappedWriteOffset = pageOffset + blockByteOffset;
			if (mappedWriteOffset > mappedSize - sizeof(uint32)) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				if (!persistentMapping)
					delete_area(area);
				return B_BAD_ADDRESS;
			}

			if ((mappedWriteOffset % sizeof(uint32)) != 0) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				if (!persistentMapping)
					delete_area(area);
				return B_BAD_ADDRESS;
			}

			sLastFirmwareWriteVirtual = sLastFirmwareMapVirtual
				+ mappedWriteOffset;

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
				if (!persistentMapping)
					delete_area(area);
				return B_BAD_VALUE;
			}

			sourceReadOffset = sourceOffset
				+ static_cast<size_t>(blockByteOffset);
			if (sourceReadOffset < sourceOffset
					|| sourceReadOffset > firmwareSize
					|| static_cast<size_t>(payloadBytes)
						> firmwareSize - sourceReadOffset) {
				sLastFirmwareMapStatus = B_BAD_VALUE;
				if (!persistentMapping)
					delete_area(area);
				return B_BAD_VALUE;
			}

			source = firmware + sourceReadOffset;
			if (reinterpret_cast<addr_t>(source) < B_PAGE_SIZE) {
				sLastFirmwareMapStatus = B_BAD_ADDRESS;
				if (!persistentMapping)
					delete_area(area);
				return B_BAD_ADDRESS;
			}

			value = static_cast<uint32>(source[0])
				| (static_cast<uint32>(source[1]) << 8)
				| (static_cast<uint32>(source[2]) << 16)
				| (static_cast<uint32>(source[3]) << 24);

			*sst_mmio32(mappedBase,
				static_cast<uint32>(mappedWriteOffset)) = value;
			sLastFirmwareCopyProgress = blockByteOffset + payloadBytes;
			sLastFirmwareCopyPhysicalAddress =
				physicalAddress + chunkOffset + payloadBytes;
			chunkOffset += payloadBytes;
		}

		copiedBytes += chunkSize;
		if (ddrCopy && TERRA_SST_DDR_COPY_PAUSE_US > 0)
			snooze(TERRA_SST_DDR_COPY_PAUSE_US);
	}

	if (!persistentMapping)
		delete_area(area);

	/* Ensure firmware writes are completed before potential DSP start. */
	MemoryBarrier();
	return B_OK;
}


static status_t
reset_sst_dsp_for_firmware_copy(void)
{
	area_id area;
	volatile uint8* shim;
	volatile uint64* csr;
	uint64 value;

	area = map_volatile_physical_memory("terra_sst_shim_reset",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &shim);
	if (area < B_OK) {
		sLastShimResetStatus = area;
		return area;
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
	*csr = value;
	snooze(10);
	sLastShimCsrAsserted = *csr;

	value = sLastShimCsrAsserted & ~TERRA_SST_CSR_LPE_RESET;
	*csr = value;
	snooze(10);
	sLastShimCsrReleased = *csr;

	delete_area(area);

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
	area_id area;
	volatile uint8* dram;
	volatile uint32* ddrBase;
	volatile uint32* feature;
	uint32 featureValue;

	area = map_volatile_physical_memory("terra_sst_dccm_config",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_DRAM_OFFSET,
		B_PAGE_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &dram);
	if (area < B_OK) {
		sLastDccmConfigStatus = area;
		return area;
	}

	ddrBase = sst_mmio32(dram, TERRA_SST_DCCM_DDR_BASE_OFFSET);
	feature = sst_mmio32(dram, TERRA_SST_DCCM_FEATURE_BASE_OFFSET);

	*ddrBase = TERRA_SST_DDR_HOST_BASE;
	featureValue = 1 << TERRA_SST_DCCM_BSS_RESET_BIT;
	*feature = featureValue;

	sLastDccmDdrBase = *ddrBase;
	sLastDccmFeature = *feature;

	delete_area(area);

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


static void
fill_sst_dsp_header(terra_sst_ipc_dsp_header* header, uint16 commandId,
	uint8 pipeId, uint16 payloadLength)
{
	if (header == NULL)
		return;

	header->moduleIndexId = 0xff;
	header->pipeId = pipeId;
	header->moduleId = 0;
	header->commandId = commandId;
	header->payloadLength = payloadLength;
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

	    This diagnostic driver does not install the LPE interrupt handler yet.
	    Keep the busy interrupt masked and poll/ack manually so firmware
	    responses cannot turn into an unhandled interrupt storm.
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

	snooze(100000);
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


static status_t
start_sst_dsp_after_firmware_copy(void)
{
	area_id area;
	volatile uint8* shim;
	volatile uint64* csr;
	uint64 value;

	area = map_volatile_physical_memory("terra_sst_shim_start",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &shim);
	if (area < B_OK) {
		sLastShimStartStatus = area;
		return area;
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

		if (sLastShimIpcx != 0 || sLastShimIpcd != 0
				|| sLastShimIsrx != 0 || sLastShimIsrd != 0) {
			break;
		}
	}

	if (sLastShimIpcd != 0) {
		area_id mailboxArea;
		volatile const uint32* receiveMailbox;

		/*
		    Linux's mbox_recv_off is relative to the mailbox block, not the
		    SHIM block. Map that receive page separately so the diagnostic
		    payload read stays inside the intended MMIO area.
		*/
		void* mailboxAddress = NULL;
		mailboxArea = map_physical_memory("terra_sst_mbox_recv",
			TERRA_SST_LPE_HOST_BASE + TERRA_SST_MBOX_OFFSET
				+ TERRA_SST_MBOX_RECV_OFFSET,
			B_PAGE_SIZE, B_ANY_KERNEL_ADDRESS, B_KERNEL_READ_AREA,
			&mailboxAddress);
		receiveMailbox = static_cast<volatile const uint32*>(mailboxAddress);
		if (mailboxArea < B_OK) {
			sLastMboxReceiveStatus = mailboxArea;
		} else {
			for (uint32 i = 0; i < 8; i++)
				sLastMboxReceiveWords[i] = receiveMailbox[i];

			delete_area(mailboxArea);
			sLastMboxReceiveStatus = B_OK;
		}

		ack_sst_dsp_to_host_ipc(shim, sLastShimIpcd,
			sLastShimImrxConfigured, &sLastIpcAckIsrx,
			&sLastIpcAckIpcd, &sLastIpcAckImrx,
			&sLastPostAckIsrx, &sLastPostAckIpcd);
		sLastIpcAckStatus = B_OK;
	}

	delete_area(area);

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
	area_id shimArea;
	area_id mailboxArea;
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_ipc_dsp_header dspHeader;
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

	shimArea = map_volatile_physical_memory("terra_sst_host_ipc_shim",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &shim);
	if (shimArea < B_OK) {
		sLastHostIpcStatus = shimArea;
		return shimArea;
	}

	mailboxArea = map_volatile_physical_memory("terra_sst_host_ipc_mbox",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &mailbox);
	if (mailboxArea < B_OK) {
		delete_area(shimArea);
		sLastHostIpcStatus = mailboxArea;
		return mailboxArea;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0) {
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

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_LARGE) != 0) {
		volatile const uint32* receiveMailbox;

		receiveMailbox = mailbox
			+ (TERRA_SST_MBOX_RECV_OFFSET / sizeof(uint32));
		for (uint32 i = 0; i < 8; i++)
			sLastHostIpcMboxWords[i] = receiveMailbox[i];

		sLastHostIpcMboxStatus = B_OK;
	}

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);

out:
	delete_area(mailboxArea);
	delete_area(shimArea);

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
fill_sst_ssp_command(terra_sst_sba_hw_set_ssp* command)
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
	command->switchState = TERRA_SST_SSP_SWITCH_ON;
	command->slotMode = encode_sst_ssp_slot_mode();
	command->activeTxSlotMap = 0xff00 | 0x0f;
	command->activeRxSlotMap = 0xff00 | 0x0f;
	command->frameSyncFrequency = TERRA_SST_SSP_FS_48_KHZ;
	command->polarity = TERRA_SST_SSP_FS_ACTIVE_HIGH;
	command->frameSyncWidth = 1;
	command->protocolStartDelay = TERRA_SST_SSP_MODE_PCM;
}


static status_t
post_sst_configure_ssp_ipc(void)
{
	area_id shimArea;
	area_id mailboxArea;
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

	fill_sst_ssp_command(&command);

	shimArea = map_volatile_physical_memory("terra_sst_ssp_ipc_shim",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &shim);
	if (shimArea < B_OK) {
		sLastHostIpcStatus = shimArea;
		return shimArea;
	}

	mailboxArea = map_volatile_physical_memory("terra_sst_ssp_ipc_mbox",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &mailbox);
	if (mailboxArea < B_OK) {
		delete_area(shimArea);
		sLastHostIpcStatus = mailboxArea;
		return mailboxArea;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0) {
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

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_LARGE) != 0) {
		volatile const uint32* receiveMailbox;

		receiveMailbox = mailbox
			+ (TERRA_SST_MBOX_RECV_OFFSET / sizeof(uint32));
		for (uint32 i = 0; i < 8; i++)
			sLastHostIpcMboxWords[i] = receiveMailbox[i];

		sLastHostIpcMboxStatus = B_OK;
	}

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);

out:
	delete_area(mailboxArea);
	delete_area(shimArea);

	sLastHostIpcStatus = status;
	return status;
}


static void
fill_sst_swm_command(terra_sst_sba_set_swm* command, uint16 outputLocationId,
	uint16 inputLocationId)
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
	command->switchState = TERRA_SST_SWM_ON;
	command->inputCount = 1;
	command->input[0].locationId = inputLocationId;
	command->input[0].moduleId = TERRA_SST_DSP_DEFAULT_MODULE_ID;
}


static status_t
post_sst_swm_route_ipc(uint32 taskId, uint16 outputLocationId,
	uint16 inputLocationId)
{
	area_id shimArea;
	area_id mailboxArea;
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

	fill_sst_swm_command(&command, outputLocationId, inputLocationId);

	shimArea = map_volatile_physical_memory("terra_sst_swm_ipc_shim",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &shim);
	if (shimArea < B_OK) {
		sLastHostIpcStatus = shimArea;
		return shimArea;
	}

	mailboxArea = map_volatile_physical_memory("terra_sst_swm_ipc_mbox",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &mailbox);
	if (mailboxArea < B_OK) {
		delete_area(shimArea);
		sLastHostIpcStatus = mailboxArea;
		return mailboxArea;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0) {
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

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_LARGE) != 0) {
		volatile const uint32* receiveMailbox;

		receiveMailbox = mailbox
			+ (TERRA_SST_MBOX_RECV_OFFSET / sizeof(uint32));
		for (uint32 i = 0; i < 8; i++)
			sLastHostIpcMboxWords[i] = receiveMailbox[i];

		sLastHostIpcMboxStatus = B_OK;
	}

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);

out:
	delete_area(mailboxArea);
	delete_area(shimArea);

	sLastHostIpcStatus = status;
	return status;
}


static status_t
post_sst_playback_route_ipcs(void)
{
	status_t status;

	status = post_sst_swm_route_ipc(TERRA_SST_TASK_ID_MMX,
		TERRA_SST_SWM_OUT_MEDIA0, TERRA_SST_SWM_IN_MEDIA1);
	if (status != B_OK)
		return status;

	status = post_sst_swm_route_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_SWM_OUT_CODEC0, TERRA_SST_SWM_IN_PCM0);
	if (status != B_OK)
		return status;

	return post_sst_swm_route_ipc(TERRA_SST_TASK_ID_SBA,
		TERRA_SST_SWM_OUT_CODEC1, TERRA_SST_SWM_IN_PCM0);
}


static void
fill_sst_pcm_codec_params(uint8* codecParams, size_t codecParamsSize)
{
	if (codecParams == NULL || codecParamsSize < 16)
		return;

	memset(codecParams, 0, codecParamsSize);

	codecParams[0] = 2;
	codecParams[1] = 24;
	codecParams[2] = 0;
	codecParams[3] = 0;

	write_uint32_le(codecParams + 4, 48000);

	codecParams[8] = 0;
	codecParams[9] = 1;
	for (uint32 i = 2; i < 8; i++)
		codecParams[8 + i] = 0xff;
}


static void
write_stream_test_sample(uint8* sample, int32 value)
{
	if (sample == NULL)
		return;

	sample[0] = static_cast<uint8>(value & 0xff);
	sample[1] = static_cast<uint8>((value >> 8) & 0xff);
	sample[2] = static_cast<uint8>((value >> 16) & 0xff);
	sample[3] = static_cast<uint8>((value >> 24) & 0xff);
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
	    The diagnostic stream is Linux-shaped S24_LE stereo at 48 kHz.
	    ALSA's S24_LE transport uses a 32-bit little-endian container with
	    24 significant sample bits, so each stereo frame is eight bytes.

	    Earlier bring-up intentionally filled this buffer with zeroes while
	    proving the SST IPC path. That was useful for safety, but it also
	    guaranteed silence even if the DSP and codec route were correct. This
	    The square wave is generated with a small fixed-point phase counter.
	    This keeps the diagnostic free of floating point while still producing
	    middle C closely enough for a microphone-side frequency detector.
	*/

	buffer = static_cast<uint8*>(sStreamTestBuffer);
	phase = 0;
	frames = TERRA_SST_TEST_PCM_BUFFER_SIZE / TERRA_SST_TEST_PCM_FRAME_BYTES;

	for (uint32 frame = 0; frame < frames; frame++) {
		int32 sample = phase < ((TERRA_SST_TEST_SAMPLE_RATE * 100) / 2)
			? TERRA_SST_TEST_TONE_AMPLITUDE
			: -TERRA_SST_TEST_TONE_AMPLITUDE;
		uint8* output = buffer + (frame * TERRA_SST_TEST_PCM_FRAME_BYTES);

		write_stream_test_sample(output, sample);
		write_stream_test_sample(output + 4, sample);

		phase += TERRA_SST_TEST_TONE_HZ_X100;
		if (phase >= TERRA_SST_TEST_SAMPLE_RATE * 100)
			phase -= TERRA_SST_TEST_SAMPLE_RATE * 100;
	}
}


static status_t
prepare_stream_test_buffer(void)
{
	physical_entry entry;
	int32 mapStatus;
	status_t status;

	if (sStreamTestArea >= B_OK) {
		delete_area(sStreamTestArea);
		sStreamTestArea = B_ERROR;
		sStreamTestBuffer = NULL;
	}

	sStreamTestBuffer = NULL;
	sStreamTestArea = create_area("terra_sst_pcm_test",
		&sStreamTestBuffer, B_ANY_KERNEL_ADDRESS,
		TERRA_SST_TEST_PCM_BUFFER_SIZE, B_32_BIT_CONTIGUOUS,
		B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA);
	sLastStreamAreaStatus = sStreamTestArea < B_OK
		? sStreamTestArea : B_OK;
	if (sStreamTestArea < B_OK)
		return sStreamTestArea;

	fill_stream_test_tone();

	mapStatus = get_memory_map(sStreamTestBuffer,
		TERRA_SST_TEST_PCM_BUFFER_SIZE, &entry, 1);
	if (mapStatus < B_OK) {
		status = mapStatus;
		sLastStreamMapStatus = status;
		delete_area(sStreamTestArea);
		sStreamTestArea = B_ERROR;
		sStreamTestBuffer = NULL;
		return status;
	}

	if (entry.size < TERRA_SST_TEST_PCM_BUFFER_SIZE
			|| entry.address > 0xffffffffULL) {
		sLastStreamMapStatus = B_BAD_VALUE;
		delete_area(sStreamTestArea);
		sStreamTestArea = B_ERROR;
		sStreamTestBuffer = NULL;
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
	area_id shimArea;
	area_id mailboxArea;
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_ipc_dsp_header dspHeader;
	terra_sst_alloc_mrfld allocParams;
	uint8 ipcPayload[sizeof(terra_sst_ipc_dsp_header)
		+ sizeof(terra_sst_alloc_mrfld)];
	uint64 header;
	uint32 payloadBytes;
	status_t status;

	status = prepare_stream_test_buffer();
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

	shimArea = map_volatile_physical_memory("terra_sst_alloc_ipc_shim",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &shim);
	if (shimArea < B_OK) {
		sLastHostIpcStatus = shimArea;
		return shimArea;
	}

	mailboxArea = map_volatile_physical_memory("terra_sst_alloc_ipc_mbox",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &mailbox);
	if (mailboxArea < B_OK) {
		delete_area(shimArea);
		sLastHostIpcStatus = mailboxArea;
		return mailboxArea;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0) {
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

	if ((sLastHostIpcIpcd & TERRA_SST_IPC_LARGE) != 0) {
		volatile const uint32* receiveMailbox;

		receiveMailbox = mailbox
			+ (TERRA_SST_MBOX_RECV_OFFSET / sizeof(uint32));
		for (uint32 i = 0; i < 8; i++)
			sLastHostIpcMboxWords[i] = receiveMailbox[i];

		sLastHostIpcMboxStatus = B_OK;
	}

	ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX),
		&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
		&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
		&sLastHostIpcPostAckIpcd);
	status = B_OK;

out:
	delete_area(mailboxArea);
	delete_area(shimArea);

	sLastHostIpcStatus = status;
	return status;
}


static status_t
post_sst_start_stream_ipc(void)
{
	area_id shimArea;
	area_id mailboxArea;
	volatile uint8* shim;
	volatile uint32* mailbox;
	terra_sst_ipc_dsp_header dspHeader;
	uint16 startData = 0;
	uint8 ipcPayload[12];
	uint64 header;
	uint64 imrxBeforeStart;
	uint32 payloadBytes;
	status_t status = B_OK;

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

	shimArea = map_volatile_physical_memory("terra_sst_start_ipc_shim",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_SHIM_OFFSET,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &shim);
	if (shimArea < B_OK) {
		sLastHostIpcStatus = shimArea;
		return shimArea;
	}

	mailboxArea = map_volatile_physical_memory("terra_sst_start_ipc_mbox",
		TERRA_SST_LPE_HOST_BASE + TERRA_SST_MBOX_OFFSET,
		TERRA_SST_MBOX_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &mailbox);
	if (mailboxArea < B_OK) {
		delete_area(shimArea);
		sLastHostIpcStatus = mailboxArea;
		return mailboxArea;
	}

	sLastHostIpcIpcxBefore =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);
	if ((sLastHostIpcIpcxBefore & TERRA_SST_IPC_BUSY) != 0) {
		status = B_BUSY;
		goto out;
	}

	/*
	    Routed playback can generate periodic DSP-to-host IPCs as soon as the
	    stream starts. Until this driver installs a real interrupt handler,
	    keep the busy interrupt masked and poll/ack manually. This avoids an
	    interrupt storm while still letting us observe firmware events.
	*/
	imrxBeforeStart = *sst_mmio64(shim, TERRA_SST_SHIM_IMRX);
	*sst_mmio64(shim, TERRA_SST_SHIM_IMRX)
		= imrxBeforeStart | TERRA_SST_ISRX_BUSY_INTERRUPT;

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
	mask_sst_busy_interrupt(shim);
	*sst_mmio64(shim, TERRA_SST_SHIM_IPCX) = header;
	sLastHostIpcIpcxPosted =
		*sst_mmio64(shim, TERRA_SST_SHIM_IPCX);

	/*
	    Linux posts START_STREAM_MRFLD synchronously and does not request a
	    command response. Poll briefly anyway so we can observe immediate
	    asynchronous firmware events such as period elapsed or underrun.
	*/
	for (uint32 poll = 0; poll < 100; poll++) {
		snooze(10000);
		sLastHostIpcIpcd =
			*sst_mmio64(shim, TERRA_SST_SHIM_IPCD);
		sLastHostIpcIsrx =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRX);
		sLastHostIpcIsrd =
			*sst_mmio64(shim, TERRA_SST_SHIM_ISRD);
		sLastHostIpcPolls = poll + 1;

		if ((sLastHostIpcIpcd & TERRA_SST_IPC_BUSY) == 0)
			continue;

		if ((sLastHostIpcIpcd & TERRA_SST_IPC_LARGE) != 0) {
			volatile const uint32* receiveMailbox;

			receiveMailbox = mailbox
				+ (TERRA_SST_MBOX_RECV_OFFSET / sizeof(uint32));
			for (uint32 i = 0; i < 8; i++)
				sLastHostIpcMboxWords[i] = receiveMailbox[i];

			sLastHostIpcMboxStatus = B_OK;
		}

		ack_sst_dsp_to_host_ipc(shim, sLastHostIpcIpcd,
			*sst_mmio64(shim, TERRA_SST_SHIM_IMRX)
				| TERRA_SST_ISRX_BUSY_INTERRUPT,
			&sLastHostIpcAckIsrx, &sLastHostIpcAckIpcd,
			&sLastHostIpcAckImrx, &sLastHostIpcPostAckIsrx,
			&sLastHostIpcPostAckIpcd);

		*sst_mmio64(shim, TERRA_SST_SHIM_IMRX)
			= sLastHostIpcAckImrx | TERRA_SST_ISRX_BUSY_INTERRUPT;
	}

out:
	delete_area(mailboxArea);
	delete_area(shimArea);

	sLastHostIpcStatus = status;
	return status;
}


static status_t
copy_sst_firmware_image(const uint8* firmware, size_t firmwareSize,
	uint32 copyFlags, uint32 selectedBlock, uint32 byteLimit,
	uint32 byteOffset)
{
	uint32 fileSize;
	uint32 moduleCount;
	size_t cursor;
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

	/*
	    Header-only operations: commands that should only be sent after
	    the firmware is already loaded and running.
	*/
	headerOnly = (copyFlags & (TERRA_SST_COPY_FLAG_CONFIGURE_SSP
		| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK
		| TERRA_SST_COPY_FLAG_ALLOC_STREAM
		| TERRA_SST_COPY_FLAG_START_STREAM)) != 0;

	if (headerOnly) {
		/*
		    These operations intentionally do not parse or copy firmware.
		    They may only run after a previous request has successfully
		    started the DSP and acknowledged init IPC.
		*/
		if (firmwareSize != 0 || selectedBlock != 0xffffffff
				|| byteLimit != 0xffffffff || byteOffset != 0) {
			return B_BAD_VALUE;
		}

		if (sSstRuntimeState < TERRA_SST_STATE_FIRMWARE_RUNNING)
			return B_NOT_ALLOWED;

		sLastFirmwareCopyFlags = copyFlags;
		sLastFirmwareSelectedBlock = selectedBlock;
		sLastFirmwareCopyStatus = B_OK;

		if ((copyFlags & TERRA_SST_COPY_FLAG_CONFIGURE_SSP) != 0) {
			status = post_sst_configure_ssp_ipc();
			if (status == B_OK)
				sSstRuntimeState = TERRA_SST_STATE_SSP_CONFIGURED;
			return status;
		}

		if ((copyFlags & TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK) != 0)
			return post_sst_playback_route_ipcs();

		if ((copyFlags & TERRA_SST_COPY_FLAG_ALLOC_STREAM) != 0)
			return post_sst_alloc_stream_ipc();

		if ((copyFlags & TERRA_SST_COPY_FLAG_START_STREAM) != 0)
			return post_sst_start_stream_ipc();

		return B_OK;
	}

	if (firmware == NULL)
		return B_BAD_VALUE;

	dryRun = (copyFlags & TERRA_SST_COPY_FLAG_DRY_RUN) != 0;
	linuxLoad = (copyFlags & TERRA_SST_COPY_FLAG_LINUX_LOAD) != 0;
	sessionCopy = (copyFlags & TERRA_SST_COPY_FLAG_SESSION_COPY) != 0;
	safeImage = (copyFlags & TERRA_SST_COPY_FLAG_SAFE_IMAGE) != 0;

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

	if (safeImage
			&& (byteLimit != 0xffffffff
				|| byteOffset != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_ALL)
					!= TERRA_SST_COPY_FLAG_ALL
				|| (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) == 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_SESSION_COPY) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_DRY_RUN) != 0
				|| (copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) != 0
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
	    Broad hardware-copy modes are not safe on Terra yet. Selected block 15
	    and selected DRAM blocks gave useful evidence, but broad copy-only
	    Linux-load still reaches KDL before the DSP is even started. Keep the
	    broad parser and map-only paths available, but require a selected block
	    for any operation that writes SST memory.
	*/
	if (!dryRun
			&& (copyFlags & TERRA_SST_COPY_FLAG_MAP_ONLY) == 0
			&& !safeImage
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

	if (firmwareSize != TERRASOUND_EXPECTED_FW_SIZE)
		return B_BAD_VALUE;

	if (firmwareSize < sizeof(terra_sst_fw_header))
		return B_BAD_VALUE;

	if (memcmp(firmware, TERRA_SST_FW_SIGNATURE, 4) != 0)
		return B_BAD_VALUE;

	status = read_firmware_uint32_le(firmware, firmwareSize, 4,
		&fileSize);
	if (status != B_OK)
		return status;

	status = read_firmware_uint32_le(firmware, firmwareSize, 8,
		&moduleCount);
	if (status != B_OK)
		return status;

	if (firmwareSize != static_cast<size_t>(fileSize)
			+ sizeof(terra_sst_fw_header)) {
		return B_BAD_VALUE;
	}

	/*
	    The Linux reference path maps firmware memory during ACPI probe, but
	    that is only safe after the OS has attached to the 808622A8 LPE device.
	    This diagnostic driver still publishes from the codec side and uses
	    explicit legacy writes for bring-up. Keep linux-load on the proven
	    per-block mapping path until LPEA is a real Haiku-owned driver node.
	*/

	if (!dryRun && (copyFlags & TERRA_SST_COPY_FLAG_RESET_FIRST) != 0) {
		status = reset_sst_dsp_for_firmware_copy();
		if (status != B_OK)
			return status;

		sSstRuntimeState = TERRA_SST_STATE_RESET;
	}

	cursor = sizeof(terra_sst_fw_header);
	for (uint32 moduleIndex = 0; moduleIndex < moduleCount;
			moduleIndex++) {
		uint32 moduleSize;
		uint32 moduleBlocks;
		size_t modulePayloadStart;
		size_t moduleEnd;
		size_t blockCursor;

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

		status = read_firmware_uint32_le(firmware, firmwareSize,
			cursor + 8, &moduleBlocks);
		if (status != B_OK)
			return status;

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

			status = read_firmware_uint32_le(firmware, firmwareSize,
				blockCursor + 4, &blockSize);
			if (status != B_OK)
				return status;

			status = read_firmware_uint32_le(firmware, firmwareSize,
				blockCursor + 8, &blockRamOffset);
			if (status != B_OK)
				return status;

			if (blockSize > moduleEnd
					|| payloadStart > moduleEnd - blockSize) {
				return B_BAD_VALUE;
			}
			payloadEnd = payloadStart + blockSize;

			if (safeImage && selectedBlock != 0xffffffff
					&& blockIndex > selectedBlock) {
				blockCursor = payloadEnd;
				continue;
			}

			if (!safeImage && selectedBlock != 0xffffffff
					&& blockIndex != selectedBlock) {
				blockCursor = payloadEnd;
				continue;
			}

			if (!dryRun && !should_copy_firmware_block(blockType, copyFlags)) {
				blockCursor = payloadEnd;
				continue;
			}

			sLastFirmwareModuleIndex = moduleIndex;
			sLastFirmwareBlockIndex = blockIndex;
			sLastFirmwareBlockType = blockType;
			sLastFirmwareBlockOffset = blockRamOffset;
			sLastFirmwareBlockSize = blockSize;

			uint32 copiedBlockOffset = blockRamOffset;
			uint32 copiedBlockSize = blockSize;
			bool zeroFill = false;
			uint32 zeroFillWriteSize = copiedBlockSize;
			if (!dryRun && !linuxLoad) {
				uint32 windowOffset;
				size_t windowSourceOffset;

				status = get_firmware_copy_window(blockSize, byteLimit,
					byteOffset, &windowOffset, &copiedBlockSize);
				if (status != B_OK)
					return status;

				copiedBlockOffset += windowOffset;
				if (copiedBlockOffset < windowOffset)
					return B_BAD_VALUE;

				windowSourceOffset = payloadStart
					+ static_cast<size_t>(windowOffset);
				if (windowSourceOffset < payloadStart)
					return B_BAD_VALUE;

				status = get_firmware_zero_fill_write_size(firmware,
					firmwareSize, windowSourceOffset, blockType,
					copiedBlockOffset, copiedBlockSize, false,
					selectedBlock != 0xffffffff && !safeImage, &zeroFill,
					&zeroFillWriteSize);
				if (status != B_OK)
					return status;
			} else if (!dryRun && linuxLoad) {
				copiedBlockSize &= ~TERRA_SST_MMIO_WORD_MASK;
			}

			if (!dryRun) {
				status = copy_firmware_block(firmware, firmwareSize,
					payloadStart, blockType, blockRamOffset, blockSize,
					copyFlags, byteLimit, byteOffset,
					selectedBlock != 0xffffffff && !safeImage);
				if (status != B_OK)
					return status;
			}

			if (zeroFill) {
				sLastFirmwareCopyProgressTarget = zeroFillWriteSize;
				sLastFirmwareCopyProgress = zeroFillWriteSize;
				copiedBlockSize = zeroFillWriteSize;
			}

			switch (blockType) {
				case TERRA_SST_RAM_IRAM:
					iramBytes += copiedBlockSize;
					if (copiedBlockOffset + copiedBlockSize > iramEnd)
						iramEnd = copiedBlockOffset + copiedBlockSize;
					break;
				case TERRA_SST_RAM_DRAM:
					dramBytes += copiedBlockSize;
					if (copiedBlockOffset + copiedBlockSize > dramEnd)
						dramEnd = copiedBlockOffset + copiedBlockSize;
					break;
				case TERRA_SST_RAM_DDR:
					ddrBytes += copiedBlockSize;
					if (copiedBlockOffset + copiedBlockSize > ddrEnd)
						ddrEnd = copiedBlockOffset + copiedBlockSize;
					break;
				default:
					break;
			}

			blockCursor = payloadEnd;
		}

		if (blockCursor != moduleEnd)
			return B_BAD_VALUE;

		cursor = moduleEnd;
	}

	if (cursor != firmwareSize)
		return B_BAD_VALUE;

	if ((copyFlags & TERRA_SST_COPY_FLAG_START_AFTER) != 0) {
		status = write_sst_dccm_config();
		if (status != B_OK)
			return status;

		status = start_sst_dsp_after_firmware_copy();
		if (status != B_OK)
			return status;

		if (sLastIpcAckStatus == B_OK)
			sSstRuntimeState = TERRA_SST_STATE_FIRMWARE_RUNNING;
	}

	if ((copyFlags & TERRA_SST_COPY_FLAG_IPC_VERSION) != 0)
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

	dprintf(DRIVER_NAME ": copied SST firmware blocks: iram=%" B_PRIu64
		" dram=%" B_PRIu64 " ddr=%" B_PRIu64 "\n",
		iramBytes, dramBytes, ddrBytes);

	return B_OK;
}


static status_t TERRA_MAYBE_UNUSED
append_lpe_mmio_snapshot(char* buffer, size_t bufferSize)
{
	size_t offset;
	int written;
	status_t status;

	if (buffer == NULL || bufferSize == 0)
		return B_BAD_VALUE;

	offset = strlen(buffer);
	if (offset >= bufferSize)
		return B_BUFFER_OVERFLOW;

	written = snprintf(buffer + offset, bufferSize - offset,
		"lpe_acpi_path: \\\\_SB.PCI0.LPEA\n"
		"lpe_sta: 0x0000000f\n"
		"lpe_base: base=0x%08x length=0x%08x\n"
		"lpe_ddr_resource: base=0x%08x length=0x%08x\n"
		"lpe_irqs: 24,25,26,27,28,29\n"
		"lpe_offsets: dma0=0x%05x dma1=0x%05x ssp2=0x%05x "
		"iram=0x%05x dram=0x%05x shim=0x%05x mbox=0x%05x\n",
		TERRASOUND_LPE_MMIO_BASE, TERRASOUND_LPE_MMIO_LENGTH,
		TERRASOUND_LPE_SRAM_BASE, TERRASOUND_LPE_SRAM_LENGTH,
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
		TERRASOUND_LPE_MMIO_BASE + TERRASOUND_LPE_SHIM_OFFSET,
		B_PAGE_SIZE);
	if (status != B_OK)
		return status;

	status = append_register_block(buffer, bufferSize, "lpe_ssp2_snapshot",
		TERRASOUND_LPE_MMIO_BASE + TERRASOUND_LPE_SSP2_OFFSET,
		B_PAGE_SIZE);
	if (status != B_OK)
		return status;

	return append_register_block(buffer, bufferSize, "lpe_mbox_snapshot",
		TERRASOUND_LPE_MMIO_BASE + TERRASOUND_LPE_MBOX_OFFSET,
		B_PAGE_SIZE);
}


/* ------------------------------------------------------------------------- */
/* Device module                                                             */
/* ------------------------------------------------------------------------- */

static status_t
terra_sound_init_device(void* cookie, void** _device)
{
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

	if (device == NULL)
		return B_BAD_VALUE;

	status = rt5650_confirm(device);
	if (status != B_OK) {
		dprintf(DRIVER_NAME ": RT5650 confirmation failed: %" B_PRId32 "\n",
			status);
		return status;
	}

	device->openCount++;
	*_cookie = device;
	return B_OK;
}


static status_t
terra_sound_close(void* cookie)
{
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);

	if (device != NULL && device->openCount > 0)
		device->openCount--;

	return B_OK;
}


static status_t
terra_sound_free(void* cookie)
{
	(void)cookie;
	return B_OK;
}


static status_t
terra_sound_read(void* cookie, off_t position, void* buffer, size_t* _numBytes)
{
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);
	char report[768];
	size_t reportLength;
	size_t available;
	status_t status;

	if (_numBytes == NULL)
		return B_BAD_VALUE;

	memset(report, 0, sizeof(report));
	status = build_report(device, report, sizeof(report));
	if (status != B_OK)
		return status;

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

	status = user_memcpy(buffer, report + position, *_numBytes);
	if (status != B_OK) {
		*_numBytes = 0;
		return B_BAD_ADDRESS;
	}

	return B_OK;
}


static status_t
terra_sound_write(void* cookie, off_t position, const void* buffer,
	size_t* _numBytes)
{
	(void)cookie;
	(void)position;
	(void)buffer;
	*_numBytes = 0;
	return B_READ_ONLY_DEVICE;
}


static status_t
terra_sound_control(void* cookie, uint32 op, void* arg, size_t length)
{
	(void)cookie;
	(void)op;
	(void)arg;
	(void)length;
	/*
	    This will become the multi_audio control entry once the Intel SST/LPE
	    PCM transport exists. Returning B_DEV_INVALID_IOCTL is intentional for
	    now: a half-present audio node is safer than pretending buffer exchange
	    is supported before DMA and SSP2 clocks are implemented.
	*/
	return B_DEV_INVALID_IOCTL;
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
legacy_read(void* cookie, off_t position, void* buffer, size_t* _numBytes)
{
	(void)cookie;
	char report[8192];
	size_t reportLength;
	size_t available;
	status_t status;

	if (_numBytes == NULL)
		return B_BAD_VALUE;

	memset(report, 0, sizeof(report));
	snprintf(report, sizeof(report),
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
		"firmware_copy_totals: iram=%" B_PRIu64 " dram=%" B_PRIu64
		" ddr=%" B_PRIu64 "\n"
		"firmware_copy_extents: iram_end=0x%08" B_PRIx32
		" dram_end=0x%08" B_PRIx32 " ddr_end=0x%08" B_PRIx32 "\n"
		"firmware_zero_fill: bytes=%" B_PRIu64 " written=%" B_PRIu64
		" skipped=%" B_PRIu64 " last_type=%" B_PRIu32
		" last_offset=0x%08" B_PRIx32
		" last_size=%" B_PRIu32 " last_file_offset=%" B_PRIu64 "\n"
		"pcm_transport: pending Intel SST/LPE support\n",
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
		sLastFirmwareIramBytes, sLastFirmwareDramBytes,
		sLastFirmwareDdrBytes,
		sLastFirmwareIramEnd, sLastFirmwareDramEnd,
		sLastFirmwareDdrEnd,
		sLastFirmwareZeroFillBytes, sLastFirmwareZeroFillWrittenBytes,
		sLastFirmwareZeroFillSkippedBytes,
		sLastFirmwareZeroFillLastType, sLastFirmwareZeroFillLastOffset,
		sLastFirmwareZeroFillLastSize, sLastFirmwareZeroFillLastFileOffset);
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

	status = user_memcpy(buffer, report + position, *_numBytes);
	if (status != B_OK) {
		*_numBytes = 0;
		return B_BAD_ADDRESS;
	}

	return B_OK;
}


static status_t
legacy_write(void* cookie, off_t position, const void* buffer,
	size_t* _numBytes)
{
	(void)cookie;
	status_t status;
	terra_sst_copy_request request;
	const uint8* firmware;
	uint8* kernelFirmware;
	size_t firmwareSize;
	uint32 copyFlags;
	addr_t bufferAddress;
	addr_t firmwareAddress;

	if (_numBytes == NULL)
		return B_BAD_VALUE;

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
	status = user_memcpy(&request, buffer, sizeof(request));
	if (status != B_OK) {
		sLastFirmwareCopyStatus = status;
		*_numBytes = 0;
		return status;
	}

	if (request.magic != TERRA_SST_COPY_MAGIC)
		return B_BAD_VALUE;

	copyFlags = request.flags;
	firmwareSize = request.firmwareSize;

	/*
	    Handle header-only commands before any firmware allocation.
	*/
	if ((copyFlags & (TERRA_SST_COPY_FLAG_CONFIGURE_SSP
			| TERRA_SST_COPY_FLAG_ROUTE_PLAYBACK
			| TERRA_SST_COPY_FLAG_ALLOC_STREAM
			| TERRA_SST_COPY_FLAG_START_STREAM)) != 0) {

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
	firmwareAddress = bufferAddress + sizeof(terra_sst_copy_request);
	if (firmwareAddress < bufferAddress)
		return B_BAD_VALUE;

	firmware = reinterpret_cast<const uint8*>(firmwareAddress);
	kernelFirmware = static_cast<uint8*>(malloc(firmwareSize));
	if (kernelFirmware == NULL) {
		sLastFirmwareCopyStatus = B_NO_MEMORY;
		*_numBytes = 0;
		return B_NO_MEMORY;
	}

	status = user_memcpy(kernelFirmware, firmware, firmwareSize);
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
	return B_OK;
}


extern "C" void
uninit_driver(void)
{
	unmap_sst_firmware_memory();
	free_cached_firmware();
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

	if (sDeviceManager->get_attr_string(parent, B_DEVICE_BUS, &bus, false)
			!= B_OK) {
		return -1.0f;
	}

	if (strcmp(bus, "i2c") != 0)
		return 0.0f;

	if (sDeviceManager->get_attr_string(parent, ACPI_DEVICE_HID_ITEM, &hid,
			false) != B_OK) {
		return 0.0f;
	}

	if (strcmp(hid, TERRASOUND_CODEC_HID) != 0)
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

	attrs[0] = make_string_device_attr(B_DEVICE_PRETTY_NAME,
		"Terra RT5650 sound");
	attrs[1] = make_string_device_attr("terra_sound/codec", "RT5650");
	attrs[2] = make_string_device_attr("terra_sound/linux_card", "chtrt5650");
	memset(&attrs[3], 0, sizeof(attrs[3]));

	return sDeviceManager->register_node(node, DRIVER_MODULE_NAME, attrs,
		NULL, NULL);
}


static status_t
terra_sound_init_driver(device_node* node, void** _cookie)
{
	terra_sound_device* device;
	device_node* parent;
	status_t status;

	device = static_cast<terra_sound_device*>(calloc(1, sizeof(*device)));
	if (device == NULL)
		return B_NO_MEMORY;

	device->node = node;
	device->i2cAddress = TERRASOUND_CODEC_ADDR;

	parent = sDeviceManager->get_parent_node(node);
	if (parent == NULL) {
		free(device);
		return B_DEVICE_NOT_FOUND;
	}

	if (sDeviceManager->get_attr_uint16(parent, I2C_DEVICE_SLAVE_ADDR_ITEM,
			&device->i2cAddress, false) != B_OK) {
		device->i2cAddress = TERRASOUND_CODEC_ADDR;
	}

	status = sDeviceManager->get_driver(parent,
		reinterpret_cast<driver_module_info**>(&device->i2c), &device->i2cCookie);
	sDeviceManager->put_node(parent);

	if (status != B_OK) {
		free(device);
		return status;
	}

	status = rt5650_confirm(device);
	if (status != B_OK) {
		dprintf(DRIVER_NAME ": codec ID check failed during attach: %"
			B_PRId32 "\n", status);
		free(device);
		return status;
	}

	dprintf(DRIVER_NAME ": attached RT5650 at I2C address 0x%02"
		B_PRIx16 "\n", device->i2cAddress);

	*_cookie = device;
	return B_OK;
}


static void
terra_sound_uninit_driver(void* cookie)
{
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);
	free(device);
}


static status_t
terra_sound_register_child_devices(void* cookie)
{
	terra_sound_device* device = static_cast<terra_sound_device*>(cookie);
	int32 id;
	char path[B_DEV_NAME_LENGTH];

	if (device == NULL)
		return B_BAD_VALUE;

	id = sDeviceManager->create_id("terra_sound/device_id");
	if (id < 0)
		return id;

	snprintf(path, sizeof(path), DEVICE_PATH_FORMAT, static_cast<uint32>(id));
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
	{}
};


module_info* modules[] = {
	reinterpret_cast<module_info*>(&sTerraSoundDeviceModule),
	reinterpret_cast<module_info*>(&sTerraSoundDriverModule),
	NULL
};

/* end of TerraSound.cpp */









