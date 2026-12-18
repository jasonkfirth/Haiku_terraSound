/*
    Project: Haiku Terra Sound
    --------------------------

    File: TerraSoundDiagnostic.h

    Purpose:

        Define the small user-to-kernel interface for bounded Terra sound
        diagnostics which are intentionally outside the multi_audio ABI.

    Responsibilities:

        * assign stable ioctls for serialized RT5650 speaker-path tests

    This file intentionally does NOT contain:

        * codec register definitions
        * Intel SST firmware or stream commands
        * unbounded or destructive hardware operations
*/

#ifndef TERRA_SOUND_DIAGNOSTIC_H
#define TERRA_SOUND_DIAGNOSTIC_H


#include <Drivers.h>


enum {
	/* "TR" keeps this private operation away from low-numbered driver ioctls. */
	TERRA_SOUND_RUN_SPEAKER_SELF_TEST = B_DEVICE_OP_CODES_END + 0x5452,
	TERRA_SOUND_RUN_SPEAKER_MIXER_BYPASS_TEST
		= B_DEVICE_OP_CODES_END + 0x5453
};


#endif

/* end of TerraSoundDiagnostic.h */
