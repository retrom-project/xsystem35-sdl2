/*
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
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */
#include <stdint.h>
#include "unittest.h"
#include "hacks.h"
#include "retrom_frame_clock.h"
#include "scenario.h"
#include "scheduler.h"
#include "system.h"

enum gameId game_id = GAME_UNKNOWN;

static uint32_t mock_ticks = 0;
static int sleep_calls = 0;
static int last_sleep_ms = -1;
static int vsync_calls = 0;

uint32_t sys_get_ticks(void) {
	return mock_ticks;
}

void sys_sleep(int msec) {
	sleep_calls++;
	last_sleep_ms = msec;
	mock_ticks += msec > 0 ? (uint32_t)msec : 0;
	scheduler_on_event(SCHEDULER_EVENT_SLEEP);
}

void sys_wait_vsync(void) {
	vsync_calls++;
	last_sleep_ms = 16;
	mock_ticks += 16;
	scheduler_on_event(SCHEDULER_EVENT_SLEEP);
}

static void reset_mocks(void) {
	game_id = GAME_UNKNOWN;
	mock_ticks = 1000;
	sleep_calls = 0;
	last_sleep_ms = -1;
	vsync_calls = 0;
	sl_page = 1;
	sl_index = 0;
	scheduler_on_event(SCHEDULER_EVENT_SLEEP);
}

static void test_batch_draw_timer_loop_does_not_stall(void) {
	reset_mocks();

	// Simulate a script wipe loop (e.g. ZT 5 + WX strips, waiting only every 14 steps).
	for (int i = 0; i < 14; i++) {
		sl_index = 0x260c;
		scheduler_cmd_count++;
		scheduler_on_timer_check(10, i == 0);
		ASSERT_FALSE(is_yield_requested());

		scheduler_on_event(SCHEDULER_EVENT_DISPLAY_UPDATE);

		sl_index = 0x2636;
		scheduler_cmd_count++;
		scheduler_on_timer_check(10, false);
		ASSERT_FALSE(is_yield_requested());
	}

	// Entering the inner busy-wait loop (no DISPLAY_UPDATE inside) must yield on 2nd check
	// and sleep only until the next 10ms timer tick instead of a full 16ms vsync.
	sl_index = 0x265b;
	scheduler_cmd_count++;
	scheduler_on_timer_check(7, false);
	ASSERT_FALSE(is_yield_requested());

	scheduler_cmd_count++;
	scheduler_on_timer_check(7, false);
	ASSERT_TRUE(is_yield_requested());

	scheduler_yield();
	ASSERT_EQUAL(sleep_calls, 1);
	ASSERT_EQUAL(vsync_calls, 0);
	ASSERT_EQUAL(last_sleep_ms, 7);
	ASSERT_FALSE(is_yield_requested());
}

static void test_unthrottled_draw_timer_loop_still_yields_after_frame_budget(void) {
	reset_mocks();

	// Advance past the 16ms frame budget without sleeping.
	mock_ticks += 16;
	sl_index = 0x1000;
	scheduler_cmd_count++;
	scheduler_on_timer_check(10, true);
	scheduler_on_event(SCHEDULER_EVENT_DISPLAY_UPDATE);
	ASSERT_FALSE(is_yield_requested());

	scheduler_cmd_count++;
	scheduler_on_timer_check(10, true);
	ASSERT_TRUE(is_yield_requested());
}

static void test_timer_plus_input_loop_uses_timer_hint_in_either_order(void) {
	// Order 1: ZT 5 followed by IK (e.g. camera pan wait loop)
	reset_mocks();
	for (int iter = 0; iter < 2; iter++) {
		sl_index = 0x03fb;
		scheduler_cmd_count++;
		scheduler_on_timer_check(10, false);
		if (is_yield_requested())
			break;
		sl_index = 0x0400;
		scheduler_cmd_count++;
		scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
	}
	ASSERT_TRUE(is_yield_requested());
	scheduler_yield();
	ASSERT_EQUAL(sleep_calls, 1);
	ASSERT_EQUAL(vsync_calls, 0);
	ASSERT_EQUAL(last_sleep_ms, 10);

	// Order 2: IK followed by ZT 5 (IK hits input_bloom first, still respects ZT 5 hint)
	reset_mocks();
	for (int iter = 0; iter < 2; iter++) {
		sl_index = 0x0400;
		scheduler_cmd_count++;
		scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
		if (is_yield_requested())
			break;
		sl_index = 0x03fb;
		scheduler_cmd_count++;
		scheduler_on_timer_check(8, false);
	}
	ASSERT_TRUE(is_yield_requested());
	scheduler_yield();
	ASSERT_EQUAL(sleep_calls, 1);
	ASSERT_EQUAL(vsync_calls, 0);
	ASSERT_EQUAL(last_sleep_ms, 8);
}

static void test_timer_plus_input_50ms_wait_exits_without_extra_tick(void) {
	// Model exact System 3.x pan wait loop:
	//   ZT 1,0; WV; ZT 5,V2; while (V2 < 5) { ZT 5,V2; IK 6; }
	// Must complete in exactly 50ms (5 x 10ms), not 60ms from a stale IK bloom hit.
	reset_mocks();
	uint32_t base = mock_ticks;
	uint32_t last_val = 0xffffffffu;

	scheduler_on_event(SCHEDULER_EVENT_DISPLAY_UPDATE);
	sl_index = 0x03ed;
	scheduler_cmd_count++;
	uint32_t v2 = (mock_ticks - base) / 10;
	scheduler_on_timer_check(10 - (int)((mock_ticks - base) % 10), v2 != last_val);
	last_val = v2;

	int guard = 0;
	while (v2 < 5 && guard++ < 100) {
		sl_index = 0x03fb;
		scheduler_cmd_count++;
		uint32_t elapsed = mock_ticks - base;
		v2 = elapsed / 10;
		int next_tick = 10 - (int)(elapsed % 10);
		scheduler_on_timer_check(next_tick, v2 != last_val);
		last_val = v2;
		if (is_yield_requested()) {
			scheduler_yield();
		}

		sl_index = 0x0400;
		scheduler_cmd_count++;
		scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
		if (is_yield_requested()) {
			scheduler_yield();
		}
	}

	ASSERT_EQUAL((int)v2, 5);
	ASSERT_EQUAL((int)(mock_ticks - base), 50);
	ASSERT_EQUAL(sleep_calls, 5);
	ASSERT_EQUAL(vsync_calls, 0);
}

static void test_pure_input_loop_and_draw_input_loop_keep_vsync_yield(void) {
	// Pure idle input wait (no timer checked) -> sys_wait_vsync().
	reset_mocks();
	sl_index = 0x0500;
	scheduler_cmd_count++;
	scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
	ASSERT_FALSE(is_yield_requested());
	scheduler_cmd_count++;
	scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
	ASSERT_TRUE(is_yield_requested());
	scheduler_yield();
	ASSERT_EQUAL(vsync_calls, 1);
	ASSERT_EQUAL(sleep_calls, 0);

	// Draw + input polling loop without timers still yields via input_bloom.
	reset_mocks();
	sl_index = 0x0510;
	scheduler_cmd_count++;
	scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
	scheduler_on_event(SCHEDULER_EVENT_DISPLAY_UPDATE);
	scheduler_cmd_count++;
	scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
	ASSERT_TRUE(is_yield_requested());
	scheduler_yield();
	ASSERT_EQUAL(vsync_calls, 1);
	ASSERT_EQUAL(sleep_calls, 0);
}

static void test_game_hacks_preserve_upper_bound(void) {
	reset_mocks();
	game_id = GAME_AGAKE;
	sl_index = 0x0600;
	scheduler_cmd_count++;
	scheduler_on_timer_check(10, false);
	scheduler_cmd_count++;
	scheduler_on_timer_check(10, false);
	ASSERT_TRUE(is_yield_requested());
	scheduler_yield();
	ASSERT_EQUAL(sleep_calls, 1);
	ASSERT_EQUAL(last_sleep_ms, 6);

	reset_mocks();
	game_id = GAME_PERSIOM;
	sl_index = 0x0610;
	scheduler_cmd_count++;
	scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
	scheduler_cmd_count++;
	scheduler_on_event(SCHEDULER_EVENT_INPUT_CHECK_MISS);
	ASSERT_TRUE(is_yield_requested());
	scheduler_yield();
	ASSERT_EQUAL(sleep_calls, 1);
	ASSERT_EQUAL(last_sleep_ms, 10);
}

static void test_frame_clock_active_and_idle_rates(void) {
	RetromFrameClock clk;
	double t = 1000.0;

	// 1. Active 60Hz transition: 4ms render + 12.667ms sleep = 16.667ms -> 60 FPS exact.
	retrom_frame_clock_reset(&clk);
	retrom_frame_clock_on_resume(&clk, t);
	uint32_t frames = 0;
	for (int i = 0; i < 60; i++) {
		t += 4.0;
		frames += retrom_frame_clock_on_present(&clk, t);
		double s0 = t;
		t += 1000.0 / 60.0 - 4.0;
		frames += retrom_frame_clock_on_sleep(&clk, s0, t);
	}
	ASSERT_EQUAL((int)frames, 60);

	// 2. Fast 100Hz script burst (1ms render + 9ms sleep = 10ms) -> bounded to 60 FPS, no 100 FPS spike.
	retrom_frame_clock_reset(&clk);
	t = 2000.0;
	retrom_frame_clock_on_resume(&clk, t);
	frames = 0;
	for (int i = 0; i < 100; i++) {
		t += 1.0;
		frames += retrom_frame_clock_on_present(&clk, t);
		double s0 = t;
		t += 9.0;
		frames += retrom_frame_clock_on_sleep(&clk, s0, t);
	}
	ASSERT_EQUAL((int)frames, 60);

	// 3. Genuinely slow 30Hz render (33.33ms work, 0ms sleep): honestly reports 30 FPS.
	retrom_frame_clock_reset(&clk);
	t = 3000.0;
	retrom_frame_clock_on_resume(&clk, t);
	frames = 0;
	for (int i = 0; i < 30; i++) {
		t += 1000.0 / 30.0;
		frames += retrom_frame_clock_on_present(&clk, t);
	}
	ASSERT_EQUAL((int)frames, 30);

	// 4. Static idle screen with 0.3ms polling + 16ms sleep (~61.3 sleeps = 1000ms): steady 60 FPS.
	retrom_frame_clock_reset(&clk);
	t = 4000.0;
	retrom_frame_clock_on_resume(&clk, t);
	frames = 0;
	for (int i = 0; i < 100; i++) {
		double s0 = t + 0.3;
		double s1 = s0 + 9.7;
		frames += retrom_frame_clock_on_sleep(&clk, s0, s1);
		t = s1;
	}
	ASSERT_EQUAL((int)frames, 60);

	// 5. Heavy non-drawing CPU stall (40ms work + 16ms sleep = 56ms/iter): honestly reports < 25 FPS.
	retrom_frame_clock_reset(&clk);
	t = 5000.0;
	retrom_frame_clock_on_resume(&clk, t);
	frames = 0;
	for (int i = 0; i < 18; i++) {
		double s0 = t + 40.0;
		double s1 = s0 + 16.0;
		frames += retrom_frame_clock_on_sleep(&clk, s0, s1);
		t = s1;
	}
	ASSERT_TRUE(frames >= 18 && frames <= 22);

	// 6. Pause/resume excludes paused time completely.
	retrom_frame_clock_reset(&clk);
	t = 6000.0;
	retrom_frame_clock_on_resume(&clk, t);
	t += 5000.0; // paused for 5 seconds
	retrom_frame_clock_on_resume(&clk, t);
	t += 10.0;
	frames = retrom_frame_clock_on_present(&clk, t);
	ASSERT_EQUAL((int)frames, 0);
	frames += retrom_frame_clock_on_sleep(&clk, t, t + 6.67);
	ASSERT_EQUAL((int)frames, 1);
}

void scheduler_test(void) {
	test_batch_draw_timer_loop_does_not_stall();
	test_unthrottled_draw_timer_loop_still_yields_after_frame_budget();
	test_timer_plus_input_loop_uses_timer_hint_in_either_order();
	test_timer_plus_input_50ms_wait_exits_without_extra_tick();
	test_pure_input_loop_and_draw_input_loop_keep_vsync_yield();
	test_game_hacks_preserve_upper_bound();
	test_frame_clock_active_and_idle_rates();
}
