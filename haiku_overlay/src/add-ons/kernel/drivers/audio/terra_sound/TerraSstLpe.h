/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSstLpe.h

    Purpose:

        Define the Intel Atom SST/LPE ACPI ownership interface used by the
        Terra sound driver.

    Responsibilities:

        - describe the resources published by ACPI device 808622A8
        - describe the stable SST mappings owned by that device
        - define the owner module interface used by the legacy diagnostics
        - expose a read-only resource and mapping snapshot to the sound driver
        - declare the Haiku device-manager driver module for the LPE device

    This file intentionally does NOT contain:

        - SST firmware loading
        - MMIO register access
        - codec or PCM transport declarations
*/

#ifndef TERRA_SST_LPE_H
#define TERRA_SST_LPE_H


#include <KernelExport.h>
#include <device_manager.h>


/* ------------------------------------------------------------------------- */
/* Module identity                                                           */
/* ------------------------------------------------------------------------- */

#define TERRA_SST_LPE_BUILD_TAG \
	"2026-08-04-lpe-owner-sata-gp0-1"
#define TERRA_SST_LPE_RESOURCE_MODULE_NAME \
	"drivers/audio/terra_sst_lpe/resource_v1"
#define TERRA_SST_LPE_DRIVER_MODULE_NAME \
	"drivers/audio/terra_sst_lpe/driver_v1"


/* ------------------------------------------------------------------------- */
/* Resource description                                                      */
/* ------------------------------------------------------------------------- */

#define TERRA_SST_LPE_MAX_IRQS 8
#define TERRA_SST_LPE_IPC_IRQ_INDEX 5

struct terra_sst_lpe_resource_snapshot {
	bool attached;
	status_t attachStatus;
	status_t powerStatus;
	status_t resourceStatus;
	status_t mappingStatus;
	phys_addr_t lpeBase;
	phys_size_t lpeSize;
	phys_addr_t configBase;
	phys_size_t configSize;
	phys_addr_t firmwareBase;
	phys_size_t firmwareSize;
	volatile uint8* ssp2;
	size_t ssp2Size;
	volatile uint8* iram;
	size_t iramSize;
	volatile uint8* dram;
	size_t dramSize;
	volatile uint8* shim;
	size_t shimSize;
	volatile uint8* mailbox;
	size_t mailboxSize;
	volatile uint8* ddr;
	size_t ddrSize;
	status_t pmcMappingStatus;
	phys_addr_t pmcBase;
	volatile uint8* pmc;
	size_t pmcSize;
	status_t gpioMappingStatus;
	phys_addr_t gpioBase;
	volatile uint8* gpio;
	size_t gpioSize;
	status_t mclkGpioMappingStatus;
	phys_addr_t mclkGpioBase;
	volatile uint8* mclkGpio;
	size_t mclkGpioSize;
	uint32 irqCount;
	uint32 irqs[TERRA_SST_LPE_MAX_IRQS];
};


struct terra_sst_lpe_module_info {
	module_info info;
	status_t (*get_resource_snapshot)(
		terra_sst_lpe_resource_snapshot* snapshot);
	status_t (*append_report)(char* report, size_t reportCapacity);
};


/* ------------------------------------------------------------------------- */
/* Driver integration                                                        */
/* ------------------------------------------------------------------------- */

device_manager_info* terra_sst_lpe_device_manager();

status_t terra_sst_lpe_get_resource_snapshot(
	terra_sst_lpe_resource_snapshot* snapshot);
status_t terra_sst_lpe_append_report(char* report, size_t reportCapacity);
status_t terra_sst_lpe_acquire_legacy_resource();
void terra_sst_lpe_release_legacy_resource();

extern terra_sst_lpe_module_info* gTerraSstLpeResource;
extern terra_sst_lpe_module_info gTerraSstLpeResourceModule;
extern driver_module_info gTerraSstLpeDriverModule;


#endif /* TERRA_SST_LPE_H */

/* end of TerraSstLpe.h */
