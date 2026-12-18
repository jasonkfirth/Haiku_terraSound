/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_speaker_self_test.cpp

    Purpose:

        Request one bounded codec-local speaker tone from the installed Terra
        multi_audio driver.

    Responsibilities:

        * open the Terra multi_audio device
        * select the regular or speaker-mixer-bypass diagnostic
        * issue the selected serialized speaker self-test ioctl exactly once
        * report the ioctl and close status without retrying

    This file intentionally does NOT contain:

        * raw I2C or MMIO access
        * Intel SST firmware or playback commands
        * driver installation, reboot, or retry behavior
*/


#include "TerraSoundDiagnostic.h"

#include <SupportDefs.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* One-shot diagnostic request                                               */
/* ------------------------------------------------------------------------- */

static void
print_status(const char* operation, status_t status)
{
	printf("%s: status=0x%08" B_PRIx32 " (%s)\n", operation,
		static_cast<uint32>(status), strerror(status));
}


int
main(int argc, char** argv)
{
	const char* path = "/dev/audio/hmulti/terra_sound/0";
	const char* mode = "normal";
	const char* operationName = "TERRA_SOUND_RUN_SPEAKER_SELF_TEST";
	uint32 operation = TERRA_SOUND_RUN_SPEAKER_SELF_TEST;
	status_t status = B_OK;

	if (argc == 2 && strcmp(argv[1], "--mixer-bypass") == 0) {
		mode = "mixer-bypass";
		operationName = "TERRA_SOUND_RUN_SPEAKER_MIXER_BYPASS_TEST";
		operation = TERRA_SOUND_RUN_SPEAKER_MIXER_BYPASS_TEST;
	} else if (argc != 1) {
		fprintf(stderr, "usage: %s [--mixer-bypass]\n", argv[0]);
		return 2;
	}

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);
	printf("TERRA_SPEAKER_SELF_TEST_BEGIN mode=%s frequency_hz=800"
		" duration_ms=2000\n", mode);

	int device = open(path, O_WRONLY);
	if (device < 0) {
		status = errno;
		print_status("open O_WRONLY", status);
		return 1;
	}
	printf("open O_WRONLY: descriptor=%d\n", device);

	if (ioctl(device, operation, NULL, 0) != 0)
		status = errno;
	print_status(operationName, status);

	if (close(device) != 0) {
		status_t closeStatus = errno;
		print_status("close", closeStatus);
		if (status == B_OK)
			status = closeStatus;
	} else {
		printf("close: status=0x00000000\n");
	}

	printf("TERRA_SPEAKER_SELF_TEST_END status=0x%08" B_PRIx32 "\n",
		static_cast<uint32>(status));
	return status == B_OK ? 0 : 1;
}

/* end of terra_speaker_self_test.cpp */
