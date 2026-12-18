/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSstLpeClient.cpp

    Purpose:

        Bridge the legacy Terra sound diagnostics to the standalone LPE owner.

    Responsibilities:

        - hold the resolved LPE resource-module dependency
        - forward snapshot and report requests through that interface
        - reject requests cleanly when the owner module is unavailable

    This file intentionally does NOT contain:

        - ACPI device matching
        - resource parsing
        - hardware access
*/


#include <KernelExport.h>

#include "TerraSstLpe.h"


terra_sst_lpe_module_info* gTerraSstLpeResource;
static terra_sst_lpe_module_info* sLegacyLpeResource;


static terra_sst_lpe_module_info*
resolved_resource_module()
{
	if (gTerraSstLpeResource != NULL)
		return gTerraSstLpeResource;

	return sLegacyLpeResource;
}


status_t
terra_sst_lpe_acquire_legacy_resource()
{
	module_info* module;
	status_t status;

	if (sLegacyLpeResource != NULL)
		return B_OK;

	module = NULL;
	status = get_module(TERRA_SST_LPE_RESOURCE_MODULE_NAME, &module);
	if (status != B_OK)
		return status;
	if (module == NULL) {
		put_module(TERRA_SST_LPE_RESOURCE_MODULE_NAME);
		return B_NO_INIT;
	}

	sLegacyLpeResource
		= reinterpret_cast<terra_sst_lpe_module_info*>(module);
	return B_OK;
}


void
terra_sst_lpe_release_legacy_resource()
{
	if (sLegacyLpeResource == NULL)
		return;

	sLegacyLpeResource = NULL;
	put_module(TERRA_SST_LPE_RESOURCE_MODULE_NAME);
}


status_t
terra_sst_lpe_get_resource_snapshot(
	terra_sst_lpe_resource_snapshot* snapshot)
{
	terra_sst_lpe_module_info* resourceModule = resolved_resource_module();

	if (snapshot == NULL)
		return B_BAD_VALUE;

	if (resourceModule == NULL
		|| resourceModule->get_resource_snapshot == NULL) {
		return B_NO_INIT;
	}

	return resourceModule->get_resource_snapshot(snapshot);
}


status_t
terra_sst_lpe_append_report(char* report, size_t reportCapacity)
{
	terra_sst_lpe_module_info* resourceModule = resolved_resource_module();

	if (report == NULL || reportCapacity == 0)
		return B_BAD_VALUE;

	if (resourceModule == NULL || resourceModule->append_report == NULL) {
		return B_NO_INIT;
	}

	return resourceModule->append_report(report, reportCapacity);
}

/* end of TerraSstLpeClient.cpp */
