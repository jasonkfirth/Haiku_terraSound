/*
    Project: Haiku Terra Sound
    File: r52_codec_sequence_fixture.c
    Purpose: Execute the original R52 speaker callbacks and DAPM power sequencer.
    Responsibilities: Supply bounded register storage, Linux API adapters and a
        selected speaker graph for cold start, shutdown and restart observations.
    This file intentionally does NOT emulate regcache divergence, graph discovery,
        PCM transport, IRQs, analog latching or real delayed-work concurrency.
*/

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BIT(n) (1U << (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
struct snd_soc_codec;
struct snd_soc_jack;
/* Topology ownership is unused by these mixer controls. */
struct snd_soc_dobj { int unused; };
#include "r52_codec_definitions.h"

/* ------------------------------------------------------------------------- */
/* Linux runtime adapters                                                     */
/* ------------------------------------------------------------------------- */

struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD(n) struct list_head n = { &(n), &(n) }
#define INIT_LIST_HEAD(p) do { (p)->next = (p); (p)->prev = (p); } while (0)
#define list_empty(p) ((p)->next == (p))
#define list_entry(p, t, m) container_of(p, t, m)
#define list_first_entry(p, t, m) list_entry((p)->next, t, m)
#define list_next_entry(p, m) list_entry((p)->m.next, __typeof__(*(p)), m)
#define list_for_each_entry(p, h, m) \
	for (p = list_first_entry(h, __typeof__(*p), m); &p->m != (h); \
		p = list_next_entry(p, m))
#define list_for_each_entry_safe(p, n, h, m) \
	for (p = list_first_entry(h, __typeof__(*p), m), n = list_next_entry(p, m); \
		&p->m != (h); p = n, n = list_next_entry(n, m))
#define list_for_each_entry_safe_continue(p, n, h, m) \
	for (p = list_next_entry(p, m), n = list_next_entry(p, m); \
		&p->m != (h); p = n, n = list_next_entry(n, m))

static void list_add_tail(struct list_head *item, struct list_head *head)
{
	item->prev = head->prev;
	item->next = head;
	head->prev->next = item;
	head->prev = item;
}

static void list_move(struct list_head *item, struct list_head *head)
{
	item->next->prev = item->prev;
	item->prev->next = item->next;
	item->next = head->next;
	item->prev = head;
	head->next->prev = item;
	head->next = item;
}

struct snd_soc_codec;
struct snd_soc_dapm_context;
struct snd_soc_dapm_widget;
struct snd_kcontrol { struct { const char *name; } id; void *private_value, *private_data; };
struct snd_kcontrol_new { const char *name; struct soc_mixer_control control; };
struct snd_ctl_elem_value { struct { struct { long value[2]; } integer; } value; };
struct snd_soc_dapm_widget {
	enum snd_soc_dapm_type id;
	const char *name, *sname;
	int reg, shift, subseq;
	unsigned mask, on_val, off_val;
	bool power, new_power;
	struct snd_soc_dapm_context *dapm;
	struct list_head power_list;
	const struct snd_kcontrol_new *kcontrol_news;
	unsigned num_kcontrols;
	int (*event)(struct snd_soc_dapm_widget *, struct snd_kcontrol *, int);
	int event_flags;
};
struct snd_soc_dapm_context {
	struct snd_soc_codec *codec;
	void *dev;
	enum snd_soc_bias_level bias_level, target_bias_level;
	struct list_head list;
	void (*seq_notifier)(struct snd_soc_dapm_context *, int, int);
};
struct snd_soc_card { struct list_head dapm_list; int pop_time; };
struct regmap { unsigned registers[256]; };
struct reg_default { unsigned reg, def; };
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; unsigned delay; bool pending; };
#define RT5645_HWEQ_NUM 57
struct rt5645_priv {
	struct regmap *regmap;
	bool hp_on, en_button_func;
	struct delayed_work rcclock_work, jack_detect_work;
	struct { unsigned short reg, val; } eq_param[RT5645_HWEQ_NUM];
};
struct snd_soc_codec { struct rt5645_priv *data; struct snd_soc_dapm_context *dapm; };
struct snd_soc_component { struct rt5645_priv *data; };
struct dapm_kcontrol_data {
	unsigned value;
	struct snd_soc_dapm_widget *widget;
	struct list_head paths;
};
/* Enum controls are not exercised. Their allocator branch must still compile. */
struct soc_enum { unsigned autodisable, reg, mask, shift_l; };
#define snd_soc_enum_item_to_val(e, v) (v)
#define snd_soc_dapm_add_path(...) ((void)0)
#define snd_kcontrol_chip(k) ((k)->private_data)
#define snd_soc_codec_get_drvdata(c) ((c)->data)
#define snd_soc_component_get_drvdata(c) ((c)->data)
#define snd_soc_codec_get_bias_level(c) ((c)->dapm->bias_level)
#define snd_soc_dapm_to_codec(d) ((d)->codec)
#define snd_soc_volsw_is_stereo(mc) ((mc)->reg != (mc)->rreg || (mc)->shift != (mc)->rshift)
#define GFP_KERNEL 0
#define kzalloc(size, flags) calloc(1, size)
#define kfree(p) free((void *)(p))
#define dev_err(...) ((void)0)
#define pop_dbg(...) ((void)0)
#define pop_wait(ms) ((void)0)
#define soc_dapm_async_complete(d) ((void)0)
#define trace_snd_soc_dapm_widget_event_start(...) ((void)0)
#define trace_snd_soc_dapm_widget_event_done(...) ((void)0)
#define WARN(c, ...) assert(!(c))
#define WARN_ON(c) assert(!(c))
#define pm_runtime_get_sync(d) ((void)0)
#define pm_runtime_put(d) ((void)0)
typedef unsigned async_cookie_t;

/* Single-threaded virtual time: due work is explicitly drained by the scenario. */
static long long elapsed_us;
static int phase;
static bool dual_dac_mode;
extern void terra_sequence_record(int side, int phase, unsigned reg,
	unsigned value, long long time_us);
#define mdelay(ms) (elapsed_us += (ms) * 1000LL)
#define msleep(ms) mdelay(ms)
#define msecs_to_jiffies(ms) (ms)
#define system_power_efficient_wq NULL
#define cancel_delayed_work_sync(w) ((w)->pending = false)
static bool queue_delayed_work(void *queue, struct delayed_work *work, unsigned ms)
{
	work->pending = true;
	work->delay = ms;
	return true;
}

static int regmap_write(struct regmap *map, unsigned reg, unsigned value)
{
	assert(reg < ARRAY_SIZE(map->registers) && value <= UINT16_MAX);
	map->registers[reg] = value;
	terra_sequence_record(0, phase, reg, value, elapsed_us);
	return 0;
}

static int regmap_update_bits(struct regmap *map, unsigned reg, unsigned mask,
	unsigned value)
{
	assert(reg < ARRAY_SIZE(map->registers) && mask <= UINT16_MAX);
	unsigned next = (map->registers[reg] & ~mask) | (value & mask);
	if (next == map->registers[reg])
		return 0;
	regmap_write(map, reg, next);
	return 1;
}
#define snd_soc_write(c, r, v) regmap_write((c)->data->regmap, r, v)
#define snd_soc_update_bits(c, r, m, v) regmap_update_bits((c)->data->regmap, r, m, v)
#define snd_soc_component_update_bits(c, r, m, v) regmap_update_bits((c)->data->regmap, r, m, v)
#define soc_dapm_update_bits(d, r, m, v) snd_soc_update_bits((d)->codec, r, m, v)

static int fls(unsigned value)
{
	int bits = 0;
	while (value != 0) {
		bits++;
		value >>= 1;
	}
	return bits;
}

static char *kasprintf(int flags, const char *format, const char *name, const char *suffix)
{
	assert(strcmp(format, "%s %s") == 0);
	size_t size = strlen(name) + strlen(suffix) + 2;
	char *result = malloc(size);
	if (result != NULL)
		assert(snprintf(result, size, "%s %s", name, suffix) == (int)size - 1);
	return result;
}

static struct snd_soc_dapm_widget *snd_soc_dapm_new_control_unlocked(
	struct snd_soc_dapm_context *dapm, const struct snd_soc_dapm_widget *template)
{
	struct snd_soc_dapm_widget *widget = malloc(sizeof(*widget));
	if (widget != NULL) {
		*widget = *template;
		widget->dapm = dapm;
	}
	return widget;
}
#define snd_soc_dapm_new_control snd_soc_dapm_new_control_unlocked
static int rt5645_set_bias_level(struct snd_soc_codec *, enum snd_soc_bias_level);
static int snd_soc_dapm_set_bias_level(struct snd_soc_dapm_context *dapm,
	enum snd_soc_bias_level level)
{
	int result = rt5645_set_bias_level(dapm->codec, level);
	if (result == 0)
		dapm->bias_level = level;
	return result;
}

/* The control adapters keep original register/shift/max/invert/autodisable
   arguments. Allocation and deferred on/off handling use the original core. */
#define SEQUENCE_CONTROL(n, r, s, maxval, inv, automatic) \
	{ .name = n, .control = { .reg = r, .rreg = r, .shift = s, .rshift = s, \
		.max = maxval, .invert = inv, .autodisable = automatic } }
#define SOC_DAPM_SINGLE(n, r, s, m, i) SEQUENCE_CONTROL(n, r, s, m, i, 0)
#define SOC_DAPM_SINGLE_AUTODISABLE(n, r, s, m, i) SEQUENCE_CONTROL(n, r, s, m, i, 1)
#include "r52_codec_sequence_core.h"

/* ------------------------------------------------------------------------- */
/* Selected Terra speaker path                                                */
/* ------------------------------------------------------------------------- */

static bool idle_supply(const struct snd_soc_dapm_widget *widget)
{
	return strcmp(widget->name, "LDO2") == 0 || strcmp(widget->name, "JD Power") == 0;
}

static void run_sequence(struct snd_soc_card *card, struct snd_soc_dapm_context *dapm,
	struct snd_soc_dapm_widget **widgets, size_t count, bool active)
{
	LIST_HEAD(up);
	LIST_HEAD(down);
	dapm->target_bias_level = active ? SND_SOC_BIAS_ON : SND_SOC_BIAS_STANDBY;
	dapm_pre_sequence_async(dapm, 0);
	for (size_t i = 0; i < count; i++) {
		struct snd_soc_dapm_widget *widget = widgets[i];
		bool extra_dac = strcmp(widget->name, "DAC L2") == 0
			|| strcmp(widget->name, "DAC R2") == 0;
		widget->new_power = (active && (!extra_dac || dual_dac_mode)) || idle_supply(widget);
		assert(widget->dapm == dapm);
		if (widget->power != widget->new_power || widget->id == snd_soc_dapm_post) {
			bool power_up = widget->new_power;
			dapm_seq_insert(widget, power_up ? &up : &down, power_up);
		}
	}
	int event = active ? SND_SOC_DAPM_STREAM_START : SND_SOC_DAPM_STREAM_STOP;
	dapm_seq_run(card, &down, event, false);
	dapm_seq_run(card, &up, event, true);
	dapm_post_sequence_async(dapm, 0);
}

int r52_speaker_sequence(int dual_dac);
int r52_speaker_sequence(int dual_dac)
{
	assert(dual_dac == 0 || dual_dac == 1);
	dual_dac_mode = dual_dac != 0;
	struct regmap map = {0};
	struct rt5645_priv priv = { .regmap = &map };
	struct snd_soc_codec codec = { .data = &priv };
	struct snd_soc_dapm_context dapm = { .codec = &codec, .bias_level = SND_SOC_BIAS_OFF };
	struct snd_soc_card card = {0};
	struct snd_soc_dapm_widget actual[ARRAY_SIZE(speaker_widgets)];
	struct snd_soc_dapm_widget *widgets[ARRAY_SIZE(speaker_widgets) + 4];
	struct snd_kcontrol controls[4] = {0};
	const struct snd_kcontrol_new *control_templates[] = {
		&rt5645_dac_l_mix[1], &rt5645_dac_r_mix[1],
		&spk_l_vol_control, &spk_r_vol_control
	};
	codec.dapm = &dapm;
	INIT_LIST_HEAD(&card.dapm_list);
	list_add_tail(&dapm.list, &card.dapm_list);
	elapsed_us = 0;
	phase = 0;
	for (size_t i = 0; i < ARRAY_SIZE(rt5650_reg); i++)
		regmap_write(&map, rt5650_reg[i].reg, rt5650_reg[i].def);
	/* R52 probe forces OFF; JD/LDO supplies then retain STANDBY at card setup.
	   Other UCM mixer/DAI writes cannot substitute for these bias callbacks. */
	snd_soc_dapm_set_bias_level(&dapm, SND_SOC_BIAS_OFF);
	for (size_t i = 0; i < ARRAY_SIZE(actual); i++) {
		actual[i] = speaker_widgets[i];
		actual[i].dapm = &dapm;
		if (actual[i].reg >= 0) {
			unsigned value = map.registers[actual[i].reg] >> actual[i].shift;
			actual[i].power = (value & actual[i].mask) == actual[i].on_val;
		}
		widgets[i] = &actual[i];
	}
	for (size_t i = 0; i < ARRAY_SIZE(controls); i++) {
		struct snd_soc_dapm_widget parent = { .id = snd_soc_dapm_mixer, .dapm = &dapm };
		controls[i].id.name = control_templates[i]->name;
		controls[i].private_value = (void *)&control_templates[i]->control;
		assert(dapm_kcontrol_data_alloc(&parent, &controls[i]) == 0);
		struct dapm_kcontrol_data *data = controls[i].private_data;
		struct snd_soc_dapm_widget *widget = data->widget;
		assert(widget != NULL);
		unsigned value = map.registers[widget->reg] >> widget->shift;
		widget->power = (value & widget->mask) == widget->on_val;
		widgets[ARRAY_SIZE(actual) + i] = widget;
	}
	run_sequence(&card, &dapm, widgets, ARRAY_SIZE(widgets), false);
	phase = 1;
	/* Logical step 27 encodes raw 12, Terra's -6 dB speaker limit. The exact
	   volume callback and snd_soc_put_volsw perform the clocked register write. */
	struct snd_soc_component component = { .data = &priv };
	struct soc_mixer_control volume = { .reg = RT5645_SPK_VOL, .rreg = RT5645_SPK_VOL,
		.shift = RT5645_L_VOL_SFT, .rshift = RT5645_R_VOL_SFT, .max = 39, .invert = 1 };
	struct snd_kcontrol kcontrol = { .private_data = &component, .private_value = &volume };
	struct snd_ctl_elem_value value = { .value.integer.value = {27, 27} };
	assert(rt5645_spk_put_volsw(&kcontrol, &value) >= 0);
	assert(priv.rcclock_work.pending);
	msleep(priv.rcclock_work.delay);
	rt5645_rcclock_work(&priv.rcclock_work.work);
	/* Apply the original SPK mixer controls, including their inverted fields.
	   The dual case adds analog DAC2 from the already selected stereo mixer;
	   the single case retains Terra R52's original DAC1-only path. */
	for (size_t i = 0; i < 2; i++) {
		const struct snd_kcontrol_new *left = &rt5645_spk_l_mix[i];
		const struct snd_kcontrol_new *right = &rt5645_spk_r_mix[i];
		struct snd_kcontrol route = { .private_data = &component,
			.private_value = (void *)&left->control };
		struct snd_ctl_elem_value enabled = { .value.integer.value = {
			i == 0 || dual_dac_mode, i == 0 || dual_dac_mode } };
		assert(snd_soc_put_volsw(&route, &enabled) >= 0);
		route.private_value = (void *)&right->control;
		assert(snd_soc_put_volsw(&route, &enabled) >= 0);
	}
	assert((map.registers[RT5650_A_DAC_SOUR] & 3) == 0);
	for (size_t i = 0; i < ARRAY_SIZE(controls); i++)
		dapm_kcontrol_set_value(&controls[i], 0);
	/* UCM's ordinary Speaker Channel Switch; automatic switches stay deferred. */
	snd_soc_update_bits(&codec, RT5645_SPK_VOL, BIT(RT5645_VOL_L_SFT)
		| BIT(RT5645_VOL_R_SFT), 0);
	run_sequence(&card, &dapm, widgets, ARRAY_SIZE(widgets), true);
	phase = 2;
	run_sequence(&card, &dapm, widgets, ARRAY_SIZE(widgets), false);
	phase = 3;
	run_sequence(&card, &dapm, widgets, ARRAY_SIZE(widgets), true);
	for (size_t i = 0; i < ARRAY_SIZE(controls); i++) {
		struct dapm_kcontrol_data *data = controls[i].private_data;
		free((void *)data->widget->name);
		free(data->widget);
		free(data);
	}
	return 0;
}

/* end of r52_codec_sequence_fixture.c */
