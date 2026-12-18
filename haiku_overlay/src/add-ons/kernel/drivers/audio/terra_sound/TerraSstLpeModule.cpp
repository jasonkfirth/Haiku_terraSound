/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSstLpeModule.cpp

    Purpose:

        Export the standalone Intel SST/LPE ACPI owner as Haiku modules.

    Responsibilities:

        - acquire the Haiku device-manager dependency
        - expose the read-only LPE resource interface
        - expose the LPE ACPI device-manager driver

    This file intentionally does NOT contain:

        - legacy devfs hooks
        - codec I2C access
        - MMIO mapping or firmware operations
*/


#include <KernelExport.h>
#include <device_manager.h>

#include "TerraSstLpe.h"


/* ------------------------------------------------------------------------- */
/* Device-manager dependency                                                 */
/* ------------------------------------------------------------------------- */

static device_manager_info* sDeviceManager;


device_manager_info*
terra_sst_lpe_device_manager()
{
	return sDeviceManager;
}


module_dependency module_dependencies[] = {
	{
		B_DEVICE_MANAGER_MODULE_NAME,
		reinterpret_cast<module_info**>(&sDeviceManager)
	},
	{}
};


/* ------------------------------------------------------------------------- */
/* Exported modules                                                          */
/* ------------------------------------------------------------------------- */

module_info* modules[] = {
	reinterpret_cast<module_info*>(&gTerraSstLpeResourceModule),
	reinterpret_cast<module_info*>(&gTerraSstLpeDriverModule),
	NULL
};

/* end of TerraSstLpeModule.cpp */
