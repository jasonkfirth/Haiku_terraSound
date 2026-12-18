/*
    Project: Haiku Terra Sound
    File: TerraFirmwareFile.h
    Purpose: Declare the bounded reader for Terra's SST firmware image.
    Responsibilities: Define the supported image size and transfer ownership of
        one complete kernel allocation to the caller.
    This file intentionally does NOT parse firmware or access audio hardware.
*/

#ifndef TERRA_FIRMWARE_FILE_H
#define TERRA_FIRMWARE_FILE_H

#include <KernelExport.h>

/* The board-matched fw_sst_22a8.bin image and Haiku's maximum path length. */
#define TERRA_SST_FIRMWARE_SIZE 701694U
#define TERRA_FIRMWARE_PATH_CAPACITY 1024U

/*
    The caller frees *data after use. Every failure leaves *data NULL and *size
    zero. path retains the selected or last attempted name for diagnostics.
    Call during buffer setup, before the realtime exchange thread starts.
*/
status_t terra_read_sst_firmware(uint8** data, size_t* size, char* path,
	size_t pathCapacity);

#endif

/* end of TerraFirmwareFile.h */
