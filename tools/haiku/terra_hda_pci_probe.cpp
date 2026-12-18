/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_hda_pci_probe.cpp

    Purpose:

        Inspect the Braswell HDA controller state that supplies parts of the
        Chromebook audio subsystem.

    Responsibilities:

        - read the Intel HDA controller's PCI configuration registers
        - report the Braswell audio-workaround byte at configuration offset 43
        - locate and decode the PCI power-management capability
        - map one read-only MMIO page and report the HDA GCTL reset state

    This file intentionally does NOT contain:

        - PCI configuration writes
        - MMIO writes or HDA controller resets
        - codec register access
        - PCM playback
*/

#include <Drivers.h>
#include <OS.h>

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

/*
    The installed poke device exposes Haiku's private PCI configuration ABI.
    Keeping the small read-only portion here lets this probe build on the
    target without requiring a complete Haiku source tree.

    GCC represents the poke driver's historical 'wltp' multi-character
    literal with the first character in the most significant byte. Building
    it explicitly avoids implementation-defined multi-character literals.
*/

static const uint32 kPokeSignature
	= (static_cast<uint32>('w') << 24) | (static_cast<uint32>('l') << 16)
		| (static_cast<uint32>('t') << 8) | static_cast<uint32>('p');

enum {
	kPokePciReadConfig = B_DEVICE_OP_CODES_END + 5,
	kPokeMapMemory = B_DEVICE_OP_CODES_END + 9,
	kPokeUnmapMemory = B_DEVICE_OP_CODES_END + 10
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

struct mem_map_args {
	uint32 signature;
	area_id area;
	const char* name;
	phys_addr_t physicalAddress;
	size_t size;
	uint32 flags;
	uint32 protection;
	void* address;
};


/* ------------------------------------------------------------------------- */
/* PCI configuration reads                                                   */
/* ------------------------------------------------------------------------- */

static bool
read_config(int fd, uint8 offset, uint8 size, uint32* value)
{
	pci_io_args args;

	if (value == NULL || (size != 1 && size != 2 && size != 4)) {
		errno = EINVAL;
		return false;
	}

	memset(&args, 0, sizeof(args));
	args.signature = kPokeSignature;
	args.bus = 0;
	args.device = 0x1b;
	args.function = 0;
	args.size = size;
	args.offset = offset;

	if (ioctl(fd, kPokePciReadConfig, &args, sizeof(args)) != 0)
		return false;

	*value = args.value;
	return true;
}


static bool
read_required(int fd, uint8 offset, uint8 size, const char* name,
	uint32* value)
{
	if (read_config(fd, offset, size, value))
		return true;

	printf("read %s at PCI offset 0x%02x failed: %s (%d)\n", name,
		static_cast<unsigned int>(offset), strerror(errno), errno);
	return false;
}


/* ------------------------------------------------------------------------- */
/* Power-management capability                                               */
/* ------------------------------------------------------------------------- */

static const char*
power_state_name(uint32 state)
{
	switch (state & 3) {
		case 0:
			return "D0";
		case 1:
			return "D1";
		case 2:
			return "D2";
		case 3:
			return "D3hot";
	}

	return "unknown";
}


static bool
report_power_management(int fd, uint32 status)
{
	uint32 pointerValue;
	uint8 pointer;
	bool visited[256] = {};

	if ((status & 0x10) == 0) {
		printf("PCI capabilities list: absent\n");
		return true;
	}

	if (!read_required(fd, 0x34, 1, "capability pointer", &pointerValue))
		return false;

	pointer = static_cast<uint8>(pointerValue & 0xfc);

	for (uint32 count = 0; count < 48 && pointer != 0; count++) {
		uint32 capabilityId;
		uint32 nextPointer;

		if (pointer < 0x40 || pointer > 0xfc || visited[pointer]) {
			printf("PCI capability list is malformed at 0x%02x\n",
				static_cast<unsigned int>(pointer));
			return false;
		}

		visited[pointer] = true;

		if (!read_required(fd, pointer, 1, "capability ID",
				&capabilityId)
			|| !read_required(fd, static_cast<uint8>(pointer + 1), 1,
				"next capability pointer", &nextPointer)) {
			return false;
		}

		if ((capabilityId & 0xff) == 0x01) {
			uint32 capabilities;
			uint32 controlStatus;

			if (!read_required(fd, static_cast<uint8>(pointer + 2), 2,
					"power-management capabilities", &capabilities)
				|| !read_required(fd, static_cast<uint8>(pointer + 4), 2,
					"power-management control/status", &controlStatus)) {
				return false;
			}

			printf("PCI PM capability: offset=0x%02x pmc=0x%04x "
				"pmcsr=0x%04x state=%s\n",
				static_cast<unsigned int>(pointer),
				static_cast<unsigned int>(capabilities & 0xffff),
				static_cast<unsigned int>(controlStatus & 0xffff),
				power_state_name(controlStatus));
			return true;
		}

		pointer = static_cast<uint8>(nextPointer & 0xfc);
	}

	printf("PCI power-management capability: not found\n");
	return true;
}


/* ------------------------------------------------------------------------- */
/* Read-only HDA controller mapping                                           */
/* ------------------------------------------------------------------------- */

static bool
report_global_control(int fd, uint32 bar0, uint32 bar1)
{
	static const size_t kMapSize = 4096;
	static const size_t kGlobalControlOffset = 0x08;
	mem_map_args args;
	phys_addr_t physicalAddress;
	const volatile uint32* globalControlAddress;
	uint32 globalControl;
	int mapResult;
	int unmapResult;

	if ((bar0 & 1) != 0) {
		printf("refusing HDA MMIO read: BAR0 is an I/O BAR\n");
		return false;
	}

	physicalAddress = static_cast<phys_addr_t>(bar0 & ~0x0fU);
	if ((bar0 & 0x06) == 0x04) {
		physicalAddress |= static_cast<phys_addr_t>(bar1) << 32;
	}

	if (physicalAddress == 0) {
		printf("refusing HDA MMIO read: BAR0 has no physical address\n");
		return false;
	}

	memset(&args, 0, sizeof(args));
	args.signature = kPokeSignature;
	args.name = "terra_hda_probe";
	args.physicalAddress = physicalAddress;
	args.size = kMapSize;
	args.flags = B_ANY_ADDRESS;
	args.protection = B_READ_AREA;

	mapResult = ioctl(fd, kPokeMapMemory, &args, sizeof(args));
	if (mapResult < 0 || args.area < B_OK || args.address == NULL) {
		printf("map HDA MMIO failed: %s (%d), area=%" B_PRId32 "\n",
			strerror(errno), errno, args.area);
		return false;
	}

	globalControlAddress = static_cast<volatile uint32*>(args.address);
	globalControl = globalControlAddress[
		kGlobalControlOffset / sizeof(uint32)];

	printf("HDA GCTL=0x%08x controller=%s\n",
		static_cast<unsigned int>(globalControl),
		(globalControl & 1) != 0 ? "out-of-reset" : "held-in-reset");

	unmapResult = ioctl(fd, kPokeUnmapMemory, &args, sizeof(args));
	if (unmapResult != 0) {
		printf("unmap HDA MMIO failed: %s (%d)\n", strerror(errno), errno);
		return false;
	}

	return true;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main(void)
{
	uint32 vendor;
	uint32 device;
	uint32 command;
	uint32 status;
	uint32 bar0;
	uint32 bar1;
	uint32 workaround;
	int fd;

	fd = open("/dev/misc/poke", O_RDONLY);
	if (fd < 0) {
		printf("open /dev/misc/poke failed: %s (%d)\n",
			strerror(errno), errno);
		return 1;
	}

	if (!read_required(fd, 0x00, 2, "vendor ID", &vendor)
		|| !read_required(fd, 0x02, 2, "device ID", &device)
		|| !read_required(fd, 0x04, 2, "command", &command)
		|| !read_required(fd, 0x06, 2, "status", &status)
		|| !read_required(fd, 0x10, 4, "BAR0", &bar0)
		|| !read_required(fd, 0x14, 4, "BAR1", &bar1)
		|| !read_required(fd, 0x43, 1, "Braswell workaround byte",
			&workaround)) {
		close(fd);
		return 1;
	}

	printf("HDA PCI 00:1b.0: vendor=0x%04x device=0x%04x\n",
		static_cast<unsigned int>(vendor & 0xffff),
		static_cast<unsigned int>(device & 0xffff));
	printf("PCI command=0x%04x status=0x%04x memory=%s bus-master=%s\n",
		static_cast<unsigned int>(command & 0xffff),
		static_cast<unsigned int>(status & 0xffff),
		(command & 0x0002) != 0 ? "enabled" : "disabled",
		(command & 0x0004) != 0 ? "enabled" : "disabled");
	printf("PCI BAR0=0x%08x BAR1=0x%08x config[0x43]=0x%02x\n",
		static_cast<unsigned int>(bar0), static_cast<unsigned int>(bar1),
		static_cast<unsigned int>(workaround & 0xff));

	if ((vendor & 0xffff) != 0x8086 || (device & 0xffff) != 0x2284) {
		printf("unexpected device at 00:1b.0; refusing further decoding\n");
		close(fd);
		return 1;
	}

	if (!report_power_management(fd, status)) {
		close(fd);
		return 1;
	}

	if (!report_global_control(fd, bar0, bar1)) {
		close(fd);
		return 1;
	}

	close(fd);
	return 0;
}

/* end of terra_hda_pci_probe.cpp */
