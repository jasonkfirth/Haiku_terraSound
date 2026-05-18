/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraLpeProbe.cpp

    Purpose:

        Probe the Intel low-power audio engine used by the Asus C202S internal
        RT5650 sound path.

    Responsibilities:

        - locate the ACPI `808622A8` LPEA device
        - evaluate basic ACPI visibility and status
        - walk `_CRS` and record MMIO and IRQ resources
        - publish a read-only diagnostic device under `/dev/audio`

    This file intentionally does NOT contain:

        - register writes to the Intel SST/LPE engine
        - DSP firmware loading
        - SSP2 clock or DMA programming
        - Haiku multi_audio PCM buffer exchange
*/


#include <KernelExport.h>
#include <Drivers.h>

#include <stdio.h>
#include <string.h>


/* ------------------------------------------------------------------------- */
/* Driver identity                                                           */
/* ------------------------------------------------------------------------- */

#define DRIVER_NAME "terra_lpe_probe"
#define LPE_ACPI_HID "808622A8"
#define LPE_DEVFS_PATH "audio/terra_lpe_probe/0"


/* ------------------------------------------------------------------------- */
/* Probe state                                                               */
/* ------------------------------------------------------------------------- */

/* ------------------------------------------------------------------------- */
/* Global state                                                              */
/* ------------------------------------------------------------------------- */

int32 api_version = B_CUR_DRIVER_API_VERSION;

static const char* sPublishedDevices[] = {
	LPE_DEVFS_PATH,
	NULL
};


/* ------------------------------------------------------------------------- */
/* Report                                                                    */
/* ------------------------------------------------------------------------- */

static status_t
build_report(char* buffer, size_t bufferSize)
{
	static const char* report =
		"Terra LPE/SST probe\n"
		"hid: 808622A8\n"
		"expected_acpi_path: \\\\_SB.PCI0.LPEA\n"
		"expected_link: ssp2-port -> rt5645-aif1\n"
		"expected_backend: 48000 Hz stereo S24_LE, 4 slots, 24 bits\n"
		"status: legacy devfs node is alive\n"
		"resource_probe: use terra_lpe_acpi_probe until kernel ACPI attach lands\n";

	if (buffer == NULL || bufferSize == 0)
		return B_BAD_VALUE;

	if (strlcpy(buffer, report, bufferSize) >= bufferSize)
		return B_BUFFER_OVERFLOW;

	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Devfs hooks                                                               */
/* ------------------------------------------------------------------------- */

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
}


extern "C" const char**
publish_devices(void)
{
	return sPublishedDevices;
}


static status_t
lpe_probe_open(const char* name, uint32 flags, void** _cookie)
{
	if (name == NULL || strcmp(name, LPE_DEVFS_PATH) != 0)
		return B_ENTRY_NOT_FOUND;

	*_cookie = (void*)sPublishedDevices[0];
	return B_OK;
}


static status_t
lpe_probe_close(void* cookie)
{
	return B_OK;
}


static status_t
lpe_probe_free(void* cookie)
{
	return B_OK;
}


static status_t
lpe_probe_read(void* cookie, off_t position, void* buffer, size_t* _numBytes)
{
	char report[768];
	size_t reportLength;
	size_t available;
	status_t status;

	if (_numBytes == NULL)
		return B_BAD_VALUE;

	status = build_report(report, sizeof(report));
	if (status != B_OK)
		return status;

	reportLength = strlen(report);
	if (position < 0)
		return B_BAD_VALUE;

	if ((uint64)position >= reportLength) {
		*_numBytes = 0;
		return B_OK;
	}

	available = reportLength - (size_t)position;
	if (*_numBytes > available)
		*_numBytes = available;

	memcpy(buffer, report + position, *_numBytes);
	return B_OK;
}


static status_t
lpe_probe_write(void* cookie, off_t position, const void* buffer,
	size_t* _numBytes)
{
	*_numBytes = 0;
	return B_READ_ONLY_DEVICE;
}


static status_t
lpe_probe_control(void* cookie, uint32 op, void* arg, size_t length)
{
	return B_DEV_INVALID_IOCTL;
}


static device_hooks sLpeProbeHooks = {
	lpe_probe_open,
	lpe_probe_close,
	lpe_probe_free,
	lpe_probe_control,
	lpe_probe_read,
	lpe_probe_write
};


extern "C" device_hooks*
find_device(const char* name)
{
	if (name == NULL || strcmp(name, LPE_DEVFS_PATH) != 0)
		return NULL;

	return &sLpeProbeHooks;
}


/* end of TerraLpeProbe.cpp */
