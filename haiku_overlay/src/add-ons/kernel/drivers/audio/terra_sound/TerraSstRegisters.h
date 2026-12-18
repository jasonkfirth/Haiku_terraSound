/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSstRegisters.h

    Purpose:

        Name the Intel SST/LPE register offsets and firmware-loader constants
        used by the Asus C202S internal audio path.

    Responsibilities:

        - keep Linux-derived SST register names in one place
        - document the Cherry Trail/Braswell LPE memory layout
        - describe the firmware copy targets before write code is enabled

    This file intentionally does NOT contain:

        - MMIO read or write helpers
        - firmware parsing logic
        - DSP reset/start side effects
        - MMIO access or interrupt-handler implementation
*/


#ifndef TERRA_SST_REGISTERS_H
#define TERRA_SST_REGISTERS_H


/* ------------------------------------------------------------------------- */
/* ACPI resources and LPE sub-blocks                                         */
/* ------------------------------------------------------------------------- */

/*
    Haiku's ACPI resource probe reports the first LPEA memory resource at
    0x91000000. Linux treats that resource as the host view of the Intel Atom
    SST/LPE address space and then maps functional blocks at fixed offsets.

    The LPE firmware itself uses a different DSP view for some addresses. The
    DSP-view constants below are kept separate from host physical addresses so
    the loader does not accidentally write host addresses into firmware data.
*/

#define TERRA_SST_LPE_HOST_BASE 0x91000000
#define TERRA_SST_LPE_HOST_SIZE 0x00200000

#define TERRA_SST_DMA0_OFFSET 0x00098000
#define TERRA_SST_DMA1_OFFSET 0x0009c000
#define TERRA_SST_SSP2_OFFSET 0x000a2000
#define TERRA_SST_SSP2_SIZE 0x00001000
#define TERRA_SST_IRAM_OFFSET 0x000c0000
#define TERRA_SST_IRAM_SIZE 0x00014000
#define TERRA_SST_DRAM_OFFSET 0x00100000
#define TERRA_SST_DRAM_SIZE 0x00028000
#define TERRA_SST_SHIM_OFFSET 0x00140000
#define TERRA_SST_SHIM_SIZE 0x00000100
#define TERRA_SST_MBOX_OFFSET 0x00144000
#define TERRA_SST_MBOX_SIZE 0x00001000
#define TERRA_SST_MBOX_SEND_OFFSET 0x00000000
#define TERRA_SST_MBOX_RECV_OFFSET 0x00000400

#define TERRA_SST_DDR_HOST_BASE 0x20000000
/* Terra coreboot publishes two MiB for LPE firmware resource 0xa8. */
#define TERRA_SST_DDR_HOST_SIZE 0x00200000

#define TERRA_SST_IRAM_DSP_BASE 0xff2c0000
#define TERRA_SST_DRAM_DSP_BASE 0xff300000
#define TERRA_SST_DDR_DSP_BASE 0xc0000000
#define TERRA_SST_SHIM_DSP_BASE 0xff340000
#define TERRA_SST_MBOX_DSP_BASE 0xff344000
#define TERRA_SST_DMA0_DSP_BASE 0xff298000
#define TERRA_SST_DMA1_DSP_BASE 0xff29c000
#define TERRA_SST_SSP2_DSP_BASE 0xff2a2000


/* ------------------------------------------------------------------------- */
/* Terra platform codec clock                                                */
/* ------------------------------------------------------------------------- */

/*
    Terra's R52 coreboot config selects PMC_PLT_CLK0 as the RT5650 MCLK,
    sources it from the 19.2 MHz crystal, and leaves it on. The PMC page is
    outside the LPE ACPI aperture, so it has its own physical address.

    These constants are for read-only verification. The audio driver does not
    own the PMC and must not change this register.
*/

#define TERRA_BSW_PMC_HOST_BASE 0xfed03000
#define TERRA_BSW_PMC_HOST_SIZE 0x00001000
#define TERRA_BSW_PMC_PLT_CLK_CTL_0 0x60
#define TERRA_BSW_PMC_CLK_SOURCE_MASK 0x00000004
#define TERRA_BSW_PMC_CLK_SOURCE_XTAL 0x00000000
#define TERRA_BSW_PMC_CLK_SOURCE_PLL 0x00000004
#define TERRA_BSW_PMC_CLK_STATE_MASK 0x00000003
#define TERRA_BSW_PMC_CLK_STATE_D3_LPE 0x00000000
#define TERRA_BSW_PMC_CLK_STATE_ON 0x00000001
#define TERRA_BSW_PMC_CLK_STATE_OFF 0x00000002


/* ------------------------------------------------------------------------- */
/* Terra audio GPIO pads                                                     */
/* ------------------------------------------------------------------------- */

/*
    Terra's coreboot table assigns the four external SSP2 signals to native
    function 1 in the Braswell southwest GPIO community. Pad configuration
    registers are sparse: each family contains 15 pad numbers in a 0x400-byte
    block, and each pad uses one pair of 32-bit registers.

    Pads 92, 94, 96, and 97 therefore land at community offsets 0x5c10,
    0x5c20, 0x5c30, and 0x5c38. Relative to the mapped page, those offsets
    are 0xc10, 0xc20, 0xc30, and 0xc38.

    Strago coreboot also programs southwest pad 75, named SATA_GP0, as a
    GPIO output driven high. Pad 75 is family 5, internal pad 0, so its
    register pair is at community offset 0x5800 and mapped-page offset 0x800.
    No matching Linux, ACPI, or EC code changes this pad after firmware. Its
    electrical purpose is not documented, so the driver reports it as board
    state without assuming that it controls the speaker supply.

    The RT5650's MCLK is southeast pad 0, also in native function 1. Its
    register pair is at southeast-community offset 0x4400, or physical
    address 0xfed9c400.

    These constants are for read-only verification. GPIO ownership remains
    with platform firmware.
*/

#define TERRA_BSW_GPIO_SW_AUDIO_HOST_BASE 0xfed85000
#define TERRA_BSW_GPIO_SW_AUDIO_HOST_SIZE 0x00001000
#define TERRA_BSW_GPIO_STRAGO_SATA_GP0_CONF0 0x00000800
#define TERRA_BSW_GPIO_SSP2_CLK_CONF0 0x00000c10
#define TERRA_BSW_GPIO_SSP2_RXD_CONF0 0x00000c20
#define TERRA_BSW_GPIO_SSP2_FS_CONF0 0x00000c30
#define TERRA_BSW_GPIO_SSP2_TXD_CONF0 0x00000c38
#define TERRA_BSW_GPIO_SE_MCLK_HOST_BASE 0xfed9c000
#define TERRA_BSW_GPIO_SE_MCLK_HOST_SIZE 0x00001000
#define TERRA_BSW_GPIO_MCLK_CONF0 0x00000400
#define TERRA_BSW_GPIO_PAD_CONF1_OFFSET 0x00000004

/*
    PAD_CONF0 bit zero exposes the live pad receiver state and bit one holds
    the GPIO transmit state. They are not configuration. Ignore only those
    two bits when comparing a live register with coreboot.
*/

#define TERRA_BSW_GPIO_PAD_RX_STATE 0x00000001U
#define TERRA_BSW_GPIO_PAD_TX_STATE 0x00000002U
#define TERRA_BSW_GPIO_PAD_CONF0_CONFIG_MASK 0xfffffffcU
#define TERRA_BSW_GPIO_STRAGO_SATA_GP0_CONF0_EXPECTED 0x00008100U
#define TERRA_BSW_GPIO_STRAGO_SATA_GP0_CONF1_EXPECTED 0x05c00000U
#define TERRA_BSW_GPIO_SSP2_CONF0_EXPECTED 0x00010300U
#define TERRA_BSW_GPIO_SSP2_CONF1_EXPECTED 0x05c00000U
#define TERRA_BSW_GPIO_SSP2_TXD_CONF1_EXPECTED 0x05c00020U
#define TERRA_BSW_GPIO_MCLK_CONF0_EXPECTED 0x00010300U
#define TERRA_BSW_GPIO_MCLK_CONF1_EXPECTED 0x05c00000U


/* ------------------------------------------------------------------------- */
/* SSP controller registers                                                  */
/* ------------------------------------------------------------------------- */

/*
    Intel's Atom SSP2 block follows the PXA-style SSP register layout used by
    the Linux Intel SST driver. These offsets cover configuration and status
    only. In particular, the diagnostic path must not read SSDR at offset
    0x10 because that is the receive/transmit FIFO data register.

    SSSR is safe to read. Its sticky status bits are cleared by writes, not by
    reads, so a report does not acknowledge or alter controller state.
*/

#define TERRA_SST_SSP_SSCR0 0x00
#define TERRA_SST_SSP_SSCR1 0x04
#define TERRA_SST_SSP_SSSR 0x08
#define TERRA_SST_SSP_SSPSP 0x2c
#define TERRA_SST_SSP_SSTSA 0x30
#define TERRA_SST_SSP_SSRSA 0x34
#define TERRA_SST_SSP_SSACD 0x3c


/* ------------------------------------------------------------------------- */
/* SHIM registers                                                            */
/* ------------------------------------------------------------------------- */

/*
    The SHIM CSR controls the DSP reset and run-stall state. Linux's
    intel_sst_reset_dsp_mrfld() and sst_start_mrfld() both operate on this
    64-bit register at offset 0x00.

    Reset sequence used by Linux:

        csr |= 0x7
        write CSR
        csr &= ~0x1
        write CSR

    Start sequence used by Linux:

        csr |= 0x7
        write CSR
        csr |= XT_SNOOP
        csr &= ~0x5
        write CSR

    The firmware diagnostic path performs these writes only for an explicit
    reset or boot request. Ordinary device opens and reads never touch them.
*/

#define TERRA_SST_SHIM_CSR 0x00
#define TERRA_SST_SHIM_PISR 0x08
#define TERRA_SST_SHIM_PIMR 0x10
#define TERRA_SST_SHIM_ISRX 0x18
#define TERRA_SST_SHIM_ISRD 0x20
#define TERRA_SST_SHIM_IMRX 0x28
#define TERRA_SST_SHIM_IMRD 0x30
#define TERRA_SST_SHIM_IPCX 0x38
#define TERRA_SST_SHIM_IPCD 0x40
#define TERRA_SST_SHIM_ISRSC 0x48
#define TERRA_SST_SHIM_ISRLPESC 0x50
#define TERRA_SST_SHIM_IMRSC 0x58
#define TERRA_SST_SHIM_IMRLPESC 0x60
#define TERRA_SST_SHIM_IPCSC 0x68
#define TERRA_SST_SHIM_IPCLPESC 0x70
#define TERRA_SST_SHIM_CLKCTL 0x78
#define TERRA_SST_SHIM_CSR2 0x80

#define TERRA_SST_CSR_LPE_RESET 0x0000000000000001ULL
#define TERRA_SST_CSR_RESET_VECTOR 0x0000000000000002ULL
#define TERRA_SST_CSR_RUNSTALL 0x0000000000000004ULL
#define TERRA_SST_CSR_XT_SNOOP 0x0000000000000800ULL

#define TERRA_SST_IMRX_LINUX_INIT 0x00000000ffff0038ULL
#define TERRA_SST_IMRX_DIAGNOSTIC_INIT \
	(TERRA_SST_IMRX_LINUX_INIT | TERRA_SST_ISRX_BUSY_INTERRUPT)


/* ------------------------------------------------------------------------- */
/* SST IPC constants                                                         */
/* ------------------------------------------------------------------------- */

/*
    Merrifield/Bay Trail/Cherry Trail SST IPC uses a 64-bit SHIM header.

    Linux builds this header with ipc_header_mrfld. The low 32 bits carry
    the mailbox payload length. The high 32 bits carry message type, task,
    private driver ID, response request, large-message, done, and busy bits.

    The constants below avoid C bitfields because this driver needs the IPC
    layout to stay explicit across compilers.
*/

#define TERRA_SST_IPC_MSG_ID_SHIFT 32
#define TERRA_SST_IPC_TASK_ID_SHIFT 40
#define TERRA_SST_IPC_DRV_ID_SHIFT 44

#define TERRA_SST_IPC_RESPONSE_REQUIRED 0x1000000000000000ULL
#define TERRA_SST_IPC_LARGE 0x2000000000000000ULL
#define TERRA_SST_IPC_DONE 0x4000000000000000ULL
#define TERRA_SST_IPC_BUSY 0x8000000000000000ULL
#define TERRA_SST_IPC_RESULT_SHIFT 56
#define TERRA_SST_IPC_RESULT_MASK 0x0f00000000000000ULL
#define TERRA_SST_IPC_PAYLOAD_LENGTH_MASK 0x00000000ffffffffULL

#define TERRA_SST_ISRX_BUSY_INTERRUPT 0x0000000000000002ULL
#define TERRA_SST_ISRX_DONE_INTERRUPT 0x0000000000000001ULL

#define TERRA_SST_IPC_ACK_SUCCESS 0x00000000
#define TERRA_SST_IPC_CMD 0x01
#define TERRA_SST_IPC_SET_PARAMS 0x02

#define TERRA_SST_IPC_IA_GET_FW_VERSION 0x04
#define TERRA_SST_IPC_IA_ALLOC_STREAM_MRFLD 0x02
#define TERRA_SST_IPC_IA_FREE_STREAM_MRFLD 0x03
#define TERRA_SST_IPC_IA_PAUSE_STREAM_MRFLD 0x04
#define TERRA_SST_IPC_IA_RESUME_STREAM_MRFLD 0x05
#define TERRA_SST_IPC_IA_START_STREAM_MRFLD 0x06
#define TERRA_SST_IPC_IA_DROP_STREAM_MRFLD 0x07
#define TERRA_SST_IPC_IA_FW_INIT_COMPLETE_MRFLD 0x01
#define TERRA_SST_IPC_PERIOD_ELAPSED_MRFLD 0x0a
#define TERRA_SST_IPC_BUFFER_UNDERRUN_MRFLD 0x0b

#define TERRA_SST_SBA_VB_START 85
#define TERRA_SST_SBA_IDLE 14
#define TERRA_SST_SBA_HW_SET_SSP 117
#define TERRA_SST_SBA_SET_SWM 114
#define TERRA_SST_SBA_SET_MEDIA_PATH 119
#define TERRA_SST_SBA_SET_SSP_SLOT_MAP 130
#define TERRA_SST_MMX_SET_GAIN 33

#define TERRA_SST_DSP_DEFAULT_LOCATION_ID 0xffff
#define TERRA_SST_DSP_DEFAULT_MODULE_ID 0xffff

#define TERRA_SST_SWM_ON 3
#define TERRA_SST_SWM_OFF 0
#define TERRA_SST_SWM_IN_MEDIA1 0x90ff
#define TERRA_SST_SWM_IN_PCM0 0x8dff
#define TERRA_SST_SWM_OUT_MEDIA0 0x12ff
#define TERRA_SST_SWM_OUT_CODEC0 0x02ff
#define TERRA_SST_SWM_OUT_CODEC1 0x03ff
#define TERRA_SST_PATH_INDEX_MEDIA1_IN 0x9000
#define TERRA_SST_PATH_INDEX_PCM0_IN 0x8d00
#define TERRA_SST_PATH_INDEX_CODEC_OUT0 0x0200
#define TERRA_SST_GAIN_INSTANCE_ZERO 0x0000
#define TERRA_SST_PATH_ON 1
#define TERRA_SST_PATH_OFF 0
#define TERRA_SST_SST_SWITCH_ON 3
#define TERRA_SST_SST_SWITCH_OFF 0
#define TERRA_SST_GAIN_MODULE_ID 0x0067
#define TERRA_SST_GAIN_UNITY 0
#define TERRA_SST_GAIN_RAMP_DURATION 50

#define TERRA_SST_SSP_CODEC 3
#define TERRA_SST_SSP_SWITCH_ON 3
#define TERRA_SST_SSP_SWITCH_OFF 0
#define TERRA_SST_SSP_BITS_PER_SLOT 24
#define TERRA_SST_SSP_SLOTS 4
#define TERRA_SST_SSP_MODE_PROVIDER 0
#define TERRA_SST_SSP_PCM_MODE_NETWORK 1
#define TERRA_SST_SSP_DUPLEX 0
#define TERRA_SST_SSP_FS_48_KHZ 3
#define TERRA_SST_SSP_FS_ACTIVE_HIGH 1
#define TERRA_SST_SSP_DATA_POLARITY 1
#define TERRA_SST_SSP_MODE_PCM 0

#define TERRA_SST_TASK_ID_MEDIA 3
#define TERRA_SST_TASK_ID_SBA 1
#define TERRA_SST_TASK_ID_MMX 3
#define TERRA_SST_PIPE_RSVD 0xff
#define TERRA_SST_PIPE_MEDIA1_IN 0x90
#define TERRA_SST_IPC_PRIVATE_ID_DIAGNOSTIC 1

#define TERRA_SST_CODEC_TYPE_PCM 1
#define TERRA_SST_STREAM_PLAYBACK 0
#define TERRA_SST_STREAM_ID_MEDIA1_PLAYBACK 1
#define TERRA_SST_FW_TIMESTAMP_OFFSET 0x00000800
/* sizeof(struct snd_sst_tstamp), packed, in the ChromeOS 3.18 SST driver. */
#define TERRA_SST_FW_TIMESTAMP_SIZE 76


/* ------------------------------------------------------------------------- */
/* Firmware image                                                            */
/* ------------------------------------------------------------------------- */

#define TERRA_SST_FIRMWARE_NAME "intel/fw_sst_22a8.bin"
#define TERRA_SST_FIRMWARE_PATH \
	"/boot/home/config/non-packaged/data/firmware/intel/fw_sst_22a8.bin"

#define TERRA_SST_FW_SIGNATURE "$SST"
#define TERRA_SST_FW_HEADER_SIZE 32
#define TERRA_SST_FW_MODULE_HEADER_SIZE 20
#define TERRA_SST_FW_BLOCK_HEADER_SIZE 16

#define TERRA_SST_DCCM_DDR_BASE_OFFSET 0x00000000
#define TERRA_SST_DCCM_FEATURE_BASE_OFFSET 0x00000004
#define TERRA_SST_DCCM_BSS_RESET_BIT 0

#define TERRA_SST_RAM_IRAM 1
#define TERRA_SST_RAM_DRAM 2
#define TERRA_SST_RAM_DDR 5
#define TERRA_SST_RAM_CUSTOM_INFO 7


#endif

/* end of TerraSstRegisters.h */
