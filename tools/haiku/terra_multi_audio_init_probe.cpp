/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_multi_audio_init_probe.cpp

    Purpose:

        Reproduce the multi_audio add-on's device initialization handshake.

    Responsibilities:

        - open the Terra hmultiplex device in the add-on's write-only mode
        - issue the same description, channel, format, buffer, and mixer ioctls
        - report every returned status and the resulting ABI data
        - stop before B_MULTI_BUFFER_EXCHANGE

    This file intentionally does NOT contain:

        - playback or media node connections
        - B_MULTI_BUFFER_EXCHANGE or force-stop requests
        - Intel SST firmware or MMIO access
        - codec configuration commands
*/


#include <Drivers.h>
#include <OS.h>
#include <SupportDefs.h>
#include <hmulti_audio.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>


/* ------------------------------------------------------------------------- */
/* multi_audio add-on limits                                                 */
/* ------------------------------------------------------------------------- */

#define TERRA_MAX_BUFFERS 32
#define TERRA_MAX_CHANNELS 32
#define TERRA_MAX_CONTROLS 128


/* ------------------------------------------------------------------------- */
/* Driver-call helpers                                                       */
/* ------------------------------------------------------------------------- */

template<typename Type>
static status_t
call_driver(int device, int32 operation, Type* data)
{
	if (ioctl(device, operation, data, sizeof(Type)) != 0)
		return errno;

	return B_OK;
}


static void
print_status(const char* operation, status_t status)
{
	printf("%s: status=0x%08" B_PRIx32 " (%s)\n", operation,
		static_cast<uint32>(status), strerror(status));
}


static uint32
select_sample_rate(uint32 rates)
{
	uint32 candidate = B_SR_1536000;

	while (candidate != 0) {
		if ((rates & candidate) != 0)
			return candidate;
		candidate >>= 1;
	}

	return 0;
}


static uint32
select_sample_format(uint32 formats)
{
	if ((formats & B_FMT_32BIT) != 0)
		return B_FMT_32BIT;
	if ((formats & B_FMT_24BIT) != 0)
		return B_FMT_24BIT;
	if ((formats & B_FMT_20BIT) != 0)
		return B_FMT_20BIT;
	if ((formats & B_FMT_18BIT) != 0)
		return B_FMT_18BIT;
	if ((formats & B_FMT_16BIT) != 0)
		return B_FMT_16BIT;
	if ((formats & B_FMT_8BIT_S) != 0)
		return B_FMT_8BIT_S;
	if ((formats & B_FMT_8BIT_U) != 0)
		return B_FMT_8BIT_U;

	return 0;
}


/* ------------------------------------------------------------------------- */
/* Exact initialization handshake                                            */
/* ------------------------------------------------------------------------- */

static status_t
inspect_device(const char* path)
{
	multi_channel_info channelInfo[TERRA_MAX_CHANNELS] = {};
	buffer_desc playBufferList[TERRA_MAX_BUFFERS * TERRA_MAX_CHANNELS] = {};
	buffer_desc recordBufferList[TERRA_MAX_BUFFERS * TERRA_MAX_CHANNELS] = {};
	buffer_desc* playBuffers[TERRA_MAX_BUFFERS] = {};
	buffer_desc* recordBuffers[TERRA_MAX_BUFFERS] = {};
	multi_mix_control mixControls[TERRA_MAX_CONTROLS] = {};
	multi_description description = {};
	multi_channel_enable enable = {};
	multi_format_info format = {};
	multi_buffer_list bufferList = {};
	multi_mix_control_info mixControlInfo = {};
	uint32 enableBits = 0;
	status_t status;

	int device = open(path, O_WRONLY);
	if (device < 0) {
		status = errno;
		print_status("open O_WRONLY", status);
		return status;
	}
	printf("open O_WRONLY: descriptor=%d\n", device);

	description.info_size = sizeof(description);
	description.request_channel_count = TERRA_MAX_CHANNELS;
	description.channels = channelInfo;
	status = call_driver(device, B_MULTI_GET_DESCRIPTION, &description);
	print_status("B_MULTI_GET_DESCRIPTION", status);
	if (status != B_OK)
		goto close_device;

	printf("description: name=\"%s\" vendor=\"%s\" channels=%" B_PRId32
		" out=%" B_PRId32 " in=%" B_PRId32
		" out_bus=%" B_PRId32 " in_bus=%" B_PRId32 "\n",
		description.friendly_name, description.vendor_info,
		description.request_channel_count,
		description.output_channel_count, description.input_channel_count,
		description.output_bus_channel_count,
		description.input_bus_channel_count);
	printf("description: rates=0x%08" B_PRIx32
		" formats=0x%08" B_PRIx32 " locks=0x%08" B_PRIx32
		" flags=0x%08" B_PRIx32 " latency=%" B_PRIdBIGTIME "\n",
		description.output_rates, description.output_formats,
		description.lock_sources, description.interface_flags,
		description.start_latency);

	for (int32 i = 0; i < description.output_channel_count
			+ description.input_channel_count; i++) {
		printf("channel[%" B_PRId32 "]: id=%" B_PRId32
			" kind=%" B_PRId32 " designations=0x%08" B_PRIx32
			" connectors=0x%08" B_PRIx32 "\n", i,
			description.channels[i].channel_id,
			static_cast<int32>(description.channels[i].kind),
			description.channels[i].designations,
			description.channels[i].connectors);
	}

	enable.info_size = sizeof(enable);
	enable.enable_bits = reinterpret_cast<uchar*>(&enableBits);
	status = call_driver(device, B_MULTI_GET_ENABLED_CHANNELS, &enable);
	print_status("B_MULTI_GET_ENABLED_CHANNELS", status);
	if (status != B_OK)
		goto close_device;
	printf("enabled: bits=0x%08" B_PRIx32 " lock=0x%08" B_PRIx32 "\n",
		enableBits, enable.lock_source);

	if (description.output_channel_count < 0
			|| description.input_channel_count < 0
			|| description.output_channel_count
				+ description.input_channel_count > 31) {
		status = B_BAD_DATA;
		print_status("channel count validation", status);
		goto close_device;
	}

	enableBits = (1U << (description.output_channel_count
		+ description.input_channel_count)) - 1;
	enable.lock_source = B_MULTI_LOCK_INTERNAL;
	status = call_driver(device, B_MULTI_SET_ENABLED_CHANNELS, &enable);
	print_status("B_MULTI_SET_ENABLED_CHANNELS", status);
	if (status != B_OK)
		goto close_device;

	format.info_size = sizeof(format);
	format.output.rate = select_sample_rate(description.output_rates);
	format.output.cvsr = 0;
	format.output.format = select_sample_format(description.output_formats);
	format.input.rate = select_sample_rate(description.input_rates);
	format.input.cvsr = format.output.cvsr;
	format.input.format = select_sample_format(description.input_formats);
	printf("selected format: output_rate=0x%08" B_PRIx32
		" output_format=0x%08" B_PRIx32 "\n",
		format.output.rate, format.output.format);

	status = call_driver(device, B_MULTI_SET_GLOBAL_FORMAT, &format);
	print_status("B_MULTI_SET_GLOBAL_FORMAT", status);
	if (status != B_OK)
		goto close_device;

	status = call_driver(device, B_MULTI_GET_GLOBAL_FORMAT, &format);
	print_status("B_MULTI_GET_GLOBAL_FORMAT", status);
	if (status != B_OK)
		goto close_device;
	printf("returned format: output_rate=0x%08" B_PRIx32
		" cvsr=%.0f output_format=0x%08" B_PRIx32
		" latency=%" B_PRIdBIGTIME "\n", format.output.rate,
		format.output.cvsr, format.output.format, format.output_latency);

	for (uint32 i = 0; i < TERRA_MAX_BUFFERS; i++) {
		playBuffers[i] = &playBufferList[i * TERRA_MAX_CHANNELS];
		recordBuffers[i] = &recordBufferList[i * TERRA_MAX_CHANNELS];
	}

	bufferList.info_size = sizeof(bufferList);
	bufferList.request_playback_buffer_size = 0;
	bufferList.request_playback_buffers = TERRA_MAX_BUFFERS;
	bufferList.request_playback_channels = description.output_channel_count;
	bufferList.playback_buffers = playBuffers;
	bufferList.request_record_buffer_size = 0;
	bufferList.request_record_buffers = TERRA_MAX_BUFFERS;
	bufferList.request_record_channels = description.input_channel_count;
	bufferList.record_buffers = recordBuffers;
	status = call_driver(device, B_MULTI_GET_BUFFERS, &bufferList);
	print_status("B_MULTI_GET_BUFFERS", status);
	if (status != B_OK) {
		/*
		    Keep the descriptor open briefly so a second process can inspect
		    whether the driver retained either shared buffer area. If no such
		    area exists, the failure occurred inside area setup rather than
		    while copying the completed descriptors back to this process.
		*/
		printf("holding failed GET_BUFFERS descriptor for 10 seconds\n");
		snooze(10000000);
		goto close_device;
	}

	printf("buffers: flags=0x%08" B_PRIx32
		" playback_buffers=%" B_PRId32
		" playback_channels=%" B_PRId32
		" playback_frames=%" B_PRIu32 "\n", bufferList.flags,
		bufferList.return_playback_buffers,
		bufferList.return_playback_channels,
		bufferList.return_playback_buffer_size);
	for (int32 i = 0; i < bufferList.return_playback_buffers; i++) {
		for (int32 j = 0; j < bufferList.return_playback_channels; j++) {
			printf("buffer[%" B_PRId32 "][%" B_PRId32
				"]: base=%p stride=%" B_PRIuSIZE "\n", i, j,
				bufferList.playback_buffers[i][j].base,
				bufferList.playback_buffers[i][j].stride);
		}
	}

	mixControlInfo.info_size = sizeof(mixControlInfo);
	mixControlInfo.control_count = TERRA_MAX_CONTROLS;
	mixControlInfo.controls = mixControls;
	status = call_driver(device, B_MULTI_LIST_MIX_CONTROLS,
		&mixControlInfo);
	print_status("B_MULTI_LIST_MIX_CONTROLS", status);
	if (status == B_OK) {
		printf("mix controls: count=%" B_PRId32 "\n",
			mixControlInfo.control_count);
	}

close_device:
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

	printf("TERRA_MULTI_AUDIO_INIT_PROBE_BEGIN\n");
	status_t status = inspect_device(path);
	printf("TERRA_MULTI_AUDIO_INIT_PROBE_END status=0x%08" B_PRIx32 "\n",
		static_cast<uint32>(status));

	return status == B_OK ? 0 : 1;
}

/* end of terra_multi_audio_init_probe.cpp */
