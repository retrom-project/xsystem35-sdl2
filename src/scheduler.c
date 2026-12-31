/*
 * Copyright (C) 2025 <KichikuouChrome@gmail.com>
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
 *
*/
#include "scheduler.h"
#include "scenario.h"
#include "system.h"
#include "hacks.h"

bool scheduler_yield_requested;
int scheduler_cmd_count;

#define BLOOM_FILTER_HASHES 4
#define SCHEDULER_FRAME_BUDGET_MS 16

static int prev_cmd_count = -1;
static uint64_t input_bloom = 0;
static uint64_t timer_bloom = 0;
static uint32_t last_sleep_ticks = 0;
static bool last_sleep_initialized = false;
static int timer_yield_hint_ms = 0;

// Knuth's multiplicative hash.
static uint32_t hash(uint32_t x, int s) {
	return (x * 2654435761ULL) >> s;
}

static uint64_t scenario_bloom_bits(void) {
	uint32_t h1 = hash(sl_getPage(), 7);
	uint32_t h2 = hash(sl_getIndex(), 15);
	uint64_t bits = 0;
	for (int i = 0; i < BLOOM_FILTER_HASHES; i++) {
		uint32_t h = (h1 + (i + 1) * h2) % 64;
		bits |= 1ULL << h;
	}
	return bits;
}

/*
 * System 3.x games are basically driven by busy loops that repeatedly check
 * the state of input devices or timers until their state changes. On modern
 * computers such loops waste power, and in emscripten SDL events are not
 * queued until we call emscripten_sleep(). This function detects such busy
 * loops and schedules a yield.
*/
void scheduler_on_event(enum scheduler_event event) {
	switch (event) {
	case SCHEDULER_EVENT_SLEEP:
		scheduler_yield_requested = false;
		input_bloom = 0;
		timer_bloom = 0;
		scheduler_cmd_count = 0;
		prev_cmd_count = -1;
		timer_yield_hint_ms = 0;
		last_sleep_ticks = sys_get_ticks();
		last_sleep_initialized = true;
		break;

	case SCHEDULER_EVENT_DISPLAY_UPDATE: {
		// Real screen drawing occurred. Clear timer busy-loop detection while
		// still within the current 16ms frame budget so loops that timestamp
		// batches of draw commands (e.g. ZT 5 + WX wipe loops) are not stalled
		// every 2 iterations. Once >= 16ms elapses, allow yielding so unthrottled
		// draw+timer loops still present frames at >= 60 Hz.
		uint32_t now = sys_get_ticks();
		if (!last_sleep_initialized) {
			last_sleep_ticks = now;
			last_sleep_initialized = true;
		}
		if (now - last_sleep_ticks < SCHEDULER_FRAME_BUDGET_MS) {
			timer_bloom = 0;
			timer_yield_hint_ms = 0;
		}
		break;
	}

	case SCHEDULER_EVENT_INPUT_CHECK_MISS:
	case SCHEDULER_EVENT_INPUT_CHECK_HIT:
	case SCHEDULER_EVENT_TIMER_CHECK:
	case SCHEDULER_EVENT_TIMER_CHECK_HIT:
	case SCHEDULER_EVENT_AUDIO_CHECK:
	case SCHEDULER_EVENT_VA_STATUS_CHECK:
		// A single Sys3x command may generate multiple scheduler events.
		// Deduplicate them.
		if (prev_cmd_count == scheduler_cmd_count)
			break;
		prev_cmd_count = scheduler_cmd_count;

		if (event == SCHEDULER_EVENT_INPUT_CHECK_HIT ||
		    event == SCHEDULER_EVENT_TIMER_CHECK_HIT) {
			// Input or timer state changed; let the script react and test
			// loop exit conditions before yielding again.
			input_bloom = 0;
			timer_bloom = 0;
			timer_yield_hint_ms = 0;
		} else if (event == SCHEDULER_EVENT_TIMER_CHECK) {
			uint64_t bits = scenario_bloom_bits();
			if ((timer_bloom & bits) == bits) {
				request_yield();
				timer_bloom = 0;
			} else {
				timer_bloom |= bits;
			}
		} else {
			uint64_t bits = scenario_bloom_bits();
			if ((input_bloom & bits) == bits) {
				request_yield();
				input_bloom = 0;
			} else {
				input_bloom |= bits;
			}
		}
		break;
	}
}

void scheduler_on_timer_check(int next_tick_ms, bool changed) {
	uint32_t now = sys_get_ticks();
	if (!last_sleep_initialized) {
		last_sleep_ticks = now;
		last_sleep_initialized = true;
	}
	if (changed && (now - last_sleep_ticks < SCHEDULER_FRAME_BUDGET_MS)) {
		scheduler_on_event(SCHEDULER_EVENT_TIMER_CHECK_HIT);
		return;
	}
	if (next_tick_ms > 0) {
		int clamped = next_tick_ms > SCHEDULER_FRAME_BUDGET_MS ? SCHEDULER_FRAME_BUDGET_MS : next_tick_ms;
		if (timer_yield_hint_ms == 0 || clamped < timer_yield_hint_ms) {
			timer_yield_hint_ms = clamped;
		}
	}
	scheduler_on_event(SCHEDULER_EVENT_TIMER_CHECK);
}

void scheduler_yield(void) {
	int sleep_ms = timer_yield_hint_ms;
	switch (game_id) {
	case GAME_AGAKE:
		// The slot game runs in a 6ms-cycle loop.
		if (sleep_ms == 0 || sleep_ms > 6)
			sleep_ms = 6;
		break;
	case GAME_PERSIOM:
		// The slot game runs in a 10ms-cycle loop.
		if (sleep_ms == 0 || sleep_ms > 10)
			sleep_ms = 10;
		break;
	default:
		break;
	}
	if (sleep_ms > 0 && sleep_ms < SCHEDULER_FRAME_BUDGET_MS) {
		sys_sleep(sleep_ms);
	} else {
		sys_wait_vsync();
	}
}
