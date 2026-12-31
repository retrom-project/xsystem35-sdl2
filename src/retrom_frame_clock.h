/* Copyright (C) 2026 Retrom Project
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

#ifndef XSYSTEM35_RETROM_FRAME_CLOCK_H
#define XSYSTEM35_RETROM_FRAME_CLOCK_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Exact fixed-point 60 Hz frame clock:
 *   1 ms    = 60 units
 *   1 frame = 1000 units (1000 / 60 ms = 16.666... ms, exact)
 *
 * Properties:
 * - Caps credit per presented frame to 1 frame (1000 units), so genuinely slow
 *   renders (>16.67ms/frame) honestly report their true reduced FPS.
 * - Bounds rapid >60 Hz script bursts (e.g. 10ms ZT 5 wipes) to wall-clock
 *   60 Hz so the Retrom HUD stays steady at 60 FPS instead of spiking to 85-100.
 * - Accounts for short non-drawing script polling overhead (<= 2ms) before
 *   sleep slices so idle/dialogue/timer-wait loops stay dead-on 60.0 FPS while
 *   heavy non-drawing CPU stalls honestly drop reported FPS.
 */
#define RETROM_FRAME_CLOCK_UNITS_PER_MS      60
#define RETROM_FRAME_CLOCK_UNITS_PER_FRAME   1000
#define RETROM_FRAME_CLOCK_MAX_PRE_SLEEP_MS  2.0
#define RETROM_FRAME_CLOCK_MAX_SLEEP_SLICE_MS 100.0

typedef struct {
	int64_t accum_units;
	double last_event_ms;
	bool initialized;
} RetromFrameClock;

static inline void retrom_frame_clock_reset(RetromFrameClock *clk) {
	clk->accum_units = 0;
	clk->last_event_ms = 0.0;
	clk->initialized = false;
}

static inline void retrom_frame_clock_on_resume(RetromFrameClock *clk, double now_ms) {
	clk->last_event_ms = now_ms;
	clk->initialized = true;
}

static inline uint32_t retrom_frame_clock_drain(RetromFrameClock *clk) {
	uint32_t ticks = 0;
	while (clk->accum_units >= RETROM_FRAME_CLOCK_UNITS_PER_FRAME) {
		clk->accum_units -= RETROM_FRAME_CLOCK_UNITS_PER_FRAME;
		ticks++;
	}
	return ticks;
}

/*
 * Records a real presented video frame at timestamp now_ms.
 * Credits active render/work time up to at most 1 frame (1000 units).
 */
static inline uint32_t retrom_frame_clock_on_present(RetromFrameClock *clk, double now_ms) {
	if (!clk->initialized) {
		clk->last_event_ms = now_ms;
		clk->initialized = true;
		return 1;
	}
	double work_ms = now_ms - clk->last_event_ms;
	clk->last_event_ms = now_ms;
	if (work_ms < 0.0)
		work_ms = 0.0;
	int64_t work_units = (int64_t)(work_ms * RETROM_FRAME_CLOCK_UNITS_PER_MS + 0.5);
	if (work_units > RETROM_FRAME_CLOCK_UNITS_PER_FRAME)
		work_units = RETROM_FRAME_CLOCK_UNITS_PER_FRAME;
	clk->accum_units += work_units;
	return retrom_frame_clock_drain(clk);
}

/*
 * Records a non-paused sleep slice [sleep_start_ms, sleep_end_ms].
 */
static inline uint32_t retrom_frame_clock_on_sleep(RetromFrameClock *clk,
                                                   double sleep_start_ms,
                                                   double sleep_end_ms) {
	double pre_work_ms = 0.0;
	if (clk->initialized && sleep_start_ms > clk->last_event_ms) {
		pre_work_ms = sleep_start_ms - clk->last_event_ms;
		if (pre_work_ms > RETROM_FRAME_CLOCK_MAX_PRE_SLEEP_MS)
			pre_work_ms = RETROM_FRAME_CLOCK_MAX_PRE_SLEEP_MS;
	}
	double sleep_ms = sleep_end_ms - sleep_start_ms;
	if (sleep_ms < 0.0)
		sleep_ms = 0.0;
	if (sleep_ms > RETROM_FRAME_CLOCK_MAX_SLEEP_SLICE_MS)
		sleep_ms = RETROM_FRAME_CLOCK_MAX_SLEEP_SLICE_MS;
	clk->last_event_ms = sleep_end_ms;
	clk->initialized = true;

	int64_t add_units = (int64_t)((pre_work_ms + sleep_ms) * RETROM_FRAME_CLOCK_UNITS_PER_MS + 0.5);
	clk->accum_units += add_units;
	return retrom_frame_clock_drain(clk);
}

#endif /* XSYSTEM35_RETROM_FRAME_CLOCK_H */
