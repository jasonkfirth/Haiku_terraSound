/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_lpe_acpi_probe.cpp

    Purpose:

        Inspect the Asus C202S Intel LPE/SST ACPI node from userland.

    Responsibilities:

        - locate the LPEA ACPI object by known namespace path
        - evaluate `_STA`
        - fetch `_CRS` as a raw ACPI resource buffer
        - print enough bytes to decode MMIO and IRQ descriptors later

    This file intentionally does NOT contain:

        - kernel driver installation
        - MMIO mapping
        - register writes
        - PCM playback
*/

#include <ACPI.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* Local ACPI call ABI copy                                                  */
/* ------------------------------------------------------------------------- */

/*
    Haiku's ACPI call device lives at /dev/acpi/call. This probe keeps the
    small ioctl ABI locally so it can be built on the target without depending
    on private source-tree headers.
*/

struct acpi_call_desc {
	char* path;
	acpi_objects args;
	acpi_status retval;
	acpi_data result;
	acpi_size reslen;
};


/* ------------------------------------------------------------------------- */
/* ACPI calls                                                                */
/* ------------------------------------------------------------------------- */

static int
evaluate_object(int fd, const char* path, acpi_object_type* result,
	size_t resultSize)
{
	acpi_call_desc call;

	if (result == NULL || resultSize == 0)
		return EINVAL;

	memset(&call, 0, sizeof(call));
	memset(result, 0, resultSize);

	call.path = const_cast<char*>(path);
	call.args.count = 0;
	call.args.pointer = NULL;
	call.result.pointer = result;
	call.result.length = resultSize;

	if (ioctl(fd, 'ACCA', &call, sizeof(call)) != 0)
		return errno;

	if (call.retval != 0)
		return EIO;

	return 0;
}


/* ------------------------------------------------------------------------- */
/* Output                                                                    */
/* ------------------------------------------------------------------------- */

static void
dump_hex(const uint8_t* buffer, size_t size)
{
	size_t offset;

	for (offset = 0; offset < size; offset++) {
		if ((offset % 16) == 0)
			printf("  %04" B_PRIuSIZE ":", offset);

		printf(" %02x", buffer[offset]);

		if ((offset % 16) == 15 || offset + 1 == size)
			printf("\n");
	}
}


int
main(void)
{
	static const char* paths[] = {
		"\\_SB.PCI0.LPEA",
		"\\_SB_.PCI0.LPEA",
		NULL
	};
	alignas(acpi_object_type) uint8_t resultBuffer[2048];
	int fd;

	fd = open("/dev/acpi/call", O_RDONLY);
	if (fd < 0) {
		printf("open /dev/acpi/call failed: %s (%d)\n",
			strerror(errno), errno);
		return 1;
	}

	for (uint32_t i = 0; paths[i] != NULL; i++) {
		acpi_object_type* object = reinterpret_cast<acpi_object_type*>(resultBuffer);
		char methodPath[256];
		int status;

		printf("LPE path: %s\n", paths[i]);

		snprintf(methodPath, sizeof(methodPath), "%s._STA", paths[i]);
		status = evaluate_object(fd, methodPath, object,
			sizeof(resultBuffer));
		if (status != 0)
			printf("  _STA failed: %s (%d)\n", strerror(status), status);
		else if (object->object_type != ACPI_TYPE_INTEGER)
			printf("  _STA unexpected object type %" B_PRIu32 "\n",
				object->object_type);
		else
			printf("  _STA = 0x%08" B_PRIx64 "\n",
				object->integer.integer);

		snprintf(methodPath, sizeof(methodPath), "%s._PS0", paths[i]);
		status = evaluate_object(fd, methodPath, object,
			sizeof(resultBuffer));
		if (status != 0)
			printf("  _PS0 failed: %s (%d)\n", strerror(status), status);
		else
			printf("  _PS0 completed\n");

		snprintf(methodPath, sizeof(methodPath), "%s._CRS", paths[i]);
		status = evaluate_object(fd, methodPath, object,
			sizeof(resultBuffer));
		if (status != 0) {
			printf("  _CRS failed: %s (%d)\n", strerror(status), status);
			continue;
		}

		if (object->object_type != ACPI_TYPE_BUFFER) {
			printf("  _CRS unexpected object type %" B_PRIu32 "\n",
				object->object_type);
			continue;
		}

		printf("  _CRS length = %" B_PRIu32 "\n", object->buffer.length);
		dump_hex((const uint8_t*)object->buffer.buffer,
			object->buffer.length);
	}

	close(fd);
	return 0;
}

/* end of terra_lpe_acpi_probe.cpp */
