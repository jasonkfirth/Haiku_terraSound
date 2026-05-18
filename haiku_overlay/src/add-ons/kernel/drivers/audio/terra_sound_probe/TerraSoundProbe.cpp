/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSoundProbe.cpp

    Purpose:

        Confirm whether the Terra Chromebook exposes the Realtek RT5650-family
        audio codec through Haiku's ACPI device tree.

    Responsibilities:

        - match the ACPI codec IDs used by the Linux cht-bsw-rt5645 driver
        - match plain ACPI nodes and I2C devices created from ACPI nodes
        - publish a small read-only probe device
        - report ACPI path, HID, UID, and simple method visibility
        - leave audio hardware registers untouched

    This file intentionally does NOT contain:

        - PCM playback or capture
        - codec register programming
        - Intel SST or I2S controller setup
        - mixer controls
*/


#include <ACPI.h>
#include <KernelExport.h>
#include <i2c.h>

#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ------------------------------------------------------------------------- */
/* Constants                                                                 */
/* ------------------------------------------------------------------------- */

#define DRIVER_NAME "terra_sound_probe"
#define DRIVER_MODULE_NAME "drivers/audio/terra_sound_probe/driver_v1"
#define DEVICE_MODULE_NAME "drivers/audio/terra_sound_probe/device_v1"
#define DEVICE_PATH_FORMAT "audio/terra_sound_probe/%" B_PRIu32


struct codec_id {
	const char* hid;
	const char* codec;
	const char* linuxCard;
};


static const codec_id kSupportedCodecIds[] = {
	{ "10EC5640", "RT5645-family", "chtrt5645" },
	{ "10EC5645", "RT5645", "chtrt5645" },
	{ "10EC5648", "RT5645-family", "chtrt5645" },
	{ "10EC3270", "RT5645-family", "chtrt5645" },
	{ "10EC5650", "RT5650", "chtrt5650" },
};


/* ------------------------------------------------------------------------- */
/* Global modules                                                            */
/* ------------------------------------------------------------------------- */

static device_manager_info* sDeviceManager;
static acpi_module_info* sAcpi;


/* ------------------------------------------------------------------------- */
/* Probe device state                                                        */
/* ------------------------------------------------------------------------- */

struct probe_device {
	device_node* node;
	acpi_handle acpiHandle;
	char* path;
	char* hid;
	char* uid;
	const codec_id* codec;
	uint16 i2cAddress;
	uint64 statusValue;
	uint64 addressValue;
	bool isI2CDevice;
	bool hasStatus;
	bool hasAddress;
	bool hasChan;
};


/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static const codec_id*
find_codec_id(const char* hid)
{
	if (hid == NULL)
		return NULL;

	for (uint32 i = 0; i < B_COUNT_OF(kSupportedCodecIds); i++) {
		if (strcmp(hid, kSupportedCodecIds[i].hid) == 0)
			return &kSupportedCodecIds[i];
	}

	return NULL;
}


static char*
duplicate_string(const char* value)
{
	if (value == NULL)
		value = "";

	size_t length = strlen(value) + 1;
	char* copy = (char*)malloc(length);
	if (copy == NULL)
		return NULL;

	memcpy(copy, value, length);
	return copy;
}


static bool
evaluate_integer(acpi_handle handle, const char* method, uint64* value)
{
	acpi_object_type object;
	memset(&object, 0, sizeof(object));

	if (sAcpi->evaluate_object(handle, method, NULL, &object, sizeof(object))
			!= B_OK) {
		return false;
	}

	if (object.object_type != ACPI_TYPE_INTEGER)
		return false;

	*value = object.integer.integer;
	return true;
}


static bool
method_exists(acpi_handle handle, const char* method)
{
	acpi_handle methodHandle;
	return sAcpi->get_handle(handle, method, &methodHandle) == B_OK;
}


static status_t
build_report(probe_device* device, char* buffer, size_t bufferSize)
{
	if (device == NULL || buffer == NULL || bufferSize == 0)
		return B_BAD_VALUE;

	int written = snprintf(buffer, bufferSize,
		"Terra sound ACPI probe\n"
		"hid: %s\n"
		"codec: %s\n"
		"linux_card: %s\n"
		"path: %s\n"
		"uid: %s\n"
		"bus: %s\n"
		"i2c_address: %s",
		device->hid,
		device->codec->codec,
		device->codec->linuxCard,
		device->path,
		device->uid,
		device->isI2CDevice ? "i2c" : "acpi",
		device->isI2CDevice ? "present" : "not-applicable");

	if (written < 0 || (size_t)written >= bufferSize)
		return B_BUFFER_OVERFLOW;

	size_t offset = (size_t)written;

	if (device->isI2CDevice) {
		written = snprintf(buffer + offset, bufferSize - offset,
			" 0x%04" B_PRIx16, device->i2cAddress);
		if (written < 0 || (size_t)written >= bufferSize - offset)
			return B_BUFFER_OVERFLOW;
		offset += (size_t)written;
	}

	written = snprintf(buffer + offset, bufferSize - offset,
		"\n_STA: %s",
		device->hasStatus ? "present" : "missing");
	if (written < 0 || (size_t)written >= bufferSize - offset)
		return B_BUFFER_OVERFLOW;
	offset += (size_t)written;

	if (device->hasStatus) {
		written = snprintf(buffer + offset, bufferSize - offset,
			" 0x%08" B_PRIx64, device->statusValue);
		if (written < 0 || (size_t)written >= bufferSize - offset)
			return B_BUFFER_OVERFLOW;
		offset += (size_t)written;
	}

	written = snprintf(buffer + offset, bufferSize - offset,
		"\n_ADR: %s",
		device->hasAddress ? "present" : "missing");
	if (written < 0 || (size_t)written >= bufferSize - offset)
		return B_BUFFER_OVERFLOW;
	offset += (size_t)written;

	if (device->hasAddress) {
		written = snprintf(buffer + offset, bufferSize - offset,
			" 0x%08" B_PRIx64, device->addressValue);
		if (written < 0 || (size_t)written >= bufferSize - offset)
			return B_BUFFER_OVERFLOW;
		offset += (size_t)written;
	}

	written = snprintf(buffer + offset, bufferSize - offset,
		"\nCHAN: %s\n",
		device->hasChan ? "present" : "missing");
	if (written < 0 || (size_t)written >= bufferSize - offset)
		return B_BUFFER_OVERFLOW;

	return B_OK;
}


/* ------------------------------------------------------------------------- */
/* Device module                                                             */
/* ------------------------------------------------------------------------- */

static status_t
terra_sound_probe_init_device(void* cookie, void** _device)
{
	device_node* node = (device_node*)cookie;
	const char* path = NULL;
	const char* hid = NULL;
	const char* uid = NULL;
	const char* bus = NULL;
	const codec_id* codec = NULL;

	if (sDeviceManager->get_attr_string(node, ACPI_DEVICE_HID_ITEM, &hid,
			false) != B_OK) {
		return B_BAD_VALUE;
	}

	codec = find_codec_id(hid);
	if (codec == NULL)
		return B_BAD_VALUE;

	probe_device* device = new(std::nothrow) probe_device;
	if (device == NULL)
		return B_NO_MEMORY;

	memset(device, 0, sizeof(*device));
	device->node = node;
	device->codec = codec;

	if (sDeviceManager->get_attr_string(node, B_DEVICE_BUS, &bus, false)
			== B_OK
		&& strcmp(bus, "i2c") == 0) {
		uint64 handlePointer;
		device->isI2CDevice = true;

		if (sDeviceManager->get_attr_uint64(node, ACPI_DEVICE_HANDLE_ITEM,
				&handlePointer, false) != B_OK) {
			delete device;
			return B_DEVICE_NOT_FOUND;
		}

		device->acpiHandle = (acpi_handle)(addr_t)handlePointer;

		if (sDeviceManager->get_attr_uint16(node, I2C_DEVICE_SLAVE_ADDR_ITEM,
				&device->i2cAddress, false) != B_OK) {
			device->i2cAddress = 0;
		}

		acpi_data acpiPath;
		acpiPath.length = ACPI_ALLOCATE_BUFFER;
		acpiPath.pointer = NULL;
		if (sAcpi->ns_handle_to_pathname(device->acpiHandle, &acpiPath)
				== B_OK) {
			device->path = duplicate_string((const char*)acpiPath.pointer);
			free(acpiPath.pointer);
		}
	} else if (sDeviceManager->get_attr_string(node, ACPI_DEVICE_PATH_ITEM,
			&path, false) == B_OK) {
		device->path = duplicate_string(path);

		if (sAcpi->get_handle(NULL, device->path, &device->acpiHandle)
				!= B_OK) {
			dprintf(DRIVER_NAME ": failed to resolve ACPI path %s\n",
				device->path);
			free(device->path);
			delete device;
			return B_ERROR;
		}
	}

	if (sDeviceManager->get_attr_string(node, ACPI_DEVICE_UID_ITEM, &uid,
			false) == B_OK) {
		device->uid = duplicate_string(uid);
	}

	device->hid = duplicate_string(hid);

	if (device->path == NULL || device->hid == NULL || device->uid == NULL) {
		free(device->path);
		free(device->hid);
		free(device->uid);
		delete device;
		return B_NO_MEMORY;
	}

	device->hasStatus = evaluate_integer(device->acpiHandle, "_STA",
		&device->statusValue);
	device->hasAddress = evaluate_integer(device->acpiHandle, "_ADR",
		&device->addressValue);
	device->hasChan = method_exists(device->acpiHandle, "CHAN");

	dprintf(DRIVER_NAME ": found %s codec at %s, Linux card %s\n",
		device->hid, device->path, device->codec->linuxCard);

	*_device = device;
	return B_OK;
}


static void
terra_sound_probe_uninit_device(void* cookie)
{
	probe_device* device = (probe_device*)cookie;

	if (device == NULL)
		return;

	free(device->path);
	free(device->hid);
	free(device->uid);
	delete device;
}


static status_t
terra_sound_probe_open(void* cookie, const char* path, int flags,
	void** _cookie)
{
	*_cookie = cookie;
	return B_OK;
}


static status_t
terra_sound_probe_close(void* cookie)
{
	return B_OK;
}


static status_t
terra_sound_probe_free(void* cookie)
{
	return B_OK;
}


static status_t
terra_sound_probe_read(void* cookie, off_t position, void* buffer,
	size_t* _numBytes)
{
	probe_device* device = (probe_device*)cookie;
	char report[512];
	status_t status = build_report(device, report, sizeof(report));
	if (status != B_OK)
		return status;

	size_t reportLength = strlen(report);
	if (position < 0)
		return B_BAD_VALUE;

	if ((uint64)position >= reportLength) {
		*_numBytes = 0;
		return B_OK;
	}

	size_t available = reportLength - (size_t)position;
	if (*_numBytes > available)
		*_numBytes = available;

	memcpy(buffer, report + position, *_numBytes);
	return B_OK;
}


static status_t
terra_sound_probe_write(void* cookie, off_t position, const void* buffer,
	size_t* _numBytes)
{
	*_numBytes = 0;
	return B_READ_ONLY_DEVICE;
}


static status_t
terra_sound_probe_control(void* cookie, uint32 op, void* arg, size_t length)
{
	return B_DEV_INVALID_IOCTL;
}


static device_module_info sTerraSoundProbeDeviceModule = {
	{
		DEVICE_MODULE_NAME,
		0,
		NULL
	},

	terra_sound_probe_init_device,
	terra_sound_probe_uninit_device,
	NULL,

	terra_sound_probe_open,
	terra_sound_probe_close,
	terra_sound_probe_free,
	terra_sound_probe_read,
	terra_sound_probe_write,
	NULL,
	terra_sound_probe_control,

	NULL,
	NULL
};


/* ------------------------------------------------------------------------- */
/* Driver module                                                             */
/* ------------------------------------------------------------------------- */

static float
terra_sound_probe_support(device_node* parent)
{
	const char* bus = NULL;
	const char* hid = NULL;
	uint32 deviceType = 0;

	if (sDeviceManager->get_attr_string(parent, B_DEVICE_BUS, &bus, false)
			!= B_OK) {
		return -1.0f;
	}

	if (strcmp(bus, "acpi") != 0 && strcmp(bus, "i2c") != 0)
		return 0.0f;

	if (strcmp(bus, "acpi") == 0) {
		if (sDeviceManager->get_attr_uint32(parent, ACPI_DEVICE_TYPE_ITEM,
				&deviceType, false) != B_OK
			|| deviceType != ACPI_TYPE_DEVICE) {
			return 0.0f;
		}
	}

	if (sDeviceManager->get_attr_string(parent, ACPI_DEVICE_HID_ITEM, &hid,
			false) != B_OK) {
		return 0.0f;
	}

	if (find_codec_id(hid) == NULL)
		return 0.0f;

	dprintf(DRIVER_NAME ": ACPI codec candidate %s is visible\n", hid);
	return 0.8f;
}


static status_t
terra_sound_probe_register_device(device_node* node)
{
	const char* hid = NULL;
	const codec_id* codec = NULL;

	if (sDeviceManager->get_attr_string(node, ACPI_DEVICE_HID_ITEM, &hid,
			false) != B_OK) {
		return B_BAD_VALUE;
	}

	codec = find_codec_id(hid);
	if (codec == NULL)
		return B_BAD_VALUE;

	device_attr attrs[] = {
		{ B_DEVICE_PRETTY_NAME, B_STRING_TYPE,
			{ .string = "Terra sound ACPI probe" }},
		{ "terra_sound_probe/hid", B_STRING_TYPE,
			{ .string = codec->hid }},
		{ "terra_sound_probe/codec", B_STRING_TYPE,
			{ .string = codec->codec }},
		{ "terra_sound_probe/linux_card", B_STRING_TYPE,
			{ .string = codec->linuxCard }},
		{ NULL }
	};

	return sDeviceManager->register_node(node, DRIVER_MODULE_NAME, attrs,
		NULL, NULL);
}


static status_t
terra_sound_probe_init_driver(device_node* node, void** _cookie)
{
	*_cookie = node;
	return B_OK;
}


static void
terra_sound_probe_uninit_driver(void* cookie)
{
}


static status_t
terra_sound_probe_register_child_devices(void* cookie)
{
	device_node* node = (device_node*)cookie;
	int32 id = sDeviceManager->create_id("terra_sound_probe/device_id");
	if (id < 0)
		return id;

	char path[B_DEV_NAME_LENGTH];
	snprintf(path, sizeof(path), DEVICE_PATH_FORMAT, (uint32)id);

	return sDeviceManager->publish_device(node, path, DEVICE_MODULE_NAME);
}


static driver_module_info sTerraSoundProbeDriverModule = {
	{
		DRIVER_MODULE_NAME,
		0,
		NULL
	},

	terra_sound_probe_support,
	terra_sound_probe_register_device,
	terra_sound_probe_init_driver,
	terra_sound_probe_uninit_driver,
	terra_sound_probe_register_child_devices,
	NULL,
	NULL,
};


module_dependency module_dependencies[] = {
	{ B_DEVICE_MANAGER_MODULE_NAME, (module_info**)&sDeviceManager },
	{ B_ACPI_MODULE_NAME, (module_info**)&sAcpi },
	{}
};


module_info* modules[] = {
	(module_info*)&sTerraSoundProbeDeviceModule,
	(module_info*)&sTerraSoundProbeDriverModule,
	NULL
};

/* end of TerraSoundProbe.cpp */
