/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSstLpe.cpp

    Purpose:

        Attach the Terra sound driver to the Intel Atom SST/LPE ACPI device
        and establish ownership of the resources published by firmware.

    Responsibilities:

        - match ACPI HID 808622A8
        - collect and validate the three Terra LPE memory resources
        - map SSP2, IRAM, DRAM, SHIM, mailbox, and DDR for the owner lifetime
        - retain a read-only mapping of Terra's firmware-owned codec clock
        - retain read-only mappings of Terra's firmware-owned audio GPIO pads
        - sample the live audio-pad receiver states for activity evidence
        - retain a synchronized, read-only resource and mapping snapshot

    This file intentionally does NOT contain:

        - ACPI power-resource transitions
        - firmware-memory reads or writes
        - DSP reset, firmware parsing, or IPC handling
        - PMC clock writes or power transitions
        - GPIO pad writes or pin ownership changes
        - RT5650 codec control
*/


#include <ACPI.h>
#include <KernelExport.h>
#include <device_manager.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "acpi.h"
}

#include "TerraSstLpe.h"
#include "TerraSstRegisters.h"


/* ------------------------------------------------------------------------- */
/* Driver identity and Terra resource constraints                            */
/* ------------------------------------------------------------------------- */

#define DRIVER_NAME "terra_sound"
#define TERRA_SST_LPE_ACPI_HID "808622A8"

#define LPE_TRACE(...) \
	dprintf(DRIVER_NAME ": LPE owner: " __VA_ARGS__)

/*
    Terra's coreboot ACPI tables publish these resources in this order:

        0: 2 MiB LPE register aperture
        1: 4 KiB power/configuration aperture
        2: 2 MiB reserved firmware memory

    Linux's Atom SST ACPI probe obtains the same two platform memory-resource
    groups before deriving IRAM, DRAM, SHIM, and mailbox addresses. Keeping
    the firmware order here avoids the unsafe guessed physical mappings used
    by the earlier diagnostic-only path.
*/

#define TERRA_SST_LPE_MEMORY_RESOURCE_COUNT 3
#define TERRA_SST_LPE_REGISTER_MINIMUM_SIZE 0x00145000U
#define TERRA_SST_LPE_CONFIG_MINIMUM_SIZE 0x00001000U
#define TERRA_SST_LPE_FIRMWARE_MINIMUM_SIZE 0x00080100U
#define TERRA_SST_LPE_GPIO_ACTIVITY_SAMPLES 1024U
#define TERRA_SST_LPE_TXD_FRAME_SAMPLES 8192U
#define TERRA_SST_LPE_TXD_MAX_FRAME_SAMPLES 512U
#define TERRA_SST_LPE_TDM_SLOT_COUNT 4U
#define TERRA_SST_LPE_FRAME_TIMING_MAX_SAMPLES 262144U
#define TERRA_SST_LPE_FRAME_TIMING_TARGET_EDGES 512U


/* ------------------------------------------------------------------------- */
/* Private state                                                             */
/* ------------------------------------------------------------------------- */

struct terra_sst_lpe_cookie {
	device_node* node;
	acpi_device_module_info* acpi;
	acpi_device device;
	area_id mclkGpioArea;
	area_id gpioArea;
	area_id pmcArea;
	area_id ssp2Area;
	area_id iramArea;
	area_id dramArea;
	area_id shimArea;
	area_id mailboxArea;
	area_id ddrArea;
	volatile uint8* mclkGpio;
	volatile uint8* gpio;
	volatile uint8* pmc;
	volatile uint8* ssp2;
	volatile uint8* iram;
	volatile uint8* dram;
	volatile uint8* shim;
	volatile uint8* mailbox;
	volatile uint8* ddr;
};


struct terra_sst_lpe_resource_scan {
	phys_addr_t memoryBase[TERRA_SST_LPE_MEMORY_RESOURCE_COUNT];
	phys_size_t memorySize[TERRA_SST_LPE_MEMORY_RESOURCE_COUNT];
	uint32 memoryCount;
	uint32 irqCount;
	uint32 irqs[TERRA_SST_LPE_MAX_IRQS];
	bool memoryOverflow;
	bool irqOverflow;
};


struct terra_sst_lpe_gpio_activity {
	uint32 sampleCount;
	uint32 clockStates;
	uint32 clockTransitions;
	uint32 frameSyncStates;
	uint32 frameSyncTransitions;
	uint32 transmitStates;
	uint32 transmitTransitions;
	uint32 receiveStates;
	uint32 receiveTransitions;
	uint32 mclkStates;
	uint32 mclkTransitions;
};


struct terra_sst_lpe_txd_frame_activity {
	uint32 sampleCount;
	uint32 frameCount;
	uint32 overflowFrameCount;
	uint32 minimumFrameSamples;
	uint32 maximumFrameSamples;
	uint32 slotSamples[TERRA_SST_LPE_TDM_SLOT_COUNT];
	uint32 slotHighSamples[TERRA_SST_LPE_TDM_SLOT_COUNT];
	uint32 slotStates[TERRA_SST_LPE_TDM_SLOT_COUNT];
	uint32 slotTransitions[TERRA_SST_LPE_TDM_SLOT_COUNT];
};


struct terra_sst_lpe_frame_timing {
	uint32 sampleCount;
	uint32 risingEdges;
	uint32 nominalPeriods;
	uint32 doublePeriods;
	bigtime_t elapsedUs;
	bigtime_t edgeElapsedUs;
	bigtime_t minimumPeriodUs;
	bigtime_t maximumPeriodUs;
};


/*
    The LPE driver attaches once on Terra. A seqlock protects reports from
    observing half-written 64-bit resource fields if device-manager activity
    overlaps a diagnostic read on another CPU.

    LPEA is an ACPI motherboard device and cannot be hot-removed. The child
    node also uses B_KEEP_DRIVER_LOADED, so pointers published by an attached
    snapshot remain valid until system shutdown. The snapshot is marked
    detached before its areas are released during that shutdown path.
*/

static seqlock sResourceLock = B_SEQLOCK_INITIALIZER;
static terra_sst_lpe_resource_snapshot sResourceSnapshot = {
	false,
	B_NO_INIT,
	B_NO_INIT,
	B_NO_INIT,
	B_NO_INIT,
	0,
	0,
	0,
	0,
	0,
	0,
	NULL,
	0,
	NULL,
	0,
	NULL,
	0,
	NULL,
	0,
	NULL,
	0,
	NULL,
	0,
	B_NO_INIT,
	0,
	NULL,
	0,
	B_NO_INIT,
	0,
	NULL,
	0,
	B_NO_INIT,
	0,
	NULL,
	0,
	0,
	{0}
};


/* ------------------------------------------------------------------------- */
/* Synchronized snapshot access                                              */
/* ------------------------------------------------------------------------- */

static void
set_resource_snapshot(const terra_sst_lpe_resource_snapshot& snapshot)
{
	/*
	    Haiku spinlocks, including the writer lock inside a seqlock, must be
	    acquired with interrupts disabled. Device-manager init runs with
	    interrupts enabled, so omitting this pair enters KDL in debug kernels.
	*/
	cpu_status interruptState = disable_interrupts();
	acquire_write_seqlock(&sResourceLock);
	sResourceSnapshot = snapshot;
	release_write_seqlock(&sResourceLock);
	restore_interrupts(interruptState);
}


static status_t
owner_get_resource_snapshot(
	terra_sst_lpe_resource_snapshot* snapshot)
{
	uint32 sequence;

	if (snapshot == NULL)
		return B_BAD_VALUE;

	do {
		sequence = acquire_read_seqlock(&sResourceLock);
		*snapshot = sResourceSnapshot;
	} while (!release_read_seqlock(&sResourceLock, sequence));

	return B_OK;
}


static void
record_attach_failure(status_t attachStatus, status_t powerStatus,
	status_t resourceStatus, status_t mappingStatus)
{
	terra_sst_lpe_resource_snapshot snapshot;

	/* A duplicate probe failure must not erase a live owner's resources. */
	owner_get_resource_snapshot(&snapshot);
	if (snapshot.attached)
		return;

	memset(&snapshot, 0, sizeof(snapshot));
	snapshot.attachStatus = attachStatus;
	snapshot.powerStatus = powerStatus;
	snapshot.resourceStatus = resourceStatus;
	snapshot.mappingStatus = mappingStatus;
	set_resource_snapshot(snapshot);
}


/* ------------------------------------------------------------------------- */
/* ACPI resource parsing                                                     */
/* ------------------------------------------------------------------------- */

static void
append_irq(terra_sst_lpe_resource_scan* scan, uint32 irq)
{
	if (scan->irqCount < TERRA_SST_LPE_MAX_IRQS)
		scan->irqs[scan->irqCount] = irq;
	else
		scan->irqOverflow = true;

	scan->irqCount++;
}


static acpi_status
scan_resource(acpi_resource* resource, void* context)
{
	terra_sst_lpe_resource_scan* scan
		= static_cast<terra_sst_lpe_resource_scan*>(context);
	uint32 index;

	/* The ACPI walker owns both arguments; ignore a malformed callback. */
	if (scan == NULL || resource == NULL)
		return B_OK;

	switch (resource->type) {
		case ACPI_RESOURCE_TYPE_FIXED_MEMORY32:
			index = scan->memoryCount;
			if (index < TERRA_SST_LPE_MEMORY_RESOURCE_COUNT) {
				scan->memoryBase[index]
					= resource->data.fixed_memory32.address;
				scan->memorySize[index]
					= resource->data.fixed_memory32.address_length;
			} else {
				scan->memoryOverflow = true;
			}
			scan->memoryCount++;
			break;

		case ACPI_RESOURCE_TYPE_EXTENDED_IRQ:
			for (index = 0;
				index < resource->data.extended_irq.interrupt_count;
				index++) {
				append_irq(scan,
					resource->data.extended_irq.interrupts[index]);
			}
			break;

		default:
			break;
	}

	return B_OK;
}


static bool
range_is_valid(phys_addr_t base, phys_size_t size, phys_size_t minimumSize)
{
	phys_addr_t lastAddress;

	if (base == 0 || size < minimumSize)
		return false;

	/* phys_addr_t is unsigned. A wrapped final byte falls below the base. */
	lastAddress = base + size - 1;
	return lastAddress >= base;
}


static status_t
validate_resource_scan(const terra_sst_lpe_resource_scan& scan)
{
	if (scan.memoryOverflow
		|| scan.memoryCount != TERRA_SST_LPE_MEMORY_RESOURCE_COUNT) {
		return B_BAD_DATA;
	}

	/* Linux selects ACPI IRQ resource index 5 for the SST IPC interrupt. */
	if (scan.irqOverflow || scan.irqCount <= TERRA_SST_LPE_IPC_IRQ_INDEX)
		return B_BAD_DATA;

	if (!range_is_valid(scan.memoryBase[0], scan.memorySize[0],
			TERRA_SST_LPE_REGISTER_MINIMUM_SIZE)
		|| !range_is_valid(scan.memoryBase[1], scan.memorySize[1],
			TERRA_SST_LPE_CONFIG_MINIMUM_SIZE)
		|| !range_is_valid(scan.memoryBase[2], scan.memorySize[2],
			TERRA_SST_LPE_FIRMWARE_MINIMUM_SIZE)) {
		return B_BAD_DATA;
	}

	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Stable Linux-shaped SST mappings                                          */
/* ------------------------------------------------------------------------- */

#define TERRA_SST_KERNEL_BASE 0xffffff0000000000ULL


static area_id
map_owner_memory(const char* name, phys_addr_t physicalAddress, size_t size,
	uint32 protection, volatile uint8** address)
{
	void* mappedAddress;
	area_id area;

	if (address == NULL)
		return B_BAD_VALUE;
	*address = NULL;

	if (name == NULL || size == 0
			|| size - 1 > ~physicalAddress) {
		return B_BAD_VALUE;
	}

	mappedAddress = NULL;
	area = map_physical_memory(name, physicalAddress, size,
		B_ANY_KERNEL_BLOCK_ADDRESS | B_UNCACHED_MEMORY,
		protection, &mappedAddress);
	if (area < B_OK)
		return area;

	if (mappedAddress == NULL
			|| reinterpret_cast<addr_t>(mappedAddress)
				< TERRA_SST_KERNEL_BASE) {
		delete_area(area);
		return B_BAD_ADDRESS;
	}

	*address = static_cast<volatile uint8*>(mappedAddress);
	return area;
}


static void
release_owner_mappings(terra_sst_lpe_cookie* cookie)
{
	if (cookie == NULL)
		return;

	if (cookie->mclkGpioArea >= B_OK) {
		delete_area(cookie->mclkGpioArea);
		cookie->mclkGpioArea = B_ERROR;
		cookie->mclkGpio = NULL;
	}

	if (cookie->gpioArea >= B_OK) {
		delete_area(cookie->gpioArea);
		cookie->gpioArea = B_ERROR;
		cookie->gpio = NULL;
	}

	if (cookie->pmcArea >= B_OK) {
		delete_area(cookie->pmcArea);
		cookie->pmcArea = B_ERROR;
		cookie->pmc = NULL;
	}

	if (cookie->ddrArea >= B_OK) {
		delete_area(cookie->ddrArea);
		cookie->ddrArea = B_ERROR;
		cookie->ddr = NULL;
	}

	if (cookie->mailboxArea >= B_OK) {
		delete_area(cookie->mailboxArea);
		cookie->mailboxArea = B_ERROR;
		cookie->mailbox = NULL;
	}

	if (cookie->shimArea >= B_OK) {
		delete_area(cookie->shimArea);
		cookie->shimArea = B_ERROR;
		cookie->shim = NULL;
	}

	if (cookie->dramArea >= B_OK) {
		delete_area(cookie->dramArea);
		cookie->dramArea = B_ERROR;
		cookie->dram = NULL;
	}

	if (cookie->iramArea >= B_OK) {
		delete_area(cookie->iramArea);
		cookie->iramArea = B_ERROR;
		cookie->iram = NULL;
	}

	if (cookie->ssp2Area >= B_OK) {
		delete_area(cookie->ssp2Area);
		cookie->ssp2Area = B_ERROR;
		cookie->ssp2 = NULL;
	}
}


static status_t
map_owner_sst_memory(terra_sst_lpe_cookie* cookie,
	const terra_sst_lpe_resource_scan& scan)
{
	phys_addr_t ssp2Physical;
	phys_addr_t iramPhysical;
	phys_addr_t dramPhysical;
	phys_addr_t shimPhysical;
	phys_addr_t mailboxPhysical;
	area_id area;
	uint32 ddrSize;

	if (cookie == NULL)
		return B_BAD_VALUE;

	/*
	    Linux's Cherry Trail SST ACPI probe keeps the LPE resources mapped for
	    the driver lifetime. Firmware loading uses ctx->{iram,dram,ddr} +
	    ram_offset, and reset and IPC reuse ctx->{shim,mailbox}. Haiku also
	    retains one page containing SSP2 so read-only diagnostics do not
	    create and destroy VM areas while telnetd is reading a report.
	*/
	if (TERRA_SST_SSP2_OFFSET > scan.memorySize[0]
			|| TERRA_SST_SSP2_SIZE
				> scan.memorySize[0] - TERRA_SST_SSP2_OFFSET
			|| TERRA_SST_IRAM_OFFSET > scan.memorySize[0]
			|| TERRA_SST_IRAM_SIZE
				> scan.memorySize[0] - TERRA_SST_IRAM_OFFSET
			|| TERRA_SST_DRAM_OFFSET > scan.memorySize[0]
			|| TERRA_SST_DRAM_SIZE
				> scan.memorySize[0] - TERRA_SST_DRAM_OFFSET
			|| TERRA_SST_SHIM_OFFSET > scan.memorySize[0]
			|| TERRA_SST_SHIM_SIZE
				> scan.memorySize[0] - TERRA_SST_SHIM_OFFSET
			|| TERRA_SST_MBOX_OFFSET > scan.memorySize[0]
			|| TERRA_SST_MBOX_SIZE
				> scan.memorySize[0] - TERRA_SST_MBOX_OFFSET) {
		return B_BAD_DATA;
	}

	/* The size checks above ensure a nonempty region. Validate its last byte
	   before forming any physical subregion address. */
	const phys_addr_t maxAddress = static_cast<phys_addr_t>(-1);
	if (scan.memoryBase[0] > maxAddress - (scan.memorySize[0] - 1)) {
		return B_BAD_DATA;
	}

	ssp2Physical = scan.memoryBase[0] + TERRA_SST_SSP2_OFFSET;
	iramPhysical = scan.memoryBase[0] + TERRA_SST_IRAM_OFFSET;
	dramPhysical = scan.memoryBase[0] + TERRA_SST_DRAM_OFFSET;
	shimPhysical = scan.memoryBase[0] + TERRA_SST_SHIM_OFFSET;
	mailboxPhysical = scan.memoryBase[0] + TERRA_SST_MBOX_OFFSET;

	area = map_owner_memory("terra_sst_owner_ssp2", ssp2Physical,
		TERRA_SST_SSP2_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA,
		&cookie->ssp2);
	if (area < B_OK)
		return area;
	cookie->ssp2Area = area;

	area = map_owner_memory("terra_sst_owner_iram", iramPhysical,
		TERRA_SST_IRAM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA,
		&cookie->iram);
	if (area < B_OK) {
		release_owner_mappings(cookie);
		return area;
	}
	cookie->iramArea = area;

	area = map_owner_memory("terra_sst_owner_dram", dramPhysical,
		TERRA_SST_DRAM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA,
		&cookie->dram);
	if (area < B_OK) {
		release_owner_mappings(cookie);
		return area;
	}
	cookie->dramArea = area;

	area = map_owner_memory("terra_sst_owner_shim", shimPhysical,
		TERRA_SST_SHIM_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA,
		&cookie->shim);
	if (area < B_OK) {
		release_owner_mappings(cookie);
		return area;
	}
	cookie->shimArea = area;

	area = map_owner_memory("terra_sst_owner_mailbox", mailboxPhysical,
		TERRA_SST_MBOX_SIZE, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA,
		&cookie->mailbox);
	if (area < B_OK) {
		release_owner_mappings(cookie);
		return area;
	}
	cookie->mailboxArea = area;

	/*
	    ACPI FIXED_MEMORY32 publishes a 32-bit address length. Preserve that
	    ABI limit explicitly before converting the collected physical-size
	    field to Haiku's virtual mapping size.
	*/
	if (scan.memorySize[2] > UINT32_MAX) {
		release_owner_mappings(cookie);
		return B_BAD_DATA;
	}
	ddrSize = static_cast<uint32>(scan.memorySize[2]);

	area = map_owner_memory("terra_sst_owner_ddr", scan.memoryBase[2],
		ddrSize, B_KERNEL_READ_AREA | B_KERNEL_WRITE_AREA, &cookie->ddr);
	if (area < B_OK) {
		release_owner_mappings(cookie);
		return area;
	}
	cookie->ddrArea = area;

	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Device-manager attachment                                                 */
/* ------------------------------------------------------------------------- */

static float
terra_sst_lpe_supports_device(device_node* parent)
{
	device_manager_info* deviceManager = terra_sst_lpe_device_manager();
	const char* bus = NULL;
	const char* hid = NULL;
	uint32 deviceType;

	if (parent == NULL || deviceManager == NULL)
		return -1.0f;

	if (deviceManager->get_attr_string(parent, B_DEVICE_BUS, &bus, false)
			!= B_OK) {
		return -1.0f;
	}

	if (bus == NULL || strcmp(bus, "acpi") != 0)
		return 0.0f;

	if (deviceManager->get_attr_uint32(parent, ACPI_DEVICE_TYPE_ITEM,
			&deviceType, false) != B_OK
		|| deviceType != ACPI_TYPE_DEVICE) {
		return 0.0f;
	}

	if (deviceManager->get_attr_string(parent, ACPI_DEVICE_HID_ITEM, &hid,
			false) != B_OK) {
		return 0.0f;
	}

	if (hid == NULL || strcmp(hid, TERRA_SST_LPE_ACPI_HID) != 0)
		return 0.0f;

	return 0.8f;
}


static status_t
terra_sst_lpe_register_device(device_node* parent)
{
	device_manager_info* deviceManager = terra_sst_lpe_device_manager();
	device_attr attrs[3];

	if (parent == NULL || deviceManager == NULL)
		return B_BAD_VALUE;

	memset(attrs, 0, sizeof(attrs));
	attrs[0].name = B_DEVICE_PRETTY_NAME;
	attrs[0].type = B_STRING_TYPE;
	attrs[0].value.string = "Terra Intel SST/LPE ACPI owner";
	attrs[1].name = B_DEVICE_FLAGS;
	attrs[1].type = B_UINT32_TYPE;
	attrs[1].value.ui32 = B_KEEP_DRIVER_LOADED;

	return deviceManager->register_node(parent,
		TERRA_SST_LPE_DRIVER_MODULE_NAME, attrs, NULL, NULL);
}


static status_t
terra_sst_lpe_init_driver(device_node* node, void** _cookie)
{
	device_manager_info* deviceManager = terra_sst_lpe_device_manager();
	terra_sst_lpe_cookie* cookie;
	terra_sst_lpe_resource_scan scan;
	terra_sst_lpe_resource_snapshot snapshot;
	device_node* parent;
	status_t status;
	status_t gpioStatus;
	status_t mclkGpioStatus;
	status_t pmcStatus;
	status_t powerStatus;

	if (node == NULL || _cookie == NULL || deviceManager == NULL)
		return B_BAD_VALUE;

	*_cookie = NULL;
	LPE_TRACE("init start, build %s\n", TERRA_SST_LPE_BUILD_TAG);

	owner_get_resource_snapshot(&snapshot);
	if (snapshot.attached)
		return B_BUSY;

	cookie = static_cast<terra_sst_lpe_cookie*>(calloc(1, sizeof(*cookie)));
	if (cookie == NULL)
		return B_NO_MEMORY;

	cookie->node = node;
	cookie->mclkGpioArea = B_ERROR;
	cookie->gpioArea = B_ERROR;
	cookie->pmcArea = B_ERROR;
	cookie->ssp2Area = B_ERROR;
	cookie->iramArea = B_ERROR;
	cookie->dramArea = B_ERROR;
	cookie->shimArea = B_ERROR;
	cookie->mailboxArea = B_ERROR;
	cookie->ddrArea = B_ERROR;
	parent = deviceManager->get_parent_node(node);
	if (parent == NULL) {
		LPE_TRACE("ACPI parent lookup failed\n");
		record_attach_failure(B_DEVICE_NOT_FOUND, B_NO_INIT, B_NO_INIT,
			B_NO_INIT);
		free(cookie);
		return B_DEVICE_NOT_FOUND;
	}

	LPE_TRACE("acquiring ACPI device interface\n");
	status = deviceManager->get_driver(parent,
		reinterpret_cast<driver_module_info**>(&cookie->acpi),
		reinterpret_cast<void**>(&cookie->device));
	deviceManager->put_node(parent);
	if (status != B_OK) {
		LPE_TRACE("ACPI device interface failed: 0x%08" B_PRIx32 "\n",
			static_cast<uint32>(status));
		record_attach_failure(status, B_NO_INIT, B_NO_INIT, B_NO_INIT);
		free(cookie);
		return status;
	}

	/*
	    Terra exposes LPE power through LPEA._PR0 and the PLPE power
	    resource, not an LPEA._PS0 method. Haiku does not currently expose a
	    device-level ACPI power-resource transition helper. The owner therefore
	    leaves PLPE unchanged. Creating uncached address-space mappings does
	    not access the device; firmware and register reads or writes remain
	    explicit operations after attachment.
	*/
	powerStatus = B_NOT_SUPPORTED;

	memset(&scan, 0, sizeof(scan));
	LPE_TRACE("walking _CRS resources\n");
	status = cookie->acpi->walk_resources(cookie->device,
		const_cast<char*>("_CRS"), scan_resource, &scan);
	if (status == B_OK)
		status = validate_resource_scan(scan);
	if (status != B_OK) {
		LPE_TRACE("_CRS validation failed: status=0x%08" B_PRIx32
			" memory=%" B_PRIu32 " irq=%" B_PRIu32 "\n",
			static_cast<uint32>(status), scan.memoryCount, scan.irqCount);
		record_attach_failure(status, powerStatus, status, B_NO_INIT);
		free(cookie);
		return status;
	}

	status = map_owner_sst_memory(cookie, scan);
	if (status != B_OK) {
		LPE_TRACE("SST resource mapping failed: 0x%08" B_PRIx32 "\n",
			static_cast<uint32>(status));
		record_attach_failure(status, powerStatus, B_OK, status);
		free(cookie);
		return status;
	}

	/*
	    Coreboot owns PMC_PLT_CLK0 and leaves it running. Map the containing
	    page read-only so reports can verify that firmware contract without
	    changing the clock or creating short-lived VM areas.

	    This diagnostic mapping is not required to own the LPE. Preserve a
	    successful audio attachment if another kernel component prevents a
	    second read-only mapping of the PMC page.
	*/
	pmcStatus = map_owner_memory("terra_sst_owner_pmc",
		TERRA_BSW_PMC_HOST_BASE, TERRA_BSW_PMC_HOST_SIZE,
		B_KERNEL_READ_AREA, &cookie->pmc);
	if (pmcStatus >= B_OK)
		cookie->pmcArea = pmcStatus;
	else
		LPE_TRACE("read-only PMC mapping failed: 0x%08" B_PRIx32 "\n",
			static_cast<uint32>(pmcStatus));

	/*
	    Coreboot configures the physical SSP2 pins before starting Haiku.
	    Haiku has no Braswell pin-control driver that should alter these pads.
	    Keep a read-only mapping so the report can prove that the firmware
	    values survived without giving the sound driver GPIO ownership.

	    As with the PMC clock, this evidence mapping is nonessential to LPE
	    ownership. A mapping failure is reported but does not remove a valid
	    audio device.
	*/
	gpioStatus = map_owner_memory("terra_sst_owner_gpio_sw_audio",
		TERRA_BSW_GPIO_SW_AUDIO_HOST_BASE,
		TERRA_BSW_GPIO_SW_AUDIO_HOST_SIZE, B_KERNEL_READ_AREA,
		&cookie->gpio);
	if (gpioStatus >= B_OK)
		cookie->gpioArea = gpioStatus;
	else
		LPE_TRACE("read-only SSP2 GPIO mapping failed: 0x%08" B_PRIx32
			"\n", static_cast<uint32>(gpioStatus));

	mclkGpioStatus = map_owner_memory("terra_sst_owner_gpio_se_mclk",
		TERRA_BSW_GPIO_SE_MCLK_HOST_BASE,
		TERRA_BSW_GPIO_SE_MCLK_HOST_SIZE, B_KERNEL_READ_AREA,
		&cookie->mclkGpio);
	if (mclkGpioStatus >= B_OK)
		cookie->mclkGpioArea = mclkGpioStatus;
	else
		LPE_TRACE("read-only MCLK GPIO mapping failed: 0x%08" B_PRIx32
			"\n", static_cast<uint32>(mclkGpioStatus));

	memset(&snapshot, 0, sizeof(snapshot));
	snapshot.attachStatus = B_OK;
	snapshot.powerStatus = powerStatus;
	snapshot.resourceStatus = B_OK;
	snapshot.mappingStatus = B_OK;
	snapshot.lpeBase = scan.memoryBase[0];
	snapshot.lpeSize = scan.memorySize[0];
	snapshot.configBase = scan.memoryBase[1];
	snapshot.configSize = scan.memorySize[1];
	snapshot.firmwareBase = scan.memoryBase[2];
	snapshot.firmwareSize = scan.memorySize[2];
	snapshot.ssp2 = cookie->ssp2;
	snapshot.ssp2Size = TERRA_SST_SSP2_SIZE;
	snapshot.iram = cookie->iram;
	snapshot.iramSize = TERRA_SST_IRAM_SIZE;
	snapshot.dram = cookie->dram;
	snapshot.dramSize = TERRA_SST_DRAM_SIZE;
	snapshot.shim = cookie->shim;
	snapshot.shimSize = TERRA_SST_SHIM_SIZE;
	snapshot.mailbox = cookie->mailbox;
	snapshot.mailboxSize = TERRA_SST_MBOX_SIZE;
	snapshot.ddr = cookie->ddr;
	snapshot.ddrSize = static_cast<uint32>(scan.memorySize[2]);
	snapshot.pmcMappingStatus = pmcStatus >= B_OK ? B_OK : pmcStatus;
	snapshot.pmcBase = TERRA_BSW_PMC_HOST_BASE;
	snapshot.pmc = cookie->pmc;
	snapshot.pmcSize = pmcStatus >= B_OK ? TERRA_BSW_PMC_HOST_SIZE : 0;
	snapshot.gpioMappingStatus = gpioStatus >= B_OK ? B_OK : gpioStatus;
	snapshot.gpioBase = TERRA_BSW_GPIO_SW_AUDIO_HOST_BASE;
	snapshot.gpio = cookie->gpio;
	snapshot.gpioSize = gpioStatus >= B_OK
		? TERRA_BSW_GPIO_SW_AUDIO_HOST_SIZE : 0;
	snapshot.mclkGpioMappingStatus = mclkGpioStatus >= B_OK
		? B_OK : mclkGpioStatus;
	snapshot.mclkGpioBase = TERRA_BSW_GPIO_SE_MCLK_HOST_BASE;
	snapshot.mclkGpio = cookie->mclkGpio;
	snapshot.mclkGpioSize = mclkGpioStatus >= B_OK
		? TERRA_BSW_GPIO_SE_MCLK_HOST_SIZE : 0;
	snapshot.irqCount = scan.irqCount;
	memcpy(snapshot.irqs, scan.irqs, sizeof(snapshot.irqs));
	snapshot.attached = true;
	set_resource_snapshot(snapshot);

	LPE_TRACE("attached %s: LPE 0x%016" B_PRIxPHYSADDR
		"/0x%016" B_PRIxPHYSADDR ", config 0x%016" B_PRIxPHYSADDR
		"/0x%016" B_PRIxPHYSADDR ", firmware 0x%016" B_PRIxPHYSADDR
		"/0x%016" B_PRIxPHYSADDR ", IRQs %" B_PRIu32 "\n",
		TERRA_SST_LPE_ACPI_HID,
		snapshot.lpeBase, snapshot.lpeSize,
		snapshot.configBase, snapshot.configSize,
		snapshot.firmwareBase, snapshot.firmwareSize, snapshot.irqCount);

	*_cookie = cookie;
	return B_OK;
}


static void
terra_sst_lpe_uninit_driver(void* _cookie)
{
	terra_sst_lpe_cookie* cookie
		= static_cast<terra_sst_lpe_cookie*>(_cookie);
	terra_sst_lpe_resource_snapshot snapshot;

	if (owner_get_resource_snapshot(&snapshot) == B_OK) {
		snapshot.attached = false;
		snapshot.mappingStatus = B_NO_INIT;
		snapshot.ssp2 = NULL;
		snapshot.ssp2Size = 0;
		snapshot.iram = NULL;
		snapshot.iramSize = 0;
		snapshot.dram = NULL;
		snapshot.dramSize = 0;
		snapshot.shim = NULL;
		snapshot.shimSize = 0;
		snapshot.mailbox = NULL;
		snapshot.mailboxSize = 0;
		snapshot.ddr = NULL;
		snapshot.ddrSize = 0;
		snapshot.pmcMappingStatus = B_NO_INIT;
		snapshot.pmc = NULL;
		snapshot.pmcSize = 0;
		snapshot.gpioMappingStatus = B_NO_INIT;
		snapshot.gpio = NULL;
		snapshot.gpioSize = 0;
		snapshot.mclkGpioMappingStatus = B_NO_INIT;
		snapshot.mclkGpio = NULL;
		snapshot.mclkGpioSize = 0;
		set_resource_snapshot(snapshot);
	}

	/*
	    Do not force _PS3 here. The ACPI parent owns the power-resource
	    lifetime, and codec/controller work may still share that power domain.
	*/
	release_owner_mappings(cookie);
	free(cookie);
}


static status_t
terra_sst_lpe_register_child_devices(void* cookie)
{
	if (cookie == NULL)
		return B_BAD_VALUE;

	/*
	    This phase intentionally owns resources without publishing a PCM child.
	    The future SST transport module will become the fixed child only after
	    safe whole-resource mappings and interrupt handling are implemented.
	*/
	return B_OK;
}


driver_module_info gTerraSstLpeDriverModule = {
	{
		TERRA_SST_LPE_DRIVER_MODULE_NAME,
		0,
		NULL
	},

	terra_sst_lpe_supports_device,
	terra_sst_lpe_register_device,
	terra_sst_lpe_init_driver,
	terra_sst_lpe_uninit_driver,
	terra_sst_lpe_register_child_devices,
	NULL,
	NULL,
	NULL,
	NULL,
};


/* ------------------------------------------------------------------------- */
/* Diagnostic report                                                         */
/* ------------------------------------------------------------------------- */

static status_t
read_owner_register32(volatile uint8* base, size_t mappedSize,
	size_t registerOffset, uint32* value)
{
	addr_t baseAddress;
	addr_t registerAddress;

	if (value == NULL)
		return B_BAD_VALUE;
	*value = 0;

	if (base == NULL || registerOffset > mappedSize
			|| sizeof(*value) > mappedSize - registerOffset) {
		return B_BAD_ADDRESS;
	}

	baseAddress = reinterpret_cast<addr_t>(const_cast<uint8*>(base));
	if (baseAddress < TERRA_SST_KERNEL_BASE)
		return B_BAD_ADDRESS;

	registerAddress = baseAddress + registerOffset;
	if (registerAddress < baseAddress
			|| registerAddress % sizeof(*value) != 0) {
		return B_BAD_ADDRESS;
	}

	/* registerAddress was checked for word alignment and range above. */
	*value = *static_cast<volatile uint32*>(
		static_cast<volatile void*>(base + registerOffset)); // NOLINT(bugprone-casting-through-void)
	return B_OK;
}


/*
    Braswell keeps the pad receiver enabled for Terra's native audio pins, so
    PAD_CONF0 bit zero follows the physical pin. Sampling that bit is a
    read-only way to distinguish an enabled SSP register block from clocks and
    sample data that actually reach the package pins.

    The loop is deliberately bounded. At five uncached 32-bit reads per round
    it is short enough for a report, while 1,024 observations cover many
    48 kHz frame periods even on a slow MMIO path.

    RXD is the RT5650-to-SoC direction. Observing it alongside TXD distinguishes
    playback samples reaching the codec from data which the codec itself is
    returning. The sampler does not enable capture or change pad ownership.
*/
static status_t
sample_owner_audio_gpio(
	const terra_sst_lpe_resource_snapshot* snapshot,
	terra_sst_lpe_gpio_activity* activity)
{
	uint32 clock;
	uint32 frameSync;
	uint32 mclk;
	uint32 previousClock = 0;
	uint32 previousFrameSync = 0;
	uint32 previousMclk = 0;
	uint32 previousReceive = 0;
	uint32 previousTransmit = 0;
	uint32 receive;
	uint32 transmit;
	status_t status;

	if (snapshot == NULL || activity == NULL)
		return B_BAD_VALUE;

	memset(activity, 0, sizeof(*activity));
	if (snapshot->gpioMappingStatus != B_OK)
		return snapshot->gpioMappingStatus;
	if (snapshot->mclkGpioMappingStatus != B_OK)
		return snapshot->mclkGpioMappingStatus;

	for (uint32 index = 0;
			index < TERRA_SST_LPE_GPIO_ACTIVITY_SAMPLES; index++) {
		status = read_owner_register32(snapshot->gpio, snapshot->gpioSize,
			TERRA_BSW_GPIO_SSP2_CLK_CONF0, &clock);
		if (status != B_OK)
			return status;
		status = read_owner_register32(snapshot->gpio, snapshot->gpioSize,
			TERRA_BSW_GPIO_SSP2_FS_CONF0, &frameSync);
		if (status != B_OK)
			return status;
		status = read_owner_register32(snapshot->gpio, snapshot->gpioSize,
			TERRA_BSW_GPIO_SSP2_TXD_CONF0, &transmit);
		if (status != B_OK)
			return status;
		status = read_owner_register32(snapshot->gpio, snapshot->gpioSize,
			TERRA_BSW_GPIO_SSP2_RXD_CONF0, &receive);
		if (status != B_OK)
			return status;
		status = read_owner_register32(snapshot->mclkGpio,
			snapshot->mclkGpioSize, TERRA_BSW_GPIO_MCLK_CONF0, &mclk);
		if (status != B_OK)
			return status;

		clock &= TERRA_BSW_GPIO_PAD_RX_STATE;
		frameSync &= TERRA_BSW_GPIO_PAD_RX_STATE;
		transmit &= TERRA_BSW_GPIO_PAD_RX_STATE;
		receive &= TERRA_BSW_GPIO_PAD_RX_STATE;
		mclk &= TERRA_BSW_GPIO_PAD_RX_STATE;

		activity->clockStates |= 1U << clock;
		activity->frameSyncStates |= 1U << frameSync;
		activity->transmitStates |= 1U << transmit;
		activity->receiveStates |= 1U << receive;
		activity->mclkStates |= 1U << mclk;
		if (index != 0) {
			if (clock != previousClock)
				activity->clockTransitions++;
			if (frameSync != previousFrameSync)
				activity->frameSyncTransitions++;
			if (transmit != previousTransmit)
				activity->transmitTransitions++;
			if (receive != previousReceive)
				activity->receiveTransitions++;
			if (mclk != previousMclk)
				activity->mclkTransitions++;
		}

		previousClock = clock;
		previousFrameSync = frameSync;
		previousTransmit = transmit;
		previousReceive = receive;
		previousMclk = mclk;
		activity->sampleCount++;
	}

	return B_OK;
}


/*
    The codec link uses four equal 24-bit slots in each frame. The GPIO MMIO
    path cannot sample every 4.608 MHz bit clock edge, but it can observe many
    TXD states between consecutive frame-sync pulses. Dividing each complete
    observed frame into four equal time intervals therefore identifies which
    physical slots contain activity without changing SSP or codec state.

    The first and final partial frames are discarded. A frame longer than the
    fixed local buffer is counted but never classified, so unexpected timing
    cannot overrun the kernel stack.
*/
static void
record_owner_txd_frame(const uint8* frameSamples, uint32 frameSampleCount,
	terra_sst_lpe_txd_frame_activity* activity)
{
	if (frameSamples == NULL || activity == NULL || frameSampleCount == 0)
		return;

	activity->frameCount++;
	if (activity->minimumFrameSamples == 0
			|| frameSampleCount < activity->minimumFrameSamples) {
		activity->minimumFrameSamples = frameSampleCount;
	}
	if (frameSampleCount > activity->maximumFrameSamples)
		activity->maximumFrameSamples = frameSampleCount;

	for (uint32 slot = 0; slot < TERRA_SST_LPE_TDM_SLOT_COUNT; slot++) {
		const uint32 start = frameSampleCount * slot
			/ TERRA_SST_LPE_TDM_SLOT_COUNT;
		const uint32 end = frameSampleCount * (slot + 1)
			/ TERRA_SST_LPE_TDM_SLOT_COUNT;
		uint8 previous = 0;
		bool havePrevious = false;

		for (uint32 index = start; index < end; index++) {
			const uint8 state = frameSamples[index];

			activity->slotSamples[slot]++;
			activity->slotHighSamples[slot] += state;
			activity->slotStates[slot] |= 1U << state;
			if (havePrevious && state != previous)
				activity->slotTransitions[slot]++;

			previous = state;
			havePrevious = true;
		}
	}
}


static status_t
sample_owner_txd_frames(
	const terra_sst_lpe_resource_snapshot* snapshot,
	terra_sst_lpe_txd_frame_activity* activity)
{
	uint8 frameSamples[TERRA_SST_LPE_TXD_MAX_FRAME_SAMPLES];
	uint32 frameSampleCount = 0;
	uint32 frameSync;
	uint32 previousFrameSync = 0;
	uint32 transmit;
	bool frameOverflow = false;
	bool havePreviousFrameSync = false;
	bool synchronized = false;
	status_t status;

	if (snapshot == NULL || activity == NULL)
		return B_BAD_VALUE;

	memset(activity, 0, sizeof(*activity));
	memset(frameSamples, 0, sizeof(frameSamples));
	if (snapshot->gpioMappingStatus != B_OK)
		return snapshot->gpioMappingStatus;

	for (uint32 index = 0;
			index < TERRA_SST_LPE_TXD_FRAME_SAMPLES; index++) {
		status = read_owner_register32(snapshot->gpio, snapshot->gpioSize,
			TERRA_BSW_GPIO_SSP2_FS_CONF0, &frameSync);
		if (status != B_OK)
			return status;
		status = read_owner_register32(snapshot->gpio, snapshot->gpioSize,
			TERRA_BSW_GPIO_SSP2_TXD_CONF0, &transmit);
		if (status != B_OK)
			return status;

		frameSync &= TERRA_BSW_GPIO_PAD_RX_STATE;
		transmit &= TERRA_BSW_GPIO_PAD_RX_STATE;

		const bool frameStart = havePreviousFrameSync && frameSync != 0
			&& previousFrameSync == 0;
		if (frameStart) {
			if (synchronized) {
				if (frameOverflow) {
					activity->overflowFrameCount++;
				} else {
					record_owner_txd_frame(frameSamples, frameSampleCount,
						activity);
				}
			}

			synchronized = true;
			frameOverflow = false;
			frameSampleCount = 0;
		}

		if (synchronized) {
			if (frameSampleCount
					< TERRA_SST_LPE_TXD_MAX_FRAME_SAMPLES) {
				frameSamples[frameSampleCount]
					= static_cast<uint8>(transmit);
			} else {
				frameOverflow = true;
			}
			frameSampleCount++;
		}

		previousFrameSync = frameSync;
		havePreviousFrameSync = true;
		activity->sampleCount++;
	}

	return B_OK;
}


/*
    SSP register state proves only that a divider was requested. The codec
    still cannot decode the stream if the LPE clock root makes the physical
    frame rate differ from 48 kHz.

    Poll only the already mapped frame-sync receiver and timestamp rising
    edges. system_time() has microsecond resolution, so a correct 48 kHz link
    alternates between 20 and 21 microseconds. A missed narrow pulse appears
    as about 41 or 42 microseconds and is counted separately instead of being
    mistaken for a slower clock.
*/
static status_t
sample_owner_frame_timing(
	const terra_sst_lpe_resource_snapshot* snapshot,
	terra_sst_lpe_frame_timing* timing)
{
	const volatile uint32* frameSyncRegister;
	uint32 frameSync;
	uint32 previousFrameSync;
	bigtime_t firstEdgeUs = 0;
	bigtime_t lastEdgeUs = 0;
	bigtime_t startUs;
	bigtime_t stopUs;
	status_t status;

	if (snapshot == NULL || timing == NULL)
		return B_BAD_VALUE;

	memset(timing, 0, sizeof(*timing));
	if (snapshot->gpioMappingStatus != B_OK)
		return snapshot->gpioMappingStatus;

	status = read_owner_register32(snapshot->gpio, snapshot->gpioSize,
		TERRA_BSW_GPIO_SSP2_FS_CONF0, &frameSync);
	if (status != B_OK)
		return status;

	/* read_owner_register32 validated this exact mapping and offset. */
	frameSyncRegister = static_cast<volatile uint32*>(
		static_cast<volatile void*>( // NOLINT(bugprone-casting-through-void)
			snapshot->gpio + TERRA_BSW_GPIO_SSP2_FS_CONF0));
	previousFrameSync = frameSync & TERRA_BSW_GPIO_PAD_RX_STATE;
	startUs = system_time();

	for (uint32 index = 0;
			index < TERRA_SST_LPE_FRAME_TIMING_MAX_SAMPLES; index++) {
		frameSync = *frameSyncRegister & TERRA_BSW_GPIO_PAD_RX_STATE;
		timing->sampleCount++;

		if (frameSync != 0 && previousFrameSync == 0) {
			const bigtime_t nowUs = system_time();

			if (timing->risingEdges == 0) {
				firstEdgeUs = nowUs;
			} else {
				const bigtime_t periodUs = nowUs - lastEdgeUs;

				if (timing->minimumPeriodUs == 0
						|| periodUs < timing->minimumPeriodUs) {
					timing->minimumPeriodUs = periodUs;
				}
				if (periodUs > timing->maximumPeriodUs)
					timing->maximumPeriodUs = periodUs;
				if (periodUs >= 19 && periodUs <= 22)
					timing->nominalPeriods++;
				if (periodUs >= 39 && periodUs <= 44)
					timing->doublePeriods++;
			}

			lastEdgeUs = nowUs;
			timing->risingEdges++;
			if (timing->risingEdges
					>= TERRA_SST_LPE_FRAME_TIMING_TARGET_EDGES) {
				break;
			}
		}

		previousFrameSync = frameSync;
	}

	stopUs = system_time();
	timing->elapsedUs = stopUs - startUs;
	if (timing->risingEdges > 1)
		timing->edgeElapsedUs = lastEdgeUs - firstEdgeUs;
	return B_OK;
}


static status_t
owner_append_report(char* report, size_t reportCapacity)
{
	terra_sst_lpe_frame_timing frameTiming;
	terra_sst_lpe_gpio_activity gpioActivity;
	terra_sst_lpe_txd_frame_activity txdFrameActivity;
	terra_sst_lpe_resource_snapshot snapshot;
	const char* clockSource;
	const char* clockState;
	const char* gpioMatches;
	const char* mclkGpioMatches;
	const char* sataGp0High;
	const char* sataGp0Matches;
	size_t reportLength;
	status_t clockStatus;
	status_t gpioActivityStatus;
	status_t gpioStatus;
	status_t mclkGpioStatus;
	status_t frameTimingStatus;
	status_t txdFrameActivityStatus;
	uint32 clockControl;
	uint32 gpioClockConf0;
	uint32 gpioClockConf1;
	uint32 gpioFrameSyncConf0;
	uint32 gpioFrameSyncConf1;
	uint32 gpioReceiveConf0;
	uint32 gpioReceiveConf1;
	uint32 gpioTransmitConf0;
	uint32 gpioTransmitConf1;
	uint32 mclkGpioConf0;
	uint32 mclkGpioConf1;
	uint32 sataGp0Conf0;
	uint32 sataGp0Conf1;
	status_t sataGp0Status;
	uint32 irqIndex;
	int written;

	if (report == NULL || reportCapacity == 0)
		return B_BAD_VALUE;

	reportLength = strlen(report);
	if (reportLength >= reportCapacity)
		return B_BUFFER_OVERFLOW;

	owner_get_resource_snapshot(&snapshot);
	if (snapshot.irqCount > TERRA_SST_LPE_MAX_IRQS)
		return B_BAD_DATA;

	clockStatus = snapshot.pmcMappingStatus;
	clockControl = 0;
	if (clockStatus == B_OK)
		clockStatus = read_owner_register32(snapshot.pmc, snapshot.pmcSize,
			TERRA_BSW_PMC_PLT_CLK_CTL_0, &clockControl);

	clockSource = (clockControl & TERRA_BSW_PMC_CLK_SOURCE_MASK)
		== TERRA_BSW_PMC_CLK_SOURCE_PLL ? "pll" : "xtal";
	switch (clockControl & TERRA_BSW_PMC_CLK_STATE_MASK) {
		case TERRA_BSW_PMC_CLK_STATE_D3_LPE:
			clockState = "d3-lpe";
			break;
		case TERRA_BSW_PMC_CLK_STATE_ON:
			clockState = "on";
			break;
		case TERRA_BSW_PMC_CLK_STATE_OFF:
			clockState = "off";
			break;
		default:
			clockState = "reserved";
			break;
	}

	gpioStatus = snapshot.gpioMappingStatus;
	gpioClockConf0 = 0;
	gpioClockConf1 = 0;
	gpioReceiveConf0 = 0;
	gpioReceiveConf1 = 0;
	gpioFrameSyncConf0 = 0;
	gpioFrameSyncConf1 = 0;
	gpioTransmitConf0 = 0;
	gpioTransmitConf1 = 0;
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_CLK_CONF0, &gpioClockConf0);
	}
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_CLK_CONF0
				+ TERRA_BSW_GPIO_PAD_CONF1_OFFSET,
			&gpioClockConf1);
	}
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_RXD_CONF0, &gpioReceiveConf0);
	}
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_RXD_CONF0
				+ TERRA_BSW_GPIO_PAD_CONF1_OFFSET,
			&gpioReceiveConf1);
	}
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_FS_CONF0, &gpioFrameSyncConf0);
	}
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_FS_CONF0
				+ TERRA_BSW_GPIO_PAD_CONF1_OFFSET,
			&gpioFrameSyncConf1);
	}
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_TXD_CONF0, &gpioTransmitConf0);
	}
	if (gpioStatus == B_OK) {
		gpioStatus = read_owner_register32(snapshot.gpio, snapshot.gpioSize,
			TERRA_BSW_GPIO_SSP2_TXD_CONF0
				+ TERRA_BSW_GPIO_PAD_CONF1_OFFSET,
			&gpioTransmitConf1);
	}

	gpioMatches = gpioStatus == B_OK
		&& (gpioClockConf0 & TERRA_BSW_GPIO_PAD_CONF0_CONFIG_MASK)
			== TERRA_BSW_GPIO_SSP2_CONF0_EXPECTED
		&& gpioClockConf1 == TERRA_BSW_GPIO_SSP2_CONF1_EXPECTED
		&& (gpioReceiveConf0 & TERRA_BSW_GPIO_PAD_CONF0_CONFIG_MASK)
			== TERRA_BSW_GPIO_SSP2_CONF0_EXPECTED
		&& gpioReceiveConf1 == TERRA_BSW_GPIO_SSP2_CONF1_EXPECTED
		&& (gpioFrameSyncConf0 & TERRA_BSW_GPIO_PAD_CONF0_CONFIG_MASK)
			== TERRA_BSW_GPIO_SSP2_CONF0_EXPECTED
		&& gpioFrameSyncConf1 == TERRA_BSW_GPIO_SSP2_CONF1_EXPECTED
		&& (gpioTransmitConf0 & TERRA_BSW_GPIO_PAD_CONF0_CONFIG_MASK)
			== TERRA_BSW_GPIO_SSP2_CONF0_EXPECTED
		&& gpioTransmitConf1 == TERRA_BSW_GPIO_SSP2_TXD_CONF1_EXPECTED
		? "yes" : "no";

	/*
	    This is the only unexplained output-high pad in Strago's southwest
	    board table. Reading it is safe and helps rule out lost firmware board
	    state, but its signal name alone is not evidence that it powers audio.
	*/
	sataGp0Status = snapshot.gpioMappingStatus;
	sataGp0Conf0 = 0;
	sataGp0Conf1 = 0;
	if (sataGp0Status == B_OK) {
		sataGp0Status = read_owner_register32(snapshot.gpio,
			snapshot.gpioSize, TERRA_BSW_GPIO_STRAGO_SATA_GP0_CONF0,
			&sataGp0Conf0);
	}
	if (sataGp0Status == B_OK) {
		sataGp0Status = read_owner_register32(snapshot.gpio,
			snapshot.gpioSize, TERRA_BSW_GPIO_STRAGO_SATA_GP0_CONF0
				+ TERRA_BSW_GPIO_PAD_CONF1_OFFSET, &sataGp0Conf1);
	}
	sataGp0Matches = sataGp0Status == B_OK
		&& (sataGp0Conf0 & TERRA_BSW_GPIO_PAD_CONF0_CONFIG_MASK)
			== TERRA_BSW_GPIO_STRAGO_SATA_GP0_CONF0_EXPECTED
		&& sataGp0Conf1 == TERRA_BSW_GPIO_STRAGO_SATA_GP0_CONF1_EXPECTED
		? "yes" : "no";
	sataGp0High = sataGp0Status == B_OK
		&& (sataGp0Conf0 & TERRA_BSW_GPIO_PAD_TX_STATE) != 0
		? "yes" : "no";

	mclkGpioStatus = snapshot.mclkGpioMappingStatus;
	mclkGpioConf0 = 0;
	mclkGpioConf1 = 0;
	if (mclkGpioStatus == B_OK) {
		mclkGpioStatus = read_owner_register32(snapshot.mclkGpio,
			snapshot.mclkGpioSize, TERRA_BSW_GPIO_MCLK_CONF0,
			&mclkGpioConf0);
	}
	if (mclkGpioStatus == B_OK) {
		mclkGpioStatus = read_owner_register32(snapshot.mclkGpio,
			snapshot.mclkGpioSize, TERRA_BSW_GPIO_MCLK_CONF0
				+ TERRA_BSW_GPIO_PAD_CONF1_OFFSET, &mclkGpioConf1);
	}

	mclkGpioMatches = mclkGpioStatus == B_OK
		&& (mclkGpioConf0 & TERRA_BSW_GPIO_PAD_CONF0_CONFIG_MASK)
			== TERRA_BSW_GPIO_MCLK_CONF0_EXPECTED
		&& mclkGpioConf1 == TERRA_BSW_GPIO_MCLK_CONF1_EXPECTED
		? "yes" : "no";

	gpioActivityStatus = sample_owner_audio_gpio(&snapshot, &gpioActivity);
	txdFrameActivityStatus = sample_owner_txd_frames(&snapshot,
		&txdFrameActivity);
	frameTimingStatus = sample_owner_frame_timing(&snapshot, &frameTiming);

	written = snprintf(report + reportLength, reportCapacity - reportLength,
		"lpe_acpi_owner: %s\n"
		"lpe_acpi_attach_status: 0x%08" B_PRIx32 "\n"
		"lpe_acpi_power_status: 0x%08" B_PRIx32 "\n"
		"lpe_acpi_resource_status: 0x%08" B_PRIx32 "\n"
		"lpe_acpi_mapping_status: 0x%08" B_PRIx32 "\n"
		"lpe_acpi_lpe_resource: base=0x%016" B_PRIxPHYSADDR
		" size=0x%016" B_PRIxPHYSADDR "\n"
		"lpe_acpi_config_resource: base=0x%016" B_PRIxPHYSADDR
		" size=0x%016" B_PRIxPHYSADDR "\n"
		"lpe_acpi_firmware_resource: base=0x%016" B_PRIxPHYSADDR
		" size=0x%016" B_PRIxPHYSADDR "\n"
		"lpe_acpi_ssp2_mapping: virt=0x%016" B_PRIxADDR
		" size=%" B_PRIuSIZE "\n"
		"lpe_acpi_iram_mapping: virt=0x%016" B_PRIxADDR
		" size=%" B_PRIuSIZE "\n"
		"lpe_acpi_dram_mapping: virt=0x%016" B_PRIxADDR
		" size=%" B_PRIuSIZE "\n"
		"lpe_acpi_shim_mapping: virt=0x%016" B_PRIxADDR
		" size=%" B_PRIuSIZE "\n"
		"lpe_acpi_mailbox_mapping: virt=0x%016" B_PRIxADDR
		" size=%" B_PRIuSIZE "\n"
		"lpe_acpi_ddr_mapping: virt=0x%016" B_PRIxADDR
		" size=%" B_PRIuSIZE "\n"
		"lpe_pmc_clock0: status=0x%08" B_PRIx32
		" base=0x%016" B_PRIxPHYSADDR " raw=0x%08" B_PRIx32
		" source=%s state=%s\n"
		"lpe_ssp2_gpio: status=0x%08" B_PRIx32
		" base=0x%016" B_PRIxPHYSADDR " match=%s"
		" clk=%08" B_PRIx32 "/%08" B_PRIx32
		" rxd=%08" B_PRIx32 "/%08" B_PRIx32
		" fs=%08" B_PRIx32 "/%08" B_PRIx32
		" txd=%08" B_PRIx32 "/%08" B_PRIx32 "\n"
		"lpe_strago_sata_gp0: status=0x%08" B_PRIx32
		" base=0x%016" B_PRIxPHYSADDR " match=%s high=%s"
		" raw=%08" B_PRIx32 "/%08" B_PRIx32 "\n"
		"lpe_mclk_gpio: status=0x%08" B_PRIx32
		" base=0x%016" B_PRIxPHYSADDR " match=%s"
		" mclk=%08" B_PRIx32 "/%08" B_PRIx32 "\n"
		"lpe_audio_gpio_activity: status=0x%08" B_PRIx32
		" samples=%" B_PRIu32
		" clk=0x%02" B_PRIx32 "/%" B_PRIu32
		" fs=0x%02" B_PRIx32 "/%" B_PRIu32
		" txd=0x%02" B_PRIx32 "/%" B_PRIu32
		" rxd=0x%02" B_PRIx32 "/%" B_PRIu32
		" mclk=0x%02" B_PRIx32 "/%" B_PRIu32 "\n"
		"lpe_acpi_irq_count: %" B_PRIu32 "\n",
		snapshot.attached ? "attached" : "detached",
		static_cast<uint32>(snapshot.attachStatus),
		static_cast<uint32>(snapshot.powerStatus),
		static_cast<uint32>(snapshot.resourceStatus),
		static_cast<uint32>(snapshot.mappingStatus),
		snapshot.lpeBase, snapshot.lpeSize,
		snapshot.configBase, snapshot.configSize,
		snapshot.firmwareBase, snapshot.firmwareSize,
		reinterpret_cast<addr_t>(const_cast<uint8*>(snapshot.ssp2)),
		snapshot.ssp2Size,
		reinterpret_cast<addr_t>(const_cast<uint8*>(snapshot.iram)),
		snapshot.iramSize,
		reinterpret_cast<addr_t>(const_cast<uint8*>(snapshot.dram)),
		snapshot.dramSize,
		reinterpret_cast<addr_t>(const_cast<uint8*>(snapshot.shim)),
		snapshot.shimSize,
		reinterpret_cast<addr_t>(const_cast<uint8*>(snapshot.mailbox)),
		snapshot.mailboxSize,
		reinterpret_cast<addr_t>(const_cast<uint8*>(snapshot.ddr)),
		snapshot.ddrSize, static_cast<uint32>(clockStatus),
		snapshot.pmcBase, clockControl, clockSource, clockState,
		static_cast<uint32>(gpioStatus), snapshot.gpioBase, gpioMatches,
		gpioClockConf0, gpioClockConf1,
		gpioReceiveConf0, gpioReceiveConf1,
		gpioFrameSyncConf0, gpioFrameSyncConf1,
		gpioTransmitConf0, gpioTransmitConf1,
		static_cast<uint32>(sataGp0Status), snapshot.gpioBase,
		sataGp0Matches, sataGp0High, sataGp0Conf0, sataGp0Conf1,
		static_cast<uint32>(mclkGpioStatus), snapshot.mclkGpioBase,
		mclkGpioMatches, mclkGpioConf0, mclkGpioConf1,
		static_cast<uint32>(gpioActivityStatus),
		gpioActivity.sampleCount,
		gpioActivity.clockStates, gpioActivity.clockTransitions,
		gpioActivity.frameSyncStates, gpioActivity.frameSyncTransitions,
		gpioActivity.transmitStates, gpioActivity.transmitTransitions,
		gpioActivity.receiveStates, gpioActivity.receiveTransitions,
		gpioActivity.mclkStates, gpioActivity.mclkTransitions,
		snapshot.irqCount);
	if (written < 0
		|| static_cast<size_t>(written) >= reportCapacity - reportLength) {
		return B_BUFFER_OVERFLOW;
	}
	reportLength += static_cast<size_t>(written);

	written = snprintf(report + reportLength, reportCapacity - reportLength,
		"lpe_txd_frame_activity: status=0x%08" B_PRIx32
		" samples=%" B_PRIu32 " frames=%" B_PRIu32
		" overflow=%" B_PRIu32 " frame_samples=%" B_PRIu32 "-%" B_PRIu32
		" slot0=0x%02" B_PRIx32 "/%" B_PRIu32 "/%" B_PRIu32
		"/%" B_PRIu32
		" slot1=0x%02" B_PRIx32 "/%" B_PRIu32 "/%" B_PRIu32
		"/%" B_PRIu32
		" slot2=0x%02" B_PRIx32 "/%" B_PRIu32 "/%" B_PRIu32
		"/%" B_PRIu32
		" slot3=0x%02" B_PRIx32 "/%" B_PRIu32 "/%" B_PRIu32
		"/%" B_PRIu32 "\n",
		static_cast<uint32>(txdFrameActivityStatus),
		txdFrameActivity.sampleCount, txdFrameActivity.frameCount,
		txdFrameActivity.overflowFrameCount,
		txdFrameActivity.minimumFrameSamples,
		txdFrameActivity.maximumFrameSamples,
		txdFrameActivity.slotStates[0],
		txdFrameActivity.slotTransitions[0],
		txdFrameActivity.slotHighSamples[0],
		txdFrameActivity.slotSamples[0],
		txdFrameActivity.slotStates[1],
		txdFrameActivity.slotTransitions[1],
		txdFrameActivity.slotHighSamples[1],
		txdFrameActivity.slotSamples[1],
		txdFrameActivity.slotStates[2],
		txdFrameActivity.slotTransitions[2],
		txdFrameActivity.slotHighSamples[2],
		txdFrameActivity.slotSamples[2],
		txdFrameActivity.slotStates[3],
		txdFrameActivity.slotTransitions[3],
		txdFrameActivity.slotHighSamples[3],
		txdFrameActivity.slotSamples[3]);
	if (written < 0
		|| static_cast<size_t>(written) >= reportCapacity - reportLength) {
		return B_BUFFER_OVERFLOW;
	}
	reportLength += static_cast<size_t>(written);

	written = snprintf(report + reportLength, reportCapacity - reportLength,
		"lpe_frame_sync_timing: status=0x%08" B_PRIx32
		" samples=%" B_PRIu32 " edges=%" B_PRIu32
		" elapsed_us=%" B_PRId64 " edge_elapsed_us=%" B_PRId64
		" period_us=%" B_PRId64 "-%" B_PRId64
		" nominal=%" B_PRIu32 " double=%" B_PRIu32 "\n",
		static_cast<uint32>(frameTimingStatus),
		frameTiming.sampleCount, frameTiming.risingEdges,
		frameTiming.elapsedUs, frameTiming.edgeElapsedUs,
		frameTiming.minimumPeriodUs, frameTiming.maximumPeriodUs,
		frameTiming.nominalPeriods, frameTiming.doublePeriods);
	if (written < 0
		|| static_cast<size_t>(written) >= reportCapacity - reportLength) {
		return B_BUFFER_OVERFLOW;
	}
	reportLength += static_cast<size_t>(written);

	written = snprintf(report + reportLength, reportCapacity - reportLength,
		"lpe_acpi_ipc_irq: %" B_PRIu32 "\n"
		"lpe_acpi_irqs:",
		snapshot.irqCount > TERRA_SST_LPE_IPC_IRQ_INDEX
			? snapshot.irqs[TERRA_SST_LPE_IPC_IRQ_INDEX] : 0xffffffffU);
	if (written < 0
		|| static_cast<size_t>(written) >= reportCapacity - reportLength) {
		return B_BUFFER_OVERFLOW;
	}
	reportLength += static_cast<size_t>(written);

	for (irqIndex = 0; irqIndex < snapshot.irqCount; irqIndex++) {
		written = snprintf(report + reportLength,
			reportCapacity - reportLength, " %" B_PRIu32,
			snapshot.irqs[irqIndex]);
		if (written < 0
				|| static_cast<size_t>(written)
					>= reportCapacity - reportLength) {
			return B_BUFFER_OVERFLOW;
		}
		reportLength += static_cast<size_t>(written);
	}

	written = snprintf(report + reportLength, reportCapacity - reportLength,
		"\n");
	if (written < 0
		|| static_cast<size_t>(written) >= reportCapacity - reportLength) {
		return B_BUFFER_OVERFLOW;
	}

	return B_OK;
}


terra_sst_lpe_module_info gTerraSstLpeResourceModule = {
	{
		TERRA_SST_LPE_RESOURCE_MODULE_NAME,
		0,
		NULL
	},

	owner_get_resource_snapshot,
	owner_append_report
};

/* end of TerraSstLpe.cpp */
