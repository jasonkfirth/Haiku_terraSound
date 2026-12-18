/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_rt5650_setup.cpp

    Purpose:

        Program and inspect the Asus C202S RT5650 codec through Haiku's raw
        I2C bus device during sound bring-up.

    Responsibilities:

        - confirm the RT5650 device ID at the known Terra I2C address
        - perform guarded 16-bit RT5650 register reads and writes
        - apply Linux/ChromeOS-derived AIF1, TDM, ASRC, clock, and speaker
          route setup
        - print every register transition so experiments can be documented

    This file intentionally does NOT contain:

        - Intel SST firmware loading
        - SST IPC or stream allocation
        - Haiku kernel driver attachment logic
        - headset jack/button policy
*/

#include <OS.h>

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
    The C202S RT5650 has repeatedly been confirmed on:

        /dev/bus/i2c/1/bus_raw, address 0x1a

    Haiku's private I2C ioctl ABI uses an 8-bit command buffer for the codec
    register address and a two-byte big-endian data buffer for register data.
    The constants are mirrored here so this helper can be built on the target
    without installing private kernel headers.
*/

typedef uint16_t i2c_addr;

enum {
	I2C_OP_READ = 0,
	I2C_OP_READ_STOP = 1,
	I2C_OP_WRITE = 2,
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
/* RT5650 register constants                                                 */
/* ------------------------------------------------------------------------- */

/*
    These values come from Linux's rt5645/rt5650 codec driver and the
    cht_bsw_rt5645 Cherry Trail/Braswell machine driver.

    The Linux machine setup for Terra-class RT5650 hardware is:

        codec DAI:  rt5645-aif1
        CPU DAI:    ssp2-port
        format:     DSP_B, inverted bit clock, codec clock slave
        TDM:        4 slots, 24-bit slot width, TX/RX mask 0x0f
        rate:       48 kHz, stereo, S24_LE
        PLL:        19.2 MHz platform MCLK to 24.576 MHz PLL1
*/

enum {
	RT5645_SPK_VOL = 0x01,
	RT5645_HP_VOL = 0x02,
	RT5645_SPK_FUNC_LIM = 0x14,
	RT5645_DAC1_DIG_VOL = 0x19,
	RT5645_AD_DA_MIXER = 0x29,
	RT5645_STO_DAC_MIXER = 0x2a,
	RT5650_A_DAC_SOUR = 0x2d,
	RT5645_HPOMIXL_CTRL = 0x40,
	RT5645_HPOMIXR_CTRL = 0x42,
	RT5645_HPO_MIXER = 0x45,
	RT5645_SPK_L_MIXER = 0x46,
	RT5645_SPK_R_MIXER = 0x47,
	RT5645_SPO_MIXER = 0x48,
	RT5645_SPO_CLSD_RATIO = 0x4a,
	RT5645_PWR_DIG1 = 0x61,
	RT5645_PWR_DIG2 = 0x62,
	RT5645_PWR_ANLG1 = 0x63,
	RT5645_PWR_ANLG2 = 0x64,
	RT5645_PWR_MIXER = 0x65,
	RT5645_PWR_VOL = 0x66,
	RT5645_I2S1_SDP = 0x70,
	RT5645_ADDA_CLK1 = 0x73,
	RT5645_TDM_CTRL_1 = 0x77,
	RT5645_TDM_CTRL_2 = 0x78,
	RT5650_TDM_CTRL_4 = 0x7a,
	RT5645_GLB_CLK = 0x80,
	RT5645_PLL_CTRL1 = 0x81,
	RT5645_PLL_CTRL2 = 0x82,
	RT5645_ASRC_1 = 0x83,
	RT5645_ASRC_2 = 0x84,
	RT5645_ASRC_4 = 0x8a,
	RT5645_CLSD_OC_CTRL = 0x8c,
	RT5645_CLSD_OUTPUT_MODE = 0x8d,
	RT5645_DEPOP_M1 = 0x8e,
	RT5645_DEPOP_M2 = 0x8f,
	RT5645_DEPOP_M3 = 0x90,
	RT5645_CHARGE_PUMP = 0x91,
	RT5645_PV_DET_SPK_GAIN = 0x92,
	RT5645_CLSD_OUT_CTRL = 0xa0,
	RT5645_EQ_CTRL2 = 0xb1,
	RT5645_SV_ZCD1 = 0xd9,
	RT5645_SV_ZCD2 = 0xda,
	RT5650_PRIV_VENDOR = 0xf6,
	RT5645_GEN_CTRL3 = 0xfc,
	RT5650_IL_CMD3 = 0xdd,
	RT5645_VENDOR_ID = 0xfd,
	RT5645_VENDOR_ID1 = 0xfe,
	RT5645_VENDOR_ID2 = 0xff,
	RT5650_DEVICE_ID = 0x6419
};


/* ------------------------------------------------------------------------- */
/* Register names for readable logs                                          */
/* ------------------------------------------------------------------------- */

struct register_name {
	uint8_t reg;
	const char* name;
};

static const register_name kRegisterNames[] = {
	{ RT5645_SPK_VOL, "SPK_VOL" },
	{ RT5645_HP_VOL, "HP_VOL" },
	{ RT5645_SPK_FUNC_LIM, "SPK_FUNC_LIM" },
	{ RT5645_DAC1_DIG_VOL, "DAC1_DIG_VOL" },
	{ RT5645_AD_DA_MIXER, "AD_DA_MIXER" },
	{ RT5645_STO_DAC_MIXER, "STO_DAC_MIXER" },
	{ RT5650_A_DAC_SOUR, "A_DAC_SOUR" },
	{ RT5645_HPOMIXL_CTRL, "HPOMIXL_CTRL" },
	{ RT5645_HPOMIXR_CTRL, "HPOMIXR_CTRL" },
	{ RT5645_HPO_MIXER, "HPO_MIXER" },
	{ RT5645_SPK_L_MIXER, "SPK_L_MIXER" },
	{ RT5645_SPK_R_MIXER, "SPK_R_MIXER" },
	{ RT5645_SPO_MIXER, "SPO_MIXER" },
	{ RT5645_SPO_CLSD_RATIO, "SPO_CLSD_RATIO" },
	{ RT5645_PWR_DIG1, "PWR_DIG1" },
	{ RT5645_PWR_DIG2, "PWR_DIG2" },
	{ RT5645_PWR_ANLG1, "PWR_ANLG1" },
	{ RT5645_PWR_ANLG2, "PWR_ANLG2" },
	{ RT5645_PWR_MIXER, "PWR_MIXER" },
	{ RT5645_PWR_VOL, "PWR_VOL" },
	{ RT5645_I2S1_SDP, "I2S1_SDP" },
	{ RT5645_ADDA_CLK1, "ADDA_CLK1" },
	{ RT5645_TDM_CTRL_1, "TDM_CTRL_1" },
	{ RT5645_TDM_CTRL_2, "TDM_CTRL_2" },
	{ RT5650_TDM_CTRL_4, "TDM_CTRL_4" },
	{ RT5645_GLB_CLK, "GLB_CLK" },
	{ RT5645_PLL_CTRL1, "PLL_CTRL1" },
	{ RT5645_PLL_CTRL2, "PLL_CTRL2" },
	{ RT5645_ASRC_1, "ASRC_1" },
	{ RT5645_ASRC_2, "ASRC_2" },
	{ RT5645_ASRC_4, "ASRC_4" },
	{ RT5645_CLSD_OC_CTRL, "CLSD_OC_CTRL" },
	{ RT5645_CLSD_OUTPUT_MODE, "CLSD_OUTPUT_MODE" },
	{ RT5645_DEPOP_M1, "DEPOP_M1" },
	{ RT5645_DEPOP_M2, "DEPOP_M2" },
	{ RT5645_DEPOP_M3, "DEPOP_M3" },
	{ RT5645_CHARGE_PUMP, "CHARGE_PUMP" },
	{ RT5645_PV_DET_SPK_GAIN, "PV_DET_SPK_GAIN" },
	{ RT5645_CLSD_OUT_CTRL, "CLSD_OUT_CTRL" },
	{ RT5645_EQ_CTRL2, "EQ_CTRL2" },
	{ RT5645_SV_ZCD1, "SV_ZCD1" },
	{ RT5645_SV_ZCD2, "SV_ZCD2" },
	{ RT5650_PRIV_VENDOR, "RT5650_PRIV_VENDOR" },
	{ RT5645_GEN_CTRL3, "GEN_CTRL3" },
	{ RT5650_IL_CMD3, "RT5650_IL_CMD3" },
	{ RT5645_VENDOR_ID, "VENDOR_ID" },
	{ RT5645_VENDOR_ID1, "VENDOR_ID1" },
	{ RT5645_VENDOR_ID2, "VENDOR_ID2" }
};

static const uint8_t kDumpRegisters[] = {
	RT5645_SPK_VOL,
	RT5645_HP_VOL,
	RT5645_SPK_FUNC_LIM,
	RT5645_DAC1_DIG_VOL,
	RT5645_AD_DA_MIXER,
	RT5645_STO_DAC_MIXER,
	RT5650_A_DAC_SOUR,
	RT5645_HPOMIXL_CTRL,
	RT5645_HPOMIXR_CTRL,
	RT5645_HPO_MIXER,
	RT5645_SPK_L_MIXER,
	RT5645_SPK_R_MIXER,
	RT5645_SPO_MIXER,
	RT5645_SPO_CLSD_RATIO,
	RT5645_PWR_DIG1,
	RT5645_PWR_DIG2,
	RT5645_PWR_ANLG1,
	RT5645_PWR_ANLG2,
	RT5645_PWR_MIXER,
	RT5645_PWR_VOL,
	RT5645_I2S1_SDP,
	RT5645_ADDA_CLK1,
	RT5645_TDM_CTRL_1,
	RT5645_TDM_CTRL_2,
	RT5650_TDM_CTRL_4,
	RT5645_GLB_CLK,
	RT5645_PLL_CTRL1,
	RT5645_PLL_CTRL2,
	RT5645_ASRC_1,
	RT5645_ASRC_2,
	RT5645_ASRC_4,
	/*
	    Linux leaves these class-D protection and output-mode registers at
	    their silicon defaults. Reading them is nevertheless useful when the
	    public DAPM route is correct but the physical speakers remain silent.
	*/
	RT5645_CLSD_OC_CTRL,
	RT5645_CLSD_OUTPUT_MODE,
	RT5645_DEPOP_M1,
	RT5645_DEPOP_M2,
	RT5645_DEPOP_M3,
	RT5645_CHARGE_PUMP,
	RT5645_PV_DET_SPK_GAIN,
	RT5645_CLSD_OUT_CTRL,
	RT5645_EQ_CTRL2,
	RT5645_SV_ZCD1,
	RT5645_SV_ZCD2,
	RT5650_PRIV_VENDOR,
	RT5645_GEN_CTRL3,
	RT5650_IL_CMD3,
	RT5645_VENDOR_ID,
	RT5645_VENDOR_ID1,
	RT5645_VENDOR_ID2
};


/* ------------------------------------------------------------------------- */
/* Register access                                                           */
/* ------------------------------------------------------------------------- */

static const char*
register_label(uint8_t reg)
{
	for (size_t i = 0; i < sizeof(kRegisterNames) / sizeof(kRegisterNames[0]);
			i++) {
		if (kRegisterNames[i].reg == reg)
			return kRegisterNames[i].name;
	}

	return "unknown";
}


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


static int
write_codec_register(int fd, i2c_addr address, uint8_t reg, uint16_t value)
{
	uint8_t buffer[2];
	i2c_ioctl_exec exec;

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
checked_write(int fd, i2c_addr address, uint8_t reg, uint16_t value,
	const char* reason)
{
	uint16_t before = 0;
	uint16_t after = 0;
	int status;

	status = read_codec_register(fd, address, reg, &before);
	if (status != 0) {
		printf("%-30s reg 0x%02x (%s): read-before failed: %s (%d)\n",
			reason, reg, register_label(reg), strerror(status), status);
		return status;
	}

	status = write_codec_register(fd, address, reg, value);
	if (status != 0) {
		printf("%-30s reg 0x%02x (%s): write failed: %s (%d)\n",
			reason, reg, register_label(reg), strerror(status), status);
		return status;
	}

	status = read_codec_register(fd, address, reg, &after);
	if (status != 0) {
		printf("%-30s reg 0x%02x (%s): read-after failed: %s (%d)\n",
			reason, reg, register_label(reg), strerror(status), status);
		return status;
	}

	printf("%-30s reg 0x%02x (%s): 0x%04x -> 0x%04x\n",
		reason, reg, register_label(reg), before, after);
	return 0;
}


static int
checked_update(int fd, i2c_addr address, uint8_t reg, uint16_t mask,
	uint16_t value, const char* reason)
{
	uint16_t before = 0;
	uint16_t after = 0;
	uint16_t next;
	int status;

	status = read_codec_register(fd, address, reg, &before);
	if (status != 0) {
		printf("%-30s reg 0x%02x (%s): read-before failed: %s (%d)\n",
			reason, reg, register_label(reg), strerror(status), status);
		return status;
	}

	next = (before & ~mask) | (value & mask);
	status = write_codec_register(fd, address, reg, next);
	if (status != 0) {
		printf("%-30s reg 0x%02x (%s): write failed: %s (%d)\n",
			reason, reg, register_label(reg), strerror(status), status);
		return status;
	}

	status = read_codec_register(fd, address, reg, &after);
	if (status != 0) {
		printf("%-30s reg 0x%02x (%s): read-after failed: %s (%d)\n",
			reason, reg, register_label(reg), strerror(status), status);
		return status;
	}

	printf("%-30s reg 0x%02x (%s): 0x%04x -> 0x%04x mask=0x%04x\n",
		reason, reg, register_label(reg), before, after, mask);
	return 0;
}


/* ------------------------------------------------------------------------- */
/* Linux/ChromeOS-derived codec setup                                        */
/* ------------------------------------------------------------------------- */

static int
apply_common_rt5650_init(int fd, i2c_addr address)
{
	int status;

	status = checked_write(fd, address, RT5650_PRIV_VENDOR, 0x0100,
		"rt5650 init f6");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_PWR_ANLG1, 0x0002,
		"rt5650 init anlg1");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5650_IL_CMD3, 0x6728,
		"rt5650 init ilcmd3");
	if (status != 0)
		return status;

	return checked_write(fd, address, RT5645_ASRC_4, 0x0120,
		"common init asrc4");
}


static int
apply_aif1_tdm_setup(int fd, i2c_addr address)
{
	int status;

	/*
	    ChromeOS selects clk_i2s1_asrc for the stereo DAC, mono DAC L/R, and
	    stereo ADC filters. The register value is what Linux's
	    rt5645_sel_asrc_clk_src(..., RT5645_CLK_SEL_I2S1_ASRC) produces for
	    that filter mask.
	*/
	status = checked_update(fd, address, RT5645_ASRC_2, 0xffff, 0x1111,
		"select i2s1 asrc");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_ASRC_1, 0x0f08, 0x0f08,
		"enable playback asrc");
	if (status != 0)
		return status;

	/*
	    Linux set_fmt for RT5650 AIF1 with DSP_B, inverted bit clock, and
	    codec slave updates the master, polarity, and data-format fields.
	    Linux hw_params then sets the RT5650-specific 24-bit length field at
	    bits 5:4.
	*/
	status = checked_update(fd, address, RT5645_I2S1_SDP, 0x8133, 0x8123,
		"aif1 dsp_b slave");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_TDM_CTRL_1, 0x8ff0, 0x85a0,
		"tdm 4x24");
	if (status != 0)
		return status;

	return checked_update(fd, address, RT5645_ADDA_CLK1, 0x7000, 0x1000,
		"adda prediv 2");
}


static int
apply_pll1_from_mclk(int fd, i2c_addr address)
{
	int status;

	/*
	    The Linux rl6231 preset table maps 19.2 MHz MCLK to 24.576 MHz PLL1
	    using m=3, n=30, k=3, no bypass. rt5645_set_dai_pll writes:

	        PLL_CTRL1 = (n << 7) | k = 0x0f03
	        PLL_CTRL2 = (m << 12)    = 0x3000
	*/
	status = checked_update(fd, address, RT5645_GLB_CLK, 0x3800, 0x0000,
		"pll1 source mclk");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_PLL_CTRL1, 0x0f03,
		"pll1 n/k");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_PLL_CTRL2, 0x3000,
		"pll1 m");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_PWR_ANLG2, 0x0200, 0x0200,
		"power pll1");
	if (status != 0)
		return status;

	return checked_update(fd, address, RT5645_GLB_CLK, 0xc000, 0x4000,
		"sysclk pll1");
}


static int
apply_rcclk_sysclk(int fd, i2c_addr address)
{
	return checked_update(fd, address, RT5645_GLB_CLK, 0xc000, 0x8000,
		"sysclk rcclk");
}


static int
apply_speaker_path(int fd, i2c_addr address)
{
	int status;

	/*
	    Bias sequencing mirrors the stable part of Linux set_bias_level().
	    VREF and bandgap come up first, then the fast VREF bits after the
	    same 10 ms settling delay used by the Linux driver.
	*/
	status = checked_update(fd, address, RT5645_PWR_ANLG1, 0xa810, 0xa810,
		"bias vref/bg");
	if (status != 0)
		return status;

	snooze(10000);

	status = checked_update(fd, address, RT5645_PWR_ANLG1, 0x4008, 0x4008,
		"bias fast vref");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_PWR_DIG1, 0x9b01, 0x9b01,
		"power dac/i2s/classd");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_PWR_DIG2, 0x1e00, 0x1e00,
		"power dac filters");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_PWR_MIXER, 0x3002, 0x3002,
		"power spk mixers");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_PWR_VOL, 0xc000, 0xc000,
		"power spk volumes");
	if (status != 0)
		return status;

	/*
	    Most RT5650 mixer controls are active-low mute bits. Clearing these
	    bits opens the left/right DAC1 route through both the SPK mixer volume
	    path and the final SPOL/SPOR mixer. Volume fields are preserved.
	*/
	status = checked_update(fd, address, RT5645_SPK_VOL, 0xc0c0, 0x0000,
		"unmute spk volume");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_STO_DAC_MIXER, 0x4040, 0x0000,
		"route stereo dac");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_SPK_L_MIXER, 0x0002, 0x0000,
		"route spk mix l");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_SPK_R_MIXER, 0x0002, 0x0000,
		"route spk mix r");
	if (status != 0)
		return status;

	return checked_update(fd, address, RT5645_SPO_MIXER, 0xa005, 0x0000,
		"route spo mix");
}


static int
apply_headphone_path(int fd, i2c_addr address)
{
	int status;

	/*
	    The C202 loopback test uses the physical headphone jack. Linux routes
	    that path through:

	        DAC L1/R1 -> HPOVOL MIXL/R -> HPOVOL -> HPO MIX -> HP amp

	    The RT5650 headphone amp also needs its charge-pump/depop sequence.
	    Private-register writes from Linux's regmap cache are intentionally
	    skipped here until the RT5650 private-register access protocol is
	    implemented; the public depop, charge-pump, mixer, and power writes
	    are enough to test whether the main jack path is alive.
	*/

	status = checked_update(fd, address, RT5645_PWR_VOL, 0x0c00, 0x0c00,
		"power hp volumes");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_PWR_MIXER, 0x00c2, 0x00c2,
		"power hp mixers");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_HP_VOL, 0xc0c0, 0x0000,
		"unmute hp volume");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_HPOMIXL_CTRL, 0x0001, 0x0000,
		"route hpvol mix l");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_HPOMIXR_CTRL, 0x0001, 0x0000,
		"route hpvol mix r");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_HPO_MIXER, 0x6000, 0x0000,
		"route hpo mix");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_DEPOP_M2, 0x3100,
		"hp depop m2");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_CHARGE_PUMP, 0x0e06,
		"hp charge pump");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_DEPOP_M1, 0x000d,
		"hp depop m1");
	if (status != 0)
		return status;

	snooze(20000);

	status = checked_update(fd, address, RT5645_DEPOP_M1, 0x0010, 0x0010,
		"hp capless output");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_DEPOP_M3, 0x0737,
		"hp depop m3");
	if (status != 0)
		return status;

	status = checked_write(fd, address, RT5645_DEPOP_M2, 0x1140,
		"hp depop run");
	if (status != 0)
		return status;

	status = checked_update(fd, address, RT5645_PWR_ANLG1, 0x00c0, 0x00c0,
		"power hp amp");
	if (status != 0)
		return status;

	snooze(90000);
	return 0;
}


static int
apply_playback_setup(int fd, i2c_addr address, bool useMclkPll)
{
	int status;

	status = apply_common_rt5650_init(fd, address);
	if (status != 0)
		return status;

	status = apply_aif1_tdm_setup(fd, address);
	if (status != 0)
		return status;

	if (useMclkPll)
		status = apply_pll1_from_mclk(fd, address);
	else
		status = apply_rcclk_sysclk(fd, address);
	if (status != 0)
		return status;

	status = apply_speaker_path(fd, address);
	if (status != 0)
		return status;

	return apply_headphone_path(fd, address);
}


/* ------------------------------------------------------------------------- */
/* Diagnostics and argument handling                                         */
/* ------------------------------------------------------------------------- */

static void
dump_selected_registers(int fd, i2c_addr address, const char* title)
{
	uint16_t value;

	printf("%s\n", title);
	for (size_t i = 0; i < sizeof(kDumpRegisters) / sizeof(kDumpRegisters[0]);
			i++) {
		int status = read_codec_register(fd, address, kDumpRegisters[i],
			&value);
		if (status != 0) {
			printf("  0x%02x %-18s read failed: %s (%d)\n",
				kDumpRegisters[i], register_label(kDumpRegisters[i]),
				strerror(status), status);
			continue;
		}

		printf("  0x%02x %-18s 0x%04x\n",
			kDumpRegisters[i], register_label(kDumpRegisters[i]), value);
	}
}


static bool
parse_u16(const char* text, uint16_t* value)
{
	char* end;
	unsigned long parsed;

	if (text == NULL || value == NULL)
		return false;

	errno = 0;
	parsed = strtoul(text, &end, 0);
	if (errno != 0 || end == text || *end != '\0' || parsed > 0xffff)
		return false;

	*value = static_cast<uint16_t>(parsed);
	return true;
}


static void
print_usage(const char* program)
{
	printf("usage: %s [--bus path] [--address 0x1a] [mode]\n", program);
	printf("modes:\n");
	printf("  --dump             read key RT5650 registers only\n");
	printf("  --setup-pll-mclk   Linux-like playback setup using 19.2 MHz MCLK\n");
	printf("  --setup-rcclk      unsafe RC clock fallback, refused by default\n");
	printf("  --unsafe-allow-rcclk\n");
	printf("                     allow the known hard-lock-prone RC clock path\n");
}


int
main(int argc, char** argv)
{
	const char* busPath = "/dev/bus/i2c/1/bus_raw";
	i2c_addr address = 0x1a;
	bool doSetup = false;
	bool useMclkPll = true;
	bool allowUnsafeRcclk = false;
	uint16_t parsedAddress;
	uint16_t vendor1 = 0;
	uint16_t deviceId = 0;
	int fd;
	int status;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--bus") == 0) {
			if (i + 1 >= argc) {
				print_usage(argv[0]);
				return 1;
			}
			busPath = argv[++i];
		} else if (strcmp(argv[i], "--address") == 0) {
			if (i + 1 >= argc || !parse_u16(argv[i + 1], &parsedAddress)) {
				print_usage(argv[0]);
				return 1;
			}
			i++;
			address = parsedAddress;
		} else if (strcmp(argv[i], "--dump") == 0) {
			doSetup = false;
		} else if (strcmp(argv[i], "--setup-pll-mclk") == 0) {
			doSetup = true;
			useMclkPll = true;
		} else if (strcmp(argv[i], "--setup-rcclk") == 0) {
			doSetup = true;
			useMclkPll = false;
		} else if (strcmp(argv[i], "--unsafe-allow-rcclk") == 0) {
			allowUnsafeRcclk = true;
		} else {
			print_usage(argv[0]);
			return 1;
		}
	}

	printf("Terra RT5650 setup helper\n");
	printf("Opening %s, address 0x%02x\n", busPath, address);

	fd = open(busPath, O_RDWR);
	if (fd < 0) {
		printf("open failed: %s (%d)\n", strerror(errno), errno);
		return 1;
	}

	status = read_codec_register(fd, address, RT5645_VENDOR_ID1, &vendor1);
	if (status != 0) {
		printf("vendor1 read failed: %s (%d)\n", strerror(status), status);
		close(fd);
		return 1;
	}

	status = read_codec_register(fd, address, RT5645_VENDOR_ID2, &deviceId);
	if (status != 0) {
		printf("device-id read failed: %s (%d)\n", strerror(status), status);
		close(fd);
		return 1;
	}

	printf("vendor_id1=0x%04x device_id=0x%04x\n", vendor1, deviceId);
	if (vendor1 != 0x10ec || deviceId != RT5650_DEVICE_ID) {
		printf("unexpected codec identity, refusing setup writes\n");
		dump_selected_registers(fd, address, "Register snapshot:");
		close(fd);
		return doSetup ? 1 : 0;
	}

	if (doSetup && !useMclkPll && !allowUnsafeRcclk) {
		printf("refusing --setup-rcclk without --unsafe-allow-rcclk\n");
		printf("reason: this path hard-locked the C202 during audio bring-up\n");
		dump_selected_registers(fd, address, "Register snapshot:");
		close(fd);
		return 2;
	}

	dump_selected_registers(fd, address, "Before:");

	if (doSetup) {
		printf("Applying playback setup with %s\n",
			useMclkPll ? "PLL1 from 19.2 MHz MCLK" : "RCCLK fallback");
		status = apply_playback_setup(fd, address, useMclkPll);
		if (status != 0) {
			printf("setup failed: %s (%d)\n", strerror(status), status);
			close(fd);
			return 1;
		}
		dump_selected_registers(fd, address, "After:");
	}

	close(fd);
	return 0;
}

/* end of terra_rt5650_setup.cpp */
