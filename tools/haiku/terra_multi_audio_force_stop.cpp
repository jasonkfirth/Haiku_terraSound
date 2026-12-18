/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_multi_audio_force_stop.cpp

    Purpose:

        Request one normal multi_audio force-stop on the Terra playback
        device.

    Responsibilities:

        - open the installed Terra multi_audio device
        - issue B_MULTI_BUFFER_FORCE_STOP exactly once
        - report the open, ioctl, and close results without buffering

    This file intentionally does NOT contain:

        - playback buffer setup or exchange calls
        - driver installation or firmware loading
        - codec register access
        - retry or reboot behavior
*/


#include <Drivers.h>
#include <SupportDefs.h>
#include <hmulti_audio.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* Status reporting                                                          */
/* ------------------------------------------------------------------------- */

static void
print_status(const char* operation, status_t status)
{
	printf("%s: status=0x%08" B_PRIx32 " (%s)\n", operation,
		static_cast<uint32>(status), strerror(status));
}


/* ------------------------------------------------------------------------- */
/* One-shot force-stop request                                               */
/* ------------------------------------------------------------------------- */

static status_t
force_stop(const char* path)
{
	int device = open(path, O_WRONLY);
	if (device < 0) {
		status_t status = errno;
		print_status("open O_WRONLY", status);
		return status;
	}
	printf("open O_WRONLY: descriptor=%d\n", device);

	status_t status = B_OK;
	if (ioctl(device, B_MULTI_BUFFER_FORCE_STOP, NULL, 0) != 0)
		status = errno;
	print_status("B_MULTI_BUFFER_FORCE_STOP", status);

	if (close(device) != 0) {
		status_t closeStatus = errno;
		print_status("close", closeStatus);
		if (status == B_OK)
			status = closeStatus;
	} else {
		printf("close: status=0x00000000\n");
	}

	return status;
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main()
{
	const char* path = "/dev/audio/hmulti/terra_sound/0";

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	printf("TERRA_MULTI_AUDIO_FORCE_STOP_BEGIN\n");
	status_t status = force_stop(path);
	printf("TERRA_MULTI_AUDIO_FORCE_STOP_END status=0x%08" B_PRIx32 "\n",
		static_cast<uint32>(status));

	return status == B_OK ? 0 : 1;
}

/* end of terra_multi_audio_force_stop.cpp */
