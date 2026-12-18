/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_r52_pll.cpp

    Purpose:

        Test source-backed alternative RT5650 PLL references during an already
        active, bounded playback stream.

    Responsibilities:

        - confirm the exact Terra RT5650 identity and active playback state
        - save the complete global-clock and PLL control registers
        - test either the pinned R52 MCLK coefficients or an exact BCLK1 mode
        - hold the selected coefficients for one bounded analog playback test
        - restore and verify every saved register on all write-error paths

    This file intentionally does NOT contain:

        - Intel SST firmware loading or IPC
        - playback stream creation
        - headphone mixer or power changes
        - raw physical-memory access
*/

#include <OS.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* Haiku raw I2C interface                                                   */
/* ------------------------------------------------------------------------- */

typedef uint16_t i2c_addr;

enum {
	I2C_OP_READ_STOP = 1,
	I2C_OP_WRITE_STOP = 3,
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
/* RT5650 register and state constants                                       */
/* ------------------------------------------------------------------------- */

enum {
	RT5650_AD_DA_MIXER = 0x29,
	RT5650_STO_DAC_MIXER = 0x2a,
	RT5650_PWR_DIG1 = 0x61,
	RT5650_PWR_DIG2 = 0x62,
	RT5650_PWR_ANLG2 = 0x64,
	RT5650_I2S1_SDP = 0x70,
	RT5650_TDM_CTRL1 = 0x77,
	RT5650_GLB_CLK = 0x80,
	RT5650_PLL_CTRL1 = 0x81,
	RT5650_PLL_CTRL2 = 0x82,
	RT5650_ASRC1 = 0x83,
	RT5650_VENDOR_ID1 = 0xfe,
	RT5650_VENDOR_ID2 = 0xff
};

#define RT5650_VENDOR_REALTEK 0x10ecU
#define RT5650_DEVICE_ID 0x6419U

#define RT5650_PLAYBACK_DIG1_MASK 0x9800U
#define RT5650_STEREO_DAC_FILTER_POWER 0x0800U
#define RT5650_PLL_POWER 0x0200U
#define RT5650_I2S1_TERRA_MASK 0x8133U
#define RT5650_I2S1_TERRA_VALUE 0x8123U
#define RT5650_TDM1_TERRA_MASK 0x8ff0U
#define RT5650_TDM1_TERRA_VALUE 0x85a0U
#define RT5650_SYSCLK_SOURCE_MASK 0xc000U
#define RT5650_SYSCLK_MCLK 0x0000U
#define RT5650_SYSCLK_PLL1 0x4000U
#define RT5650_PLL_INPUT_SOURCE_MASK 0x3800U
#define RT5650_PLL_INPUT_MCLK 0x0000U
#define RT5650_PLL_INPUT_BCLK1 0x0800U
#define RT5650_PLAYBACK_ASRC_POWER 0x0c00U
#define RT5650_DAC1_MUTE_MASK 0x4040U

/*
    ChromiumOS R52 rl6231_pll_calc() searches one fixed K value for this
    clock pair. Its closest 19.2 MHz to 24.576 MHz result is:

        N = 85, K = 2, M = 15, M bypass disabled

    RT5650 encodes N at bit 7 and M at bit 12. The later Linux preset table
    instead returns N=30, K=3, M=3. This helper tests the pinned R52 result
    without committing either choice to the installed driver.
*/
#define RT5650_R52_PLL_CTRL1 0x2a82U
#define RT5650_R52_PLL_CTRL2 0xf000U
#define RT5650_LATER_PLL_CTRL1 0x0f03U
#define RT5650_LATER_PLL_CTRL2 0x3000U

/*
    Depthcharge independently demonstrates that this codec accepts PLL1 from
    BCLK1. Its two-slot boot path uses 3.072 MHz. Terra's active Linux-format
    backend instead supplies:

        48,000 frames/s * 4 slots * 24 bits = 4.608 MHz

    The pinned R52 rl6231 search gives an exact 24.576 MHz result at K=2,
    N=62, M=1, with M bypass disabled.
*/
#define RT5650_BCLK_PLL_CTRL1 0x1f02U
#define RT5650_BCLK_PLL_CTRL2 0x1000U
#define RT5650_PLL_SETTLE_US 10000U
#define RT5650_DIAGNOSTIC_HOLD_US 1400000U


/* ------------------------------------------------------------------------- */
/* Codec register access                                                     */
/* ------------------------------------------------------------------------- */

static int
read_codec_register(int fd, i2c_addr address, uint8_t reg, uint16_t* value)
{
	uint8_t buffer[2] = { 0, 0 };
	i2c_ioctl_exec exec;

	if (fd < 0 || value == NULL)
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


static int
write_codec_register(int fd, i2c_addr address, uint8_t reg, uint16_t value)
{
	uint8_t buffer[2];
	i2c_ioctl_exec exec;

	if (fd < 0)
		return EINVAL;

	buffer[0] = static_cast<uint8_t>(value >> 8);
	buffer[1] = static_cast<uint8_t>(value & 0xff);

	memset(&exec, 0, sizeof(exec));
	exec.op = I2C_OP_WRITE_STOP;
	exec.addr = address;
	exec.cmdBuffer = &reg;
	exec.cmdLength = sizeof(reg);
	exec.buffer = buffer;
	exec.bufferLength = sizeof(buffer);

	if (ioctl(fd, I2CEXEC, &exec, sizeof(exec)) != 0)
		return errno;

	return 0;
}


static int
read_required_register(int fd, i2c_addr address, uint8_t reg, uint16_t* value,
	const char* name)
{
	int status = read_codec_register(fd, address, reg, value);

	if (status != 0) {
		fprintf(stderr, "%s read failed: %s (%d)\n", name, strerror(status),
			status);
	}

	return status;
}


static int
write_and_verify_register(int fd, i2c_addr address, uint8_t reg,
	uint16_t value, const char* name)
{
	uint16_t actual;
	int status;

	status = write_codec_register(fd, address, reg, value);
	if (status != 0) {
		fprintf(stderr, "%s write failed: %s (%d)\n", name, strerror(status),
			status);
		return status;
	}

	status = read_codec_register(fd, address, reg, &actual);
	if (status != 0) {
		fprintf(stderr, "%s verification read failed: %s (%d)\n", name,
			strerror(status), status);
		return status;
	}
	if (actual != value) {
		fprintf(stderr,
			"%s verification mismatch: expected=0x%04x actual=0x%04x\n",
			name, value, actual);
		return EIO;
	}

	return 0;
}


/* ------------------------------------------------------------------------- */
/* Playback-state gate                                                       */
/* ------------------------------------------------------------------------- */

static bool
masked_value_matches(uint16_t actual, uint16_t mask, uint16_t expected)
{
	return (actual & mask) == (expected & mask);
}


static int
confirm_active_playback(int fd, i2c_addr address)
{
	uint16_t adDaMixer;
	uint16_t asrc1;
	uint16_t digitalPower1;
	uint16_t digitalPower2;
	uint16_t globalClock;
	uint16_t i2s1;
	uint16_t pllControl1;
	uint16_t pllControl2;
	uint16_t pllPower;
	uint16_t stereoDacMixer;
	uint16_t tdmControl1;
	uint16_t vendorId1;
	uint16_t vendorId2;

#define READ_REQUIRED(reg, value, name) \
	do { \
		int readStatus = read_required_register(fd, address, reg, &value, \
			name); \
		if (readStatus != 0) \
			return readStatus; \
	} while (0)

	READ_REQUIRED(RT5650_VENDOR_ID1, vendorId1, "VENDOR_ID1");
	READ_REQUIRED(RT5650_VENDOR_ID2, vendorId2, "VENDOR_ID2");
	if (vendorId1 != RT5650_VENDOR_REALTEK || vendorId2 != RT5650_DEVICE_ID) {
		fprintf(stderr, "unexpected codec identity: 0x%04x/0x%04x\n",
			vendorId1, vendorId2);
		return ENODEV;
	}

	READ_REQUIRED(RT5650_I2S1_SDP, i2s1, "I2S1_SDP");
	READ_REQUIRED(RT5650_TDM_CTRL1, tdmControl1, "TDM_CTRL1");
	READ_REQUIRED(RT5650_GLB_CLK, globalClock, "GLB_CLK");
	READ_REQUIRED(RT5650_PLL_CTRL1, pllControl1, "PLL_CTRL1");
	READ_REQUIRED(RT5650_PLL_CTRL2, pllControl2, "PLL_CTRL2");
	READ_REQUIRED(RT5650_ASRC1, asrc1, "ASRC1");
	READ_REQUIRED(RT5650_PWR_DIG1, digitalPower1, "PWR_DIG1");
	READ_REQUIRED(RT5650_PWR_DIG2, digitalPower2, "PWR_DIG2");
	READ_REQUIRED(RT5650_PWR_ANLG2, pllPower, "PWR_ANLG2");
	READ_REQUIRED(RT5650_AD_DA_MIXER, adDaMixer, "AD_DA_MIXER");
	READ_REQUIRED(RT5650_STO_DAC_MIXER, stereoDacMixer, "STO_DAC_MIXER");

#undef READ_REQUIRED

	if (!masked_value_matches(i2s1, RT5650_I2S1_TERRA_MASK,
			RT5650_I2S1_TERRA_VALUE)
		|| !masked_value_matches(tdmControl1, RT5650_TDM1_TERRA_MASK,
			RT5650_TDM1_TERRA_VALUE)
		|| !masked_value_matches(globalClock, RT5650_SYSCLK_SOURCE_MASK,
			RT5650_SYSCLK_PLL1)
		|| pllControl1 != RT5650_LATER_PLL_CTRL1
		|| pllControl2 != RT5650_LATER_PLL_CTRL2
		|| !masked_value_matches(asrc1, RT5650_PLAYBACK_ASRC_POWER,
			RT5650_PLAYBACK_ASRC_POWER)
		|| !masked_value_matches(digitalPower1, RT5650_PLAYBACK_DIG1_MASK,
			RT5650_PLAYBACK_DIG1_MASK)
		|| !masked_value_matches(digitalPower2,
			RT5650_STEREO_DAC_FILTER_POWER,
			RT5650_STEREO_DAC_FILTER_POWER)
		|| !masked_value_matches(pllPower, RT5650_PLL_POWER,
			RT5650_PLL_POWER)
		|| !masked_value_matches(adDaMixer, RT5650_DAC1_MUTE_MASK, 0)
		|| !masked_value_matches(stereoDacMixer, RT5650_DAC1_MUTE_MASK, 0)) {
		fprintf(stderr,
			"playback-state gate failed: i2s1=0x%04x tdm1=0x%04x "
			"clock=0x%04x pll1=0x%04x pll2=0x%04x asrc1=0x%04x "
			"dig1=0x%04x dig2=0x%04x anlg2=0x%04x ad_da=0x%04x "
			"sto_dac=0x%04x\n",
			i2s1, tdmControl1, globalClock, pllControl1, pllControl2,
			asrc1, digitalPower1, digitalPower2, pllPower, adDaMixer,
			stereoDacMixer);
		return EBUSY;
	}

	printf("TERRA_R52_PLL_PLAYBACK_CONFIRMED "
		"clock=0x%04x pll1=0x%04x pll2=0x%04x\n",
		globalClock, pllControl1, pllControl2);
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Bounded R52 coefficient pulse                                             */
/* ------------------------------------------------------------------------- */

static int
select_system_clock(int fd, i2c_addr address, uint16_t savedGlobalClock,
	uint16_t source)
{
	uint16_t value = static_cast<uint16_t>(
		(savedGlobalClock & ~RT5650_SYSCLK_SOURCE_MASK)
		| (source & RT5650_SYSCLK_SOURCE_MASK));

	return write_and_verify_register(fd, address, RT5650_GLB_CLK, value,
		"GLB_CLK");
}


static int
restore_pll_registers(int fd, i2c_addr address, uint16_t savedGlobalClock,
	uint16_t savedPllControl1, uint16_t savedPllControl2)
{
	int firstError = 0;
	int status;

	status = select_system_clock(fd, address, savedGlobalClock,
		RT5650_SYSCLK_MCLK);
	if (status != 0)
		firstError = status;

	status = write_and_verify_register(fd, address, RT5650_PLL_CTRL1,
		savedPllControl1, "PLL_CTRL1 restore");
	if (status != 0 && firstError == 0)
		firstError = status;

	status = write_and_verify_register(fd, address, RT5650_PLL_CTRL2,
		savedPllControl2, "PLL_CTRL2 restore");
	if (status != 0 && firstError == 0)
		firstError = status;

	/* snooze returns a Haiku status directly; it does not set errno. */
	status = snooze(RT5650_PLL_SETTLE_US);
	if (status != B_OK && firstError == 0)
		firstError = status;

	status = write_and_verify_register(fd, address, RT5650_GLB_CLK,
		savedGlobalClock, "GLB_CLK restore");
	if (status != 0 && firstError == 0)
		firstError = status;

	if (firstError == 0) {
		printf("TERRA_R52_PLL_RESTORED clock=0x%04x pll1=0x%04x "
			"pll2=0x%04x\n", savedGlobalClock, savedPllControl1,
			savedPllControl2);
	}

	return firstError;
}


static int
pulse_r52_pll(int fd, i2c_addr address)
{
	uint16_t savedGlobalClock;
	uint16_t savedPllControl1;
	uint16_t savedPllControl2;
	int operationStatus = 0;
	int restoreStatus;
	int status;
	bool changeAttempted = false;

	status = read_required_register(fd, address, RT5650_GLB_CLK,
		&savedGlobalClock, "GLB_CLK");
	if (status != 0)
		return status;
	status = read_required_register(fd, address, RT5650_PLL_CTRL1,
		&savedPllControl1, "PLL_CTRL1");
	if (status != 0)
		return status;
	status = read_required_register(fd, address, RT5650_PLL_CTRL2,
		&savedPllControl2, "PLL_CTRL2");
	if (status != 0)
		return status;

	if (!masked_value_matches(savedGlobalClock, RT5650_SYSCLK_SOURCE_MASK,
			RT5650_SYSCLK_PLL1)
		|| savedPllControl1 != RT5650_LATER_PLL_CTRL1
		|| savedPllControl2 != RT5650_LATER_PLL_CTRL2) {
		fprintf(stderr,
			"unexpected saved PLL state: clock=0x%04x pll1=0x%04x "
			"pll2=0x%04x\n", savedGlobalClock, savedPllControl1,
			savedPllControl2);
		return EBUSY;
	}

	changeAttempted = true;
	status = select_system_clock(fd, address, savedGlobalClock,
		RT5650_SYSCLK_MCLK);
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}
	status = write_and_verify_register(fd, address, RT5650_PLL_CTRL1,
		RT5650_R52_PLL_CTRL1, "PLL_CTRL1 diagnostic");
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}
	status = write_and_verify_register(fd, address, RT5650_PLL_CTRL2,
		RT5650_R52_PLL_CTRL2, "PLL_CTRL2 diagnostic");
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}
	operationStatus = snooze(RT5650_PLL_SETTLE_US);
	if (operationStatus != B_OK) {
		goto restore;
	}
	status = write_and_verify_register(fd, address, RT5650_GLB_CLK,
		savedGlobalClock, "GLB_CLK diagnostic");
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}

	printf("TERRA_R52_PLL_ENABLED pll1=0x%04x pll2=0x%04x hold_us=%u\n",
		RT5650_R52_PLL_CTRL1, RT5650_R52_PLL_CTRL2,
		RT5650_DIAGNOSTIC_HOLD_US);
	fflush(stdout);

	operationStatus = snooze(RT5650_DIAGNOSTIC_HOLD_US);
	if (operationStatus != B_OK) {
		fprintf(stderr, "diagnostic hold interrupted: %s (%d)\n",
			strerror(operationStatus), operationStatus);
	}

restore:
	if (!changeAttempted)
		return operationStatus;

	restoreStatus = restore_pll_registers(fd, address, savedGlobalClock,
		savedPllControl1, savedPllControl2);
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


static int
pulse_bclk_pll(int fd, i2c_addr address)
{
	uint16_t diagnosticGlobalClock;
	uint16_t diagnosticInputClock;
	uint16_t savedGlobalClock;
	uint16_t savedPllControl1;
	uint16_t savedPllControl2;
	int operationStatus = 0;
	int restoreStatus;
	int status;
	bool changeAttempted = false;

	status = read_required_register(fd, address, RT5650_GLB_CLK,
		&savedGlobalClock, "GLB_CLK");
	if (status != 0)
		return status;
	status = read_required_register(fd, address, RT5650_PLL_CTRL1,
		&savedPllControl1, "PLL_CTRL1");
	if (status != 0)
		return status;
	status = read_required_register(fd, address, RT5650_PLL_CTRL2,
		&savedPllControl2, "PLL_CTRL2");
	if (status != 0)
		return status;

	if (!masked_value_matches(savedGlobalClock, RT5650_SYSCLK_SOURCE_MASK,
			RT5650_SYSCLK_PLL1)
		|| !masked_value_matches(savedGlobalClock,
			RT5650_PLL_INPUT_SOURCE_MASK, RT5650_PLL_INPUT_MCLK)
		|| savedPllControl1 != RT5650_LATER_PLL_CTRL1
		|| savedPllControl2 != RT5650_LATER_PLL_CTRL2) {
		fprintf(stderr,
			"unexpected saved PLL state: clock=0x%04x pll1=0x%04x "
			"pll2=0x%04x\n", savedGlobalClock, savedPllControl1,
			savedPllControl2);
		return EBUSY;
	}

	changeAttempted = true;
	/*
	    Keep the codec core on MCLK while PLL1 acquires BCLK1. Selecting
	    BCLK1 and PLL1 as the system clock in one write leaves no lock
	    interval and does not match the two-stage clock transition used by
	    the Linux codec driver.
	*/
	diagnosticInputClock = static_cast<uint16_t>(
		(savedGlobalClock
			& ~(RT5650_SYSCLK_SOURCE_MASK | RT5650_PLL_INPUT_SOURCE_MASK))
		| RT5650_SYSCLK_MCLK | RT5650_PLL_INPUT_BCLK1);
	status = write_and_verify_register(fd, address, RT5650_GLB_CLK,
		diagnosticInputClock, "GLB_CLK BCLK input");
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}
	status = write_and_verify_register(fd, address, RT5650_PLL_CTRL1,
		RT5650_BCLK_PLL_CTRL1, "PLL_CTRL1 BCLK diagnostic");
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}
	status = write_and_verify_register(fd, address, RT5650_PLL_CTRL2,
		RT5650_BCLK_PLL_CTRL2, "PLL_CTRL2 BCLK diagnostic");
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}
	operationStatus = snooze(RT5650_PLL_SETTLE_US);
	if (operationStatus != B_OK) {
		goto restore;
	}

	diagnosticGlobalClock = static_cast<uint16_t>(
		(diagnosticInputClock & ~RT5650_SYSCLK_SOURCE_MASK)
		| RT5650_SYSCLK_PLL1);
	status = write_and_verify_register(fd, address, RT5650_GLB_CLK,
		diagnosticGlobalClock, "GLB_CLK BCLK diagnostic");
	if (status != 0) {
		operationStatus = status;
		goto restore;
	}

	printf("TERRA_BCLK_PLL_ENABLED clock=0x%04x pll1=0x%04x "
		"pll2=0x%04x hold_us=%u\n", diagnosticGlobalClock,
		RT5650_BCLK_PLL_CTRL1, RT5650_BCLK_PLL_CTRL2,
		RT5650_DIAGNOSTIC_HOLD_US);
	fflush(stdout);

	operationStatus = snooze(RT5650_DIAGNOSTIC_HOLD_US);
	if (operationStatus != B_OK) {
		fprintf(stderr, "diagnostic hold interrupted: %s (%d)\n",
			strerror(operationStatus), operationStatus);
	}

restore:
	if (!changeAttempted)
		return operationStatus;

	restoreStatus = restore_pll_registers(fd, address, savedGlobalClock,
		savedPllControl1, savedPllControl2);
	if (operationStatus != 0)
		return operationStatus;
	return restoreStatus;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main(int argc, char** argv)
{
	const char* busPath = "/dev/bus/i2c/1/bus_raw";
	const i2c_addr address = 0x1a;
	bool useBclk = false;
	int closeStatus;
	int fd;
	int status;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	if (argc == 2 && strcmp(argv[1], "--bclk") == 0)
		useBclk = true;
	else if (argc != 1) {
		fprintf(stderr, "usage: %s [--bclk]\n", argv[0]);
		return 1;
	}

	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		status = errno;
		fprintf(stderr, "%s open failed: %s (%d)\n", busPath,
			strerror(status), status);
		return 1;
	}

	status = confirm_active_playback(fd, address);
	if (status == 0 && useBclk)
		status = pulse_bclk_pll(fd, address);
	else if (status == 0)
		status = pulse_r52_pll(fd, address);

	closeStatus = close(fd);
	if (closeStatus != 0 && status == 0) {
		status = errno;
		fprintf(stderr, "%s close failed: %s (%d)\n", busPath,
			strerror(status), status);
	}

	if (status != 0)
		return 1;

	printf("%s\n", useBclk
		? "TERRA_BCLK_PLL_COMPLETE" : "TERRA_R52_PLL_COMPLETE");
	return 0;
}

/* end of terra_rt5650_r52_pll.cpp */
