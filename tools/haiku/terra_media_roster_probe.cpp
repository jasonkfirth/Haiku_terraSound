/*
    Project: Haiku Terra Sound
    --------------------------

    File: terra_media_roster_probe.cpp

    Purpose:

        Inspect the live Haiku Media Kit audio graph without changing it.

    Responsibilities:

        - reproduce DefaultManager's physical audio output search
        - report the current system mixer and physical output nodes
        - report all, free, and connected raw-audio endpoints
        - print the formats exposed by each endpoint

    This file intentionally does NOT contain:

        - media node connections or disconnections
        - direct multi_audio ioctls
        - Intel SST firmware, MMIO, or playback operations
        - media service restarts
*/


#include <Application.h>
#include <MediaDefs.h>
#include <MediaNode.h>
#include <MediaRoster.h>
#include <String.h>
#include <SupportDefs.h>

#include <stdio.h>
#include <string.h>


/* ------------------------------------------------------------------------- */
/* Diagnostic formatting                                                     */
/* ------------------------------------------------------------------------- */

#define TERRA_MAX_LIVE_NODES 64
#define TERRA_MAX_ENDPOINTS 32


static void
print_status(const char* operation, status_t status)
{
	printf("%s: status=0x%08" B_PRIx32 " (%s)\n", operation,
		static_cast<uint32>(status), strerror(status));
}


static void
print_node(const char* label, const media_node& node)
{
	printf("%s: id=%" B_PRId32 " port=%" B_PRId32
		" kind=0x%016" B_PRIx64 "\n", label, node.node, node.port,
		static_cast<uint64>(node.kind));
}


static void
print_format(const media_format& format)
{
	if (format.type != B_MEDIA_RAW_AUDIO) {
		printf("type=%" B_PRId32, static_cast<int32>(format.type));
		return;
	}

	printf("raw rate=%.0f channels=%" B_PRIu32 " sample=0x%08" B_PRIx32
		" order=%" B_PRIu32 " buffer=%" B_PRIuSIZE,
		format.u.raw_audio.frame_rate,
		format.u.raw_audio.channel_count,
		format.u.raw_audio.format,
		format.u.raw_audio.byte_order,
		format.u.raw_audio.buffer_size);
}


static void
print_input(const char* category, int32 index, const media_input& input)
{
	printf("  %s[%" B_PRId32 "] name=\"%s\" destination=%" B_PRId32
		":%" B_PRId32 " source=%" B_PRId32 ":%" B_PRId32 " ",
		category, index, input.name, input.destination.port,
		input.destination.id, input.source.port, input.source.id);
	print_format(input.format);
	printf("\n");
}


static void
print_output(const char* category, int32 index, const media_output& output)
{
	printf("  %s[%" B_PRId32 "] name=\"%s\" source=%" B_PRId32
		":%" B_PRId32 " destination=%" B_PRId32 ":%" B_PRId32 " ",
		category, index, output.name, output.source.port, output.source.id,
		output.destination.port, output.destination.id);
	print_format(output.format);
	printf("\n");
}


/* ------------------------------------------------------------------------- */
/* Endpoint inspection                                                       */
/* ------------------------------------------------------------------------- */

static void
inspect_inputs(BMediaRoster* roster, const media_node& node)
{
	media_input inputs[TERRA_MAX_ENDPOINTS];
	int32 count = 0;
	status_t status;

	status = roster->GetAllInputsFor(node, inputs, TERRA_MAX_ENDPOINTS, &count);
	printf("  all inputs: status=0x%08" B_PRIx32 " count=%" B_PRId32 "\n",
		static_cast<uint32>(status), count);
	if (status == B_OK) {
		for (int32 i = 0; i < count; i++)
			print_input("all", i, inputs[i]);
	}

	count = 0;
	status = roster->GetFreeInputsFor(node, inputs, TERRA_MAX_ENDPOINTS, &count,
		B_MEDIA_RAW_AUDIO);
	printf("  free raw-audio inputs: status=0x%08" B_PRIx32
		" count=%" B_PRId32 "\n", static_cast<uint32>(status), count);
	if (status == B_OK) {
		for (int32 i = 0; i < count; i++)
			print_input("free", i, inputs[i]);
	}

	count = 0;
	status = roster->GetConnectedInputsFor(node, inputs, TERRA_MAX_ENDPOINTS,
		&count);
	printf("  connected inputs: status=0x%08" B_PRIx32
		" count=%" B_PRId32 "\n", static_cast<uint32>(status), count);
	if (status == B_OK) {
		for (int32 i = 0; i < count; i++)
			print_input("connected", i, inputs[i]);
	}
}


static void
inspect_outputs(BMediaRoster* roster, const media_node& node)
{
	media_output outputs[TERRA_MAX_ENDPOINTS];
	int32 count = 0;
	status_t status;

	status = roster->GetAllOutputsFor(node, outputs, TERRA_MAX_ENDPOINTS,
		&count);
	printf("  all outputs: status=0x%08" B_PRIx32 " count=%" B_PRId32 "\n",
		static_cast<uint32>(status), count);
	if (status == B_OK) {
		for (int32 i = 0; i < count; i++)
			print_output("all", i, outputs[i]);
	}

	count = 0;
	status = roster->GetFreeOutputsFor(node, outputs, TERRA_MAX_ENDPOINTS,
		&count, B_MEDIA_RAW_AUDIO);
	printf("  free raw-audio outputs: status=0x%08" B_PRIx32
		" count=%" B_PRId32 "\n", static_cast<uint32>(status), count);
	if (status == B_OK) {
		for (int32 i = 0; i < count; i++)
			print_output("free", i, outputs[i]);
	}

	count = 0;
	status = roster->GetConnectedOutputsFor(node, outputs,
		TERRA_MAX_ENDPOINTS, &count);
	printf("  connected outputs: status=0x%08" B_PRIx32
		" count=%" B_PRId32 "\n", static_cast<uint32>(status), count);
	if (status == B_OK) {
		for (int32 i = 0; i < count; i++)
			print_output("connected", i, outputs[i]);
	}
}


static void
inspect_system_node(BMediaRoster* roster, const char* label,
	status_t status, const media_node& node)
{
	print_status(label, status);
	if (status != B_OK)
		return;

	print_node(label, node);
	inspect_inputs(roster, node);
	inspect_outputs(roster, node);
	roster->ReleaseNode(node);
}


/* ------------------------------------------------------------------------- */
/* DefaultManager-equivalent physical output search                          */
/* ------------------------------------------------------------------------- */

static void
inspect_physical_outputs(BMediaRoster* roster)
{
	live_node_info nodes[TERRA_MAX_LIVE_NODES];
	media_format format;
	int32 count = TERRA_MAX_LIVE_NODES;

	format.Clear();
	format.type = B_MEDIA_RAW_AUDIO;

	status_t status = roster->GetLiveNodes(nodes, &count, &format, NULL, NULL,
		B_BUFFER_CONSUMER | B_PHYSICAL_OUTPUT);
	printf("physical raw-audio outputs: status=0x%08" B_PRIx32
		" count=%" B_PRId32 "\n", static_cast<uint32>(status), count);
	if (status != B_OK)
		return;

	for (int32 i = 0; i < count; i++) {
		printf("physical[%" B_PRId32 "] name=\"%s\"\n", i, nodes[i].name);
		print_node("  node", nodes[i].node);
		inspect_inputs(roster, nodes[i].node);
	}
}


/* ------------------------------------------------------------------------- */
/* Program entry                                                             */
/* ------------------------------------------------------------------------- */

int
main()
{
	BApplication application("application/x-vnd.Terra-media-roster-probe");
	status_t status = B_OK;
	BMediaRoster* roster;
	media_node mixer = media_node::null;
	media_node output = media_node::null;
	int32 outputInputId = -1;
	BString outputInputName;

	setvbuf(stdout, NULL, _IONBF, 0);
	setvbuf(stderr, NULL, _IONBF, 0);

	printf("TERRA_MEDIA_ROSTER_PROBE_BEGIN\n");
	printf("media services running: %s\n",
		BMediaRoster::IsRunning() ? "yes" : "no");

	roster = BMediaRoster::Roster(&status);
	print_status("BMediaRoster::Roster", status);
	if (roster == NULL || status != B_OK)
		return 1;

	inspect_physical_outputs(roster);

	status = roster->GetAudioOutput(&output, &outputInputId,
		&outputInputName);
	printf("default audio output input: id=%" B_PRId32 " name=\"%s\"\n",
		outputInputId, outputInputName.String());
	inspect_system_node(roster, "default audio output", status, output);

	status = roster->GetAudioMixer(&mixer);
	inspect_system_node(roster, "system audio mixer", status, mixer);

	printf("TERRA_MEDIA_ROSTER_PROBE_COMPLETE\n");
	return 0;
}

/* end of terra_media_roster_probe.cpp */
