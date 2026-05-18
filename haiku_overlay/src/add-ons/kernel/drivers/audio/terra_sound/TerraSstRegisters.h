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
        - PCM stream or DMA setup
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

    Those writes are intentionally not performed by the diagnostic driver.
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

#define TERRA_SST_ISRX_BUSY_INTERRUPT 0x0000000000000002ULL

#define TERRA_SST_IPC_ACK_SUCCESS 0x00000000
#define TERRA_SST_IPC_CMD 0x01

#define TERRA_SST_IPC_IA_GET_FW_VERSION 0x04
#define TERRA_SST_IPC_IA_ALLOC_STREAM_MRFLD 0x02
#define TERRA_SST_IPC_IA_START_STREAM_MRFLD 0x06

#define TERRA_SST_SBA_HW_SET_SSP 117
#define TERRA_SST_SBA_SET_SWM 114

#define TERRA_SST_DSP_DEFAULT_LOCATION_ID 0xffff
#define TERRA_SST_DSP_DEFAULT_MODULE_ID 0xffff

#define TERRA_SST_SWM_ON 3
#define TERRA_SST_SWM_IN_MEDIA1 0x90ff
#define TERRA_SST_SWM_IN_PCM0 0x8dff
#define TERRA_SST_SWM_OUT_MEDIA0 0x12ff
#define TERRA_SST_SWM_OUT_CODEC0 0x02ff
#define TERRA_SST_SWM_OUT_CODEC1 0x03ff

#define TERRA_SST_SSP_CODEC 3
#define TERRA_SST_SSP_SWITCH_ON 3
#define TERRA_SST_SSP_BITS_PER_SLOT 24
#define TERRA_SST_SSP_SLOTS 4
#define TERRA_SST_SSP_MODE_PROVIDER 0
#define TERRA_SST_SSP_PCM_MODE_NETWORK 1
#define TERRA_SST_SSP_DUPLEX 0
#define TERRA_SST_SSP_FS_48_KHZ 3
#define TERRA_SST_SSP_FS_ACTIVE_HIGH 1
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
#define TERRA_SST_FW_TIMESTAMP_SIZE 80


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
