/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_i2c_codec_probe.cpp

    Purpose:

        Probe the Asus C202S internal Realtek audio codec through Haiku's
        raw I2C bus device.

    Responsibilities:

        - open a selected raw I2C bus device
        - perform read-only RT5645/RT5650 register reads
        - report whether the expected RT5650 vendor/device ID is visible
        - optionally dump public codec registers for evidence capture

    This file intentionally does NOT contain:

        - codec power sequencing
        - mixer or jack routing changes
        - kernel driver attachment logic
*/

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* Haiku raw I2C ioctl layout                                                */
/* ------------------------------------------------------------------------- */

/*
    Haiku exposes diagnostic raw access for each I2C controller at:

        /dev/bus/i2c/<bus number>/bus_raw

    The private kernel header defines I2CEXEC as B_DEVICE_OP_CODES_END + 1.
    B_DEVICE_OP_CODES_END is part of the stable public driver ioctl range and
    is 9999, so this userland probe keeps a private copy of the small ABI it
    needs rather than depending on private kernel headers being installed on
    the target.
*/

typedef uint16_t i2c_addr;

enum {
	I2C_OP_READ = 0,
	I2C_OP_READ_STOP = 1,
	I2CEXEC = 10000
};

typedef struct i2c_ioctl_exec {
	int32_t		op;
	i2c_addr	addr;
	const void*	cmdBuffer;
	size_t		cmdLength;
	void*		buffer;
	size_t		bufferLength;
} i2c_ioctl_exec;


/* ------------------------------------------------------------------------- */
/* RT5645 / RT5650 register constants                                        */
/* ------------------------------------------------------------------------- */

/*
    Linux's rt5645 codec driver reads register 0xff during probe and accepts
    either 0x6308 for RT5645 or 0x6419 for RT5650. The C202S ACPI namespace
    advertises 10EC5650 under I2C5, so 0x6419 is the answer we expect.

    The codec uses 8-bit register addresses and 16-bit big-endian values.
*/

enum {
	RT5645_VENDOR_ID = 0xfd,
	RT5645_VENDOR_ID1 = 0xfe,
	RT5645_VENDOR_ID2 = 0xff,
	RT5645_DEVICE_ID = 0x6308,
	RT5650_DEVICE_ID = 0x6419
};


/* ------------------------------------------------------------------------- */
/* Register access                                                           */
/* ------------------------------------------------------------------------- */

static int
read_codec_register(int fd, i2c_addr address, uint8_t reg, uint16_t* value)
{
	uint8_t buffer[2] = { 0, 0 };
	i2c_ioctl_exec exec;

	if (value == NULL)
		return EINVAL;

	memset(&exec, 0, sizeof(exec));
	exec.op = I2C_OP_READ_STOP;
	exec.addr = address;
	exec.cmdBuffer = &reg;
	exec.cmdLength = sizeof(reg);
	exec.buffer = buffer;
	exec.bufferLength = sizeof(buffer);

	if (ioctl(fd, I2CEXEC, &exec, sizeof(exec)) != 0)
		return errno;

	*value = static_cast<uint16_t>((static_cast<uint16_t>(buffer[0]) << 8)
		| static_cast<uint16_t>(buffer[1]));
	return 0;
}


static void
probe_address(int fd, i2c_addr address)
{
	uint16_t vendor = 0;
	uint16_t vendor1 = 0;
	uint16_t vendor2 = 0;
	int status;

	printf("I2C address 0x%02x:\n", address);

	status = read_codec_register(fd, address, RT5645_VENDOR_ID2, &vendor2);
	if (status != 0) {
		printf("  reg 0xff read failed: %s (%d)\n", strerror(status), status);
		return;
	}

	status = read_codec_register(fd, address, RT5645_VENDOR_ID, &vendor);
	if (status != 0)
		printf("  reg 0xfd read failed: %s (%d)\n", strerror(status), status);
	else
		printf("  reg 0xfd = 0x%04x\n", vendor);

	status = read_codec_register(fd, address, RT5645_VENDOR_ID1, &vendor1);
	if (status != 0)
		printf("  reg 0xfe read failed: %s (%d)\n", strerror(status), status);
	else
		printf("  reg 0xfe = 0x%04x\n", vendor1);

	printf("  reg 0xff = 0x%04x", vendor2);

	if (vendor2 == RT5650_DEVICE_ID)
		printf("  RT5650 confirmed");
	else if (vendor2 == RT5645_DEVICE_ID)
		printf("  RT5645 confirmed");
	else
		printf("  unexpected device id");

	printf("\n");
}


static void
dump_codec_registers(int fd, i2c_addr address)
{
	uint16_t value = 0;
	uint16_t reg;

	printf("Register dump for I2C address 0x%02x:\n", address);

	for (reg = 0; reg <= 0xff; reg++) {
		int status = read_codec_register(fd, address,
			static_cast<uint8_t>(reg), &value);
		if (status != 0) {
			printf("  0x%02x: read failed: %s (%d)\n",
				reg, strerror(status), status);
			continue;
		}

		printf("  0x%02x: 0x%04x\n", reg, value);
	}
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main(int argc, char** argv)
{
	const char* busPath = "/dev/bus/i2c/1/bus_raw";
	const i2c_addr addresses[] = { 0x1a, 0x1b, 0x1c, 0x1d };
	bool dumpRegisters = false;
	int fd;
	size_t i;

	if (argc > 1)
		busPath = argv[1];
	if (argc > 2 && (strcmp(argv[2], "--dump") == 0
			|| strcmp(argv[2], "--public-dump") == 0)) {
		dumpRegisters = true;
	}

	printf("Terra I2C codec probe\n");
	printf("Opening %s\n", busPath);

	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		printf("open failed: %s (%d)\n", strerror(errno), errno);
		return 1;
	}

	for (i = 0; i < sizeof(addresses) / sizeof(addresses[0]); i++)
		probe_address(fd, addresses[i]);

	if (dumpRegisters)
		dump_codec_registers(fd, 0x1a);

	close(fd);
	return 0;
}

/* end of terra_i2c_codec_probe.cpp */
