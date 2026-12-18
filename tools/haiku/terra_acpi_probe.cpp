/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_acpi_probe.cpp

    Purpose:

        Evaluate a short list of Terra audio ACPI methods through Haiku's
        `/dev/acpi/call` device.

    Responsibilities:

        - test likely full ACPI paths for the RT5650 codec and LPE audio engine
        - print integer method results in a compact form
        - avoid changing device power state or programming hardware registers

    This file intentionally does NOT contain:

        - kernel driver code
        - codec register access
        - I2C transfers
        - playback or recording logic
*/


#include <ACPI.h>
#include <Drivers.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* ACPI call ABI                                                             */
/* ------------------------------------------------------------------------- */

struct acpi_call_desc {
	char* path;
	acpi_objects args;
	acpi_status retval;
	acpi_data result;
	acpi_size reslen;
};


/* ------------------------------------------------------------------------- */
/* Probe paths                                                               */
/* ------------------------------------------------------------------------- */

static const char* kCandidateMethods[] = {
	"\\_SB.I2C5.RTEK._STA",
	"\\_SB_.I2C5.RTEK._STA",
	"\\_SB.PCI0.I2C5.RTEK._STA",
	"\\_SB_.PCI0.I2C5.RTEK._STA",
	"\\_SB.LPEA._STA",
	"\\_SB_.LPEA._STA",
	"\\_SB.PCI0.LPEA._STA",
	"\\_SB_.PCI0.LPEA._STA",
};


/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static void
print_result(const char* path, const acpi_object_type* object)
{
	if (object == NULL) {
		printf("%s: no result object\n", path);
		return;
	}

	switch (object->object_type) {
		case ACPI_TYPE_INTEGER:
			printf("%s: integer 0x%08" B_PRIx64 "\n", path,
				object->integer.integer);
			break;
		case ACPI_TYPE_STRING:
			printf("%s: string %s\n", path,
				object->string.string != NULL ? object->string.string : "");
			break;
		case ACPI_TYPE_BUFFER:
			printf("%s: buffer length %" B_PRIu32 "\n", path,
				object->buffer.length);
			break;
		case ACPI_TYPE_PACKAGE:
			printf("%s: package count %" B_PRIu32 "\n", path,
				object->package.count);
			break;
		default:
			printf("%s: object type %" B_PRIu32 "\n", path,
				object->object_type);
			break;
	}
}


static void
evaluate_path(int fd, const char* path)
{
	alignas(acpi_object_type) uint8 resultBuffer[1024];
	memset(resultBuffer, 0, sizeof(resultBuffer));

	acpi_call_desc call;
	memset(&call, 0, sizeof(call));
	call.path = const_cast<char*>(path);
	call.args.count = 0;
	call.args.pointer = NULL;
	call.result.length = sizeof(resultBuffer);
	call.result.pointer = resultBuffer;

	if (ioctl(fd, 'ACCA', &call, sizeof(call)) != B_OK) {
		printf("%s: ioctl failed: %s\n", path, strerror(errno));
		return;
	}

	if (call.retval != 0) {
		printf("%s: ACPI status 0x%08" B_PRIx32 "\n", path, call.retval);
		return;
	}

	print_result(path, reinterpret_cast<acpi_object_type*>(resultBuffer));
}


/* ------------------------------------------------------------------------- */
/* Main                                                                      */
/* ------------------------------------------------------------------------- */

int
main()
{
	int fd = open("/dev/acpi/call", O_RDONLY);
	if (fd < 0) {
		printf("failed to open /dev/acpi/call: %s\n", strerror(errno));
		return 1;
	}

	for (uint32 i = 0; i < B_COUNT_OF(kCandidateMethods); i++)
		evaluate_path(fd, kCandidateMethods[i]);

	close(fd);
	return 0;
}

/* end of terra_acpi_probe.cpp */
