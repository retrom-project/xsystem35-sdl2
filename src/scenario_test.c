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
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */
#include <stdlib.h>
#include "unittest.h"
#include "savedata.h"
#include "scenario.h"
#include "variable.h"

static int restored_loc_x = -1;
static int restored_loc_y = -1;
static int restored_loc_calls = 0;
static uint8_t restored_color_type = 0;
static uint8_t restored_color_val = 0;
static uint8_t restored_size_type = 0;
static int restored_size_val = 0;

void msg_setMessageLocation(int x, int y) {
	restored_loc_x = x;
	restored_loc_y = y;
	restored_loc_calls++;
}

void sl_restoreTextColor(uint8_t type, uint8_t color) {
	restored_color_type = type;
	restored_color_val = color;
}

void sl_restoreTextSize(uint8_t type, int size) {
	restored_size_type = type;
	restored_size_val = size;
}

static void text_loc_push_pop_test(void) {
	restored_loc_x = -1;
	restored_loc_y = -1;
	restored_loc_calls = 0;

	// Push distinct X and Y via TPP (sl_pushTextLoc) and pop via TOP (sl_popState).
	sl_pushTextLoc(320, 180);
	sl_popState(STACK_TEXTLOC);
	ASSERT_EQUAL(restored_loc_calls, 1);
	ASSERT_EQUAL(restored_loc_x, 320);
	ASSERT_EQUAL(restored_loc_y, 180);

	// Verify nested pushes restore in exact LIFO order without swapping X and Y.
	sl_pushTextLoc(12, 34);
	sl_pushTextLoc(560, 420);
	sl_popState(STACK_TEXTLOC);
	ASSERT_EQUAL(restored_loc_x, 560);
	ASSERT_EQUAL(restored_loc_y, 420);
	sl_popState(STACK_TEXTLOC);
	ASSERT_EQUAL(restored_loc_x, 12);
	ASSERT_EQUAL(restored_loc_y, 34);

	// Verify save/load stack round-trip preserves STACK_TEXTLOC X/Y order.
	sl_pushTextLoc(111, 222);
	sl_pushTextColor(2, 7);
	sl_pushTextSize(1, 24);
	int saved_size = 0;
	uint8_t *saved = sl_saveStack(SAVEFMT_SYS38, &saved_size);
	ASSERT_TRUE(saved != NULL && saved_size > 0);

	sl_clearStack(false);
	sl_loadStack(SAVEFMT_SYS38, saved, saved_size);
	free(saved);

	// Tag mismatch must be a no-op (leaving STACK_TEXTSIZE on top).
	restored_loc_calls = 0;
	sl_popState(STACK_TEXTLOC);
	ASSERT_EQUAL(restored_loc_calls, 0);

	sl_popState(STACK_TEXTSIZE);
	ASSERT_EQUAL(restored_size_type, 1);
	ASSERT_EQUAL(restored_size_val, 24);

	sl_popState(STACK_TEXTCOLOR);
	ASSERT_EQUAL(restored_color_type, 2);
	ASSERT_EQUAL(restored_color_val, 7);

	sl_popState(STACK_TEXTLOC);
	ASSERT_EQUAL(restored_loc_calls, 1);
	ASSERT_EQUAL(restored_loc_x, 111);
	ASSERT_EQUAL(restored_loc_y, 222);
}

void scenario_test(void) {
	v_init();
	text_loc_push_pop_test();
	v_reset();
}
