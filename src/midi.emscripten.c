/*
 * midi.emscripten.c  MIDI playback for Emscripten AudioWorklet via TinySoundFont
 *
 * Copyright (C) 2019 <KichikuouChrome@gmail.com>
 * Copyright (C) 2026 Retrom Project
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <emscripten/webaudio.h>

#define TSF_IMPLEMENTATION
#define TSF_NO_STDIO
#include "../third_party/tsf/tsf.h"

#define TML_IMPLEMENTATION
#define TML_NO_STDIO
#include "../third_party/tsf/tml.h"

#include "portab.h"
#include "midi.h"
#include "music_private.h"
#include "retrom_host.h"
#include "retrom_wasmfs.h"
#include "system.h"

static emscripten_lock_t midi_lock = EMSCRIPTEN_LOCK_T_STATIC_INITIALIZER;
static tsf *g_synth = NULL;
static tml_message *g_song = NULL;
static tml_message *g_cursor = NULL;
static double g_msec = 0.0;
static int g_sample_rate = 44100;
static int g_loops_remaining = 0; /* 0 = infinite */
static bool g_playing = false;
static bool g_paused = false;
static float g_valance = 1.0f;
static float g_fade_gain = 1.0f;
static float g_fade_start_gain = 1.0f;
static float g_fade_target_gain = 1.0f;
static double g_fade_elapsed_ms = 0.0;
static double g_fade_duration_ms = 0.0;
static bool g_fade_active = false;
static bool g_fade_stop = false;
static bool g_aw_started = false;
static bool g_midi_initialized = false;
static bool g_soundfont_requested = false;

static void reset_channels(tsf *synth) {
	if (!synth) return;
	tsf_reset(synth);
	tsf_channel_set_bank_preset(synth, 9, 128, 0);
}

static tsf *build_synth_from_memory(const uint8_t *sf_data, size_t sf_len, int sample_rate) {
	if (!sf_data || sf_len == 0)
		return NULL;
	tsf *synth = tsf_load_memory(sf_data, (int)sf_len);
	if (!synth)
		return NULL;
	tsf_set_output(synth, TSF_STEREO_INTERLEAVED, sample_rate, 0.0f);
	tsf_set_max_voices(synth, 128);
	reset_channels(synth);
	return synth;
}

void retrom_midi_on_soundfont_loaded(const uint8_t *data, size_t len) {
	if (!data || len == 0)
		return;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	bool ready = g_midi_initialized;
	int sample_rate = g_sample_rate;
	emscripten_lock_release(&midi_lock);
	if (!ready)
		return;
	tsf *synth = build_synth_from_memory(data, len, sample_rate);
	if (!synth)
		return;
	tsf *old_synth = NULL;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	if (g_midi_initialized) {
		old_synth = g_synth;
		g_synth = synth;
		if (g_playing && g_song) {
			g_cursor = g_song;
			g_msec = 0.0;
		}
		synth = NULL;
	}
	emscripten_lock_release(&midi_lock);
	if (old_synth)
		tsf_close(old_synth);
	if (synth)
		tsf_close(synth);
}

static EM_BOOL midi_audio_callback(
	int num_inputs, const AudioSampleFrame *inputs,
	int num_outputs, AudioSampleFrame *outputs,
	int num_params, const AudioParamFrame *params,
	void *user_data)
{
	(void)num_inputs;
	(void)inputs;
	(void)num_params;
	(void)params;
	(void)user_data;

	if (num_outputs < 1 || outputs[0].numberOfChannels < 2)
		return EM_FALSE;

	if (retrom_is_shutting_down()) {
		memset(outputs[0].data, 0, 256 * sizeof(float));
		return EM_FALSE;
	}

	if (retrom_is_paused()) {
		memset(outputs[0].data, 0, 256 * sizeof(float));
		return EM_TRUE;
	}

	float interleaved[128 * 2];
	memset(interleaved, 0, sizeof(interleaved));

	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	if (g_synth && g_playing && !g_paused && g_song) {
		const int step = 32;
		const double step_ms = (double)step * 1000.0 / (double)g_sample_rate;
		for (int offset = 0; offset < 128; offset += step) {
			if (!g_playing) break;

			g_msec += step_ms;
			while (g_cursor && g_msec >= (double)g_cursor->time) {
				switch (g_cursor->type) {
				case TML_PROGRAM_CHANGE:
					tsf_channel_set_presetnumber(g_synth, g_cursor->channel, (unsigned char)g_cursor->program, g_cursor->channel == 9);
					break;
				case TML_NOTE_ON:
					tsf_channel_note_on(g_synth, g_cursor->channel, (unsigned char)g_cursor->key, (unsigned char)g_cursor->velocity / 127.0f);
					break;
				case TML_NOTE_OFF:
					tsf_channel_note_off(g_synth, g_cursor->channel, (unsigned char)g_cursor->key);
					break;
				case TML_PITCH_BEND:
					tsf_channel_set_pitchwheel(g_synth, g_cursor->channel, g_cursor->pitch_bend);
					break;
				case TML_CONTROL_CHANGE:
					tsf_channel_midi_control(g_synth, g_cursor->channel, (unsigned char)g_cursor->control, (unsigned char)g_cursor->control_value);
					break;
				default:
					break;
				}
				g_cursor = g_cursor->next;
			}

			if (!g_cursor) {
				if (g_loops_remaining == 0 || --g_loops_remaining > 0) {
					g_cursor = g_song;
					g_msec = 0.0;
					tsf_note_off_all(g_synth);
				} else if (tsf_active_voice_count(g_synth) == 0) {
					g_playing = false;
				}
			}

			if (g_fade_active) {
				g_fade_elapsed_ms += step_ms;
				if (g_fade_duration_ms <= 0.0 || g_fade_elapsed_ms >= g_fade_duration_ms) {
					g_fade_gain = g_fade_target_gain;
					g_fade_active = false;
					if (g_fade_stop) {
						g_playing = false;
						tsf_note_off_all(g_synth);
					}
				} else {
					float t = (float)(g_fade_elapsed_ms / g_fade_duration_ms);
					g_fade_gain = g_fade_start_gain + (g_fade_target_gain - g_fade_start_gain) * t;
				}
			}

			tsf_render_float(g_synth, interleaved + offset * 2, step, 0);
		}
		float gain = g_valance * g_fade_gain * 0.75f;
		if (gain < 0.0f) gain = 0.0f;
		if (gain > 1.5f) gain = 1.5f;
		for (int i = 0; i < 128; i++) {
			outputs[0].data[i] = interleaved[i * 2] * gain;
			outputs[0].data[128 + i] = interleaved[i * 2 + 1] * gain;
		}
	} else {
		memset(outputs[0].data, 0, 256 * sizeof(float));
	}
	emscripten_lock_release(&midi_lock);

	return EM_TRUE;
}

static void aw_processor_created(EMSCRIPTEN_WEBAUDIO_T audio_context, EM_BOOL success, void *user_data) {
	(void)user_data;
	if (!success) {
		WARNING("xsystem35 midi: emscripten_create_wasm_audio_worklet_processor_async failed");
		return;
	}
	int output_channel_counts[1] = { 2 };
	EmscriptenAudioWorkletNodeCreateOptions options = {
		.numberOfInputs = 0,
		.numberOfOutputs = 1,
		.outputChannelCounts = output_channel_counts,
	};
	EMSCRIPTEN_WEBAUDIO_T node = emscripten_create_wasm_audio_worklet_node(
		audio_context, "xsystem35_midi", &options, &midi_audio_callback, 0);
	EM_ASM({
		const audioWorkletNode = emscriptenGetAudioObject($0);
		if (Module.shell && Module.shell.get_audio_dest_node) {
			audioWorkletNode.connect(Module.shell.get_audio_dest_node());
		}
	}, node);
}

static void aw_initialized(EMSCRIPTEN_WEBAUDIO_T audio_context, EM_BOOL success, void *user_data) {
	(void)user_data;
	if (!success) {
		WARNING("xsystem35 midi: emscripten_start_wasm_audio_worklet_thread_async failed");
		return;
	}
	WebAudioWorkletProcessorCreateOptions opts = {
		.name = "xsystem35_midi",
	};
	emscripten_create_wasm_audio_worklet_processor_async(
		audio_context, &opts, aw_processor_created, 0);
}

static void start_midi_worklet_mainthread(void *data) {
	(void)data;
	static uint8_t aw_stack[32 * 1024];
	EMSCRIPTEN_WEBAUDIO_T context = EM_ASM_INT({
		if (!Module.shell || !Module.shell.get_audio_dest_node)
			return 0;
		const ctx = Module.shell.get_audio_dest_node().context;
		return emscriptenRegisterAudioObject(ctx);
	});
	if (context) {
		emscripten_start_wasm_audio_worklet_thread_async(
			context, aw_stack, sizeof(aw_stack), aw_initialized, 0);
	}
}

EM_JS_DEPS(xsys35_midi_deps, "$emscriptenRegisterAudioObject,$emscriptenGetAudioObject");

static bool midi_initialize(int subdev) {
	(void)subdev;
	int rate = MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.get_audio_dest_node) {
			return Module.shell.get_audio_dest_node().context.sampleRate | 0;
		}
		return 44100;
	});
	if (rate > 0)
		g_sample_rate = rate;

	size_t sf_len = 0;
	const uint8_t *sf_data = retrom_get_soundfont_bytes(&sf_len);
	tsf *synth = build_synth_from_memory(sf_data, sf_len, g_sample_rate);
	tsf *old_synth = NULL;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	g_midi_initialized = true;
	g_soundfont_requested = false;
	if (synth) {
		old_synth = g_synth;
		g_synth = synth;
	}
	emscripten_lock_release(&midi_lock);
	if (old_synth)
		tsf_close(old_synth);

	if (!g_aw_started) {
		g_aw_started = true;
		em_proxying_queue *q = emscripten_proxy_get_system_queue();
		emscripten_proxy_async(q, emscripten_main_runtime_thread_id(), &start_midi_worklet_mainthread, NULL);
	}
	return true;
}

static void midi_stop(void) {
	tml_message *old_song = NULL;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	g_playing = false;
	g_paused = false;
	g_fade_active = false;
	g_fade_stop = false;
	g_cursor = NULL;
	old_song = g_song;
	g_song = NULL;
	g_msec = 0.0;
	if (g_synth)
		reset_channels(g_synth);
	emscripten_lock_release(&midi_lock);
	if (old_song)
		tml_free(old_song);
}

static void midi_exit(void) {
	midi_stop();
	tsf *old_synth = NULL;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	g_midi_initialized = false;
	g_soundfont_requested = false;
	old_synth = g_synth;
	g_synth = NULL;
	emscripten_lock_release(&midi_lock);
	if (old_synth)
		tsf_close(old_synth);
}

static void midi_reset(void) {
	midi_stop();
}

static bool midi_start(int no, int loop, const uint8_t *data, int datalen) {
	(void)no;
	if (!data || datalen <= 0)
		return false;

	tml_message *parsed = tml_load_memory(data, datalen);
	if (!parsed)
		return false;

	bool need_soundfont = false;
	tml_message *old_song = NULL;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	old_song = g_song;
	g_song = parsed;
	g_cursor = parsed;
	g_msec = 0.0;
	g_loops_remaining = loop <= 0 ? 0 : loop;
	g_paused = false;
	g_fade_active = false;
	g_fade_stop = false;
	g_fade_gain = 1.0f;
	if (g_synth) {
		reset_channels(g_synth);
	} else if (!g_soundfont_requested) {
		g_soundfont_requested = true;
		need_soundfont = true;
	}
	g_playing = true;
	emscripten_lock_release(&midi_lock);

	if (need_soundfont) {
		MAIN_THREAD_ASYNC_EM_ASM({
			if (Module.shell && Module.shell.request_soundfont) {
				Module.shell.request_soundfont();
			}
		});
	}

	if (old_song)
		tml_free(old_song);
	return true;
}

static void midi_pause(void) {
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	g_paused = true;
	emscripten_lock_release(&midi_lock);
}

static void midi_unpause(void) {
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	g_paused = false;
	emscripten_lock_release(&midi_lock);
}

static bool midi_get_playing_info(midiplaystate *st) {
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	st->in_play = g_playing;
	st->loc_ms = g_playing ? (int)g_msec : 0;
	emscripten_lock_release(&midi_lock);
	return true;
}

static int midi_getflag(int mode, int index) {
	(void)mode;
	(void)index;
	return 0;
}

static bool midi_setflag(int mode, int index, int val) {
	(void)mode;
	(void)index;
	(void)val;
	return false;
}

static bool midi_fadestart(int time, int volume, int stop) {
	float target = (float)volume / 100.0f;
	if (target < 0.0f) target = 0.0f;
	if (target > 1.0f) target = 1.0f;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	if (time <= 0 || !g_playing) {
		g_fade_gain = target;
		g_fade_active = false;
		g_fade_stop = false;
		if (stop) {
			g_playing = false;
			if (g_synth) tsf_note_off_all(g_synth);
		}
	} else {
		g_fade_start_gain = g_fade_gain;
		g_fade_target_gain = target;
		g_fade_elapsed_ms = 0.0;
		g_fade_duration_ms = (double)time;
		g_fade_stop = stop != 0;
		g_fade_active = true;
	}
	emscripten_lock_release(&midi_lock);
	return true;
}

static bool midi_fading(void) {
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	bool active = g_fade_active;
	emscripten_lock_release(&midi_lock);
	return active;
}

static void midi_fadestop(void) {
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	g_fade_active = false;
	g_fade_stop = false;
	emscripten_lock_release(&midi_lock);
}

static void midi_reapply_valance(void) {
	float v = (float)prv.volval[BGM_VOLVAL_CH] / 100.0f;
	if (v < 0.0f) v = 0.0f;
	if (v > 1.0f) v = 1.0f;
	emscripten_lock_busyspin_waitinf_acquire(&midi_lock);
	g_valance = v;
	emscripten_lock_release(&midi_lock);
}

mididevice_t midi_emscripten = {
	.init = midi_initialize,
	.exit = midi_exit,
	.reset = midi_reset,
	.start = midi_start,
	.stop = midi_stop,
	.pause = midi_pause,
	.unpause = midi_unpause,
	.getpos = midi_get_playing_info,
	.getflag = midi_getflag,
	.setflag = midi_setflag,
	.fadestart = midi_fadestart,
	.fading = midi_fading,
	.fadestop = midi_fadestop,
	.reapply_volume = midi_reapply_valance,
};
