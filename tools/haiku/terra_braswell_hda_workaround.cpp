/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_braswell_hda_workaround.cpp

    Purpose:

        Apply or undo the Braswell HDA configuration byte required by the
        reference coreboot code for Intel LPE audio paths.

    Responsibilities:

        - verify the exact Intel 8086:2284 controller at PCI 00:1b.0
        - require the controller to remain powered in D0
        - change only PCI configuration byte 0x43
        - read back every requested change

    This file intentionally does NOT contain:

        - HDA MMIO access or controller resets
        - codec register access
        - driver installation
        - PCM playback
*/

#include <Drivers.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* Poke driver ABI                                                           */
/* ------------------------------------------------------------------------- */

static const uint32 kPokeSignature
	= (static_cast<uint32>('w') << 24) | (static_cast<uint32>('l') << 16)
		| (static_cast<uint32>('t') << 8) | static_cast<uint32>('p');

enum {
	kPokePciReadConfig = B_DEVICE_OP_CODES_END + 5,
	kPokePciWriteConfig = B_DEVICE_OP_CODES_END + 6
};

struct pci_io_args {
	uint32 signature;
	uint8 bus;
	uint8 device;
	uint8 function;
	uint8 size;
	uint8 offset;
	uint32 value;
};


/* ------------------------------------------------------------------------- */
/* PCI configuration access                                                  */
/* ------------------------------------------------------------------------- */

static void
initialize_args(pci_io_args* args, uint8 offset, uint8 size)
{
	memset(args, 0, sizeof(*args));
	args->signature = kPokeSignature;
	args->bus = 0;
	args->device = 0x1b;
	args->function = 0;
	args->size = size;
	args->offset = offset;
}


static bool
read_config(int fd, uint8 offset, uint8 size, uint32* value)
{
	pci_io_args args;

	if (value == NULL || (size != 1 && size != 2 && size != 4)) {
		errno = EINVAL;
		return false;
	}

	initialize_args(&args, offset, size);
	if (ioctl(fd, kPokePciReadConfig, &args, sizeof(args)) != 0)
		return false;

	*value = args.value;
	return true;
}


static bool
write_config_byte(int fd, uint8 offset, uint8 value)
{
	pci_io_args args;

	initialize_args(&args, offset, 1);
	args.value = value;
	return ioctl(fd, kPokePciWriteConfig, &args, sizeof(args)) == 0;
}


/* ------------------------------------------------------------------------- */
/* Controller validation                                                     */
/* ------------------------------------------------------------------------- */

static bool
find_power_state(int fd, uint32 status, uint32* powerState)
{
	uint32 pointerValue;
	uint8 pointer;
	bool visited[256] = {};

	if (powerState == NULL || (status & 0x10) == 0)
		return false;

	if (!read_config(fd, 0x34, 1, &pointerValue))
		return false;

	pointer = static_cast<uint8>(pointerValue & 0xfc);

	for (uint32 count = 0; count < 48 && pointer != 0; count++) {
		uint32 capabilityId;
		uint32 nextPointer;

		if (pointer < 0x40 || pointer > 0xf8 || visited[pointer])
			return false;

		visited[pointer] = true;
		if (!read_config(fd, pointer, 1, &capabilityId)
			|| !read_config(fd, static_cast<uint8>(pointer + 1), 1,
				&nextPointer)) {
			return false;
		}

		if ((capabilityId & 0xff) == 0x01) {
			uint32 controlStatus;

			if (!read_config(fd, static_cast<uint8>(pointer + 4), 2,
					&controlStatus)) {
				return false;
			}

			*powerState = controlStatus & 3;
			return true;
		}

		pointer = static_cast<uint8>(nextPointer & 0xfc);
	}

	return false;
}


static bool
validate_controller(int fd, uint32* currentValue)
{
	uint32 vendor;
	uint32 device;
	uint32 status;
	uint32 powerState;

	if (!read_config(fd, 0x00, 2, &vendor)
		|| !read_config(fd, 0x02, 2, &device)
		|| !read_config(fd, 0x06, 2, &status)
		|| !read_config(fd, 0x43, 1, currentValue)) {
		printf("PCI validation read failed: %s (%d)\n",
			strerror(errno), errno);
		return false;
	}

	if ((vendor & 0xffff) != 0x8086 || (device & 0xffff) != 0x2284) {
		printf("refusing write: PCI 00:1b.0 is %04x:%04x, not 8086:2284\n",
			static_cast<unsigned int>(vendor & 0xffff),
			static_cast<unsigned int>(device & 0xffff));
		return false;
	}

	if (!find_power_state(fd, status, &powerState)) {
		printf("refusing write: PCI power-management state is unavailable\n");
		return false;
	}

	if (powerState != 0) {
		printf("refusing write: HDA controller is not in D0 (state=%u)\n",
			static_cast<unsigned int>(powerState));
		return false;
	}

	return true;
}


/* ------------------------------------------------------------------------- */
/* Guarded workaround transition                                             */
/* ------------------------------------------------------------------------- */

static int
set_workaround_value(int fd, uint8 requestedValue)
{
	uint32 currentValue;
	uint32 readbackValue;
	uint8 expectedReadback;

	if (!validate_controller(fd, &currentValue))
		return 1;

	if ((currentValue & 0xff) != 0x5f && (currentValue & 0xff) != 0xd7
		&& (currentValue & 0xff) != 0xdf) {
		printf("refusing write: unexpected config[0x43]=0x%02x\n",
			static_cast<unsigned int>(currentValue & 0xff));
		return 1;
	}

	/*
		Bit 3 reads as one on this Braswell controller even when coreboot's
		literal 0xd7 writes it as zero. The effective readback is therefore
		0xdf. Bit 7 is the meaningful difference from Haiku's observed 0x5f.
	*/
	expectedReadback = requestedValue == 0xd7 ? 0xdf : requestedValue;

	printf("Braswell HDA config[0x43]: 0x%02x -> 0x%02x\n",
		static_cast<unsigned int>(currentValue & 0xff),
		static_cast<unsigned int>(requestedValue));

	if ((currentValue & 0xff) == expectedReadback) {
		printf("requested value is already active\n");
		return 0;
	}

	if (!write_config_byte(fd, 0x43, requestedValue)) {
		printf("PCI write failed: %s (%d)\n", strerror(errno), errno);
		return 1;
	}

	if (!read_config(fd, 0x43, 1, &readbackValue)) {
		printf("PCI readback failed: %s (%d)\n", strerror(errno), errno);
		return 1;
	}

	if ((readbackValue & 0xff) != expectedReadback) {
		printf("PCI readback mismatch: expected 0x%02x, got 0x%02x\n",
			static_cast<unsigned int>(expectedReadback),
			static_cast<unsigned int>(readbackValue & 0xff));
		return 1;
	}

	printf("PCI readback confirmed config[0x43]=0x%02x\n",
		static_cast<unsigned int>(readbackValue & 0xff));
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main(int argc, char** argv)
{
	uint8 requestedValue;
	int fd;
	int result;

	if (argc != 2) {
		printf("usage: %s --apply | --restore-observed-5f\n", argv[0]);
		return 1;
	}

	if (strcmp(argv[1], "--apply") == 0)
		requestedValue = 0xd7;
	else if (strcmp(argv[1], "--restore-observed-5f") == 0)
		requestedValue = 0x5f;
	else {
		printf("unknown option: %s\n", argv[1]);
		return 1;
	}

	fd = open("/dev/misc/poke", O_RDWR);
	if (fd < 0) {
		printf("open /dev/misc/poke failed: %s (%d)\n",
			strerror(errno), errno);
		return 1;
	}

	result = set_workaround_value(fd, requestedValue);
	close(fd);
	return result;
}

/* end of terra_braswell_hda_workaround.cpp */
