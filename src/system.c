/*
 * Copyright (C) 2025 kichikuou <KichikuouChrome@gmail.com>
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

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "system.h"
#include "sdl_compat.h"
#include "debugger.h"
#include "gfx.h"
#include "scheduler.h"

#ifdef __ANDROID__
#include <android/log.h>
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include "retrom_host.h"
#endif

#ifdef DEBUG
#define DEBUGLEVEL 2
#else
#define DEBUGLEVEL 0
#endif /* DEBUG */

static int debuglv = DEBUGLEVEL;

void sys_set_debug_level(int level) {
	debuglv = level;
}

void sys_message(int lv, char *format, ...) {
	if (debuglv < lv)
		return;

	va_list args;
	va_start(args, format);

#ifdef __ANDROID__
	const int prio_table[] = {
		ANDROID_LOG_FATAL,
		ANDROID_LOG_ERROR,
		ANDROID_LOG_WARN,
		ANDROID_LOG_INFO,
		ANDROID_LOG_INFO,
		ANDROID_LOG_VERBOSE,
	};
	int prio = prio_table[min(lv, 5)];
	__android_log_vprint(prio, "xsystem35", format, args);
#else
	if (!dbg_console_vprintf(lv, format, args))
		vfprintf(stderr, format, args);
#endif
	va_end(args);
}

void sys_error(char *format, ...) {
	char buf[512];
	va_list args;
	
	va_start(args, format);
	vsnprintf(buf, sizeof buf, format, args);
	va_end(args);
#ifdef __EMSCRIPTEN__
	fprintf(stderr, "xsystem35 error: %s\n", buf);
	retrom_notify_error(buf);
	sys35_remove();
	retrom_notify_exit(1);
#else
	sys_show_message_box(MESSAGEBOX_ERROR, "xsystem35", buf);
	sys35_remove();
#endif
	exit(1);
}

void sys_exit(int code) {
	sys35_remove();
#ifdef __EMSCRIPTEN__
	retrom_notify_exit(code);
#endif
	exit(code);
}

uint32_t sys_get_ticks(void) {
	return SDL_GetTicks();
}

static void sleep_until_deadline(int msec) {
	uint32_t deadline = sys_get_ticks() + (msec > 0 ? (uint32_t)msec : 0);
	gfx_updateScreen();
	dbg_onsleep();
	int32_t remaining = (int32_t)(deadline - sys_get_ticks());
	if (remaining > 0) {
#ifdef __EMSCRIPTEN__
		retrom_sleep_ms(remaining);
#else
		SDL_Delay((Uint32)remaining);
#endif
	}
#ifdef __EMSCRIPTEN__
	else {
		retrom_check_pause_or_shutdown();
		retrom_fulfill_screenshot_if_requested();
	}
#endif
	scheduler_on_event(SCHEDULER_EVENT_SLEEP);
}

void sys_sleep(int msec) {
	sleep_until_deadline(msec);
}

void sys_wait_vsync(void) {
	sleep_until_deadline(16);
}

void sys_show_message_box(enum messagebox_type type, const char* title_utf8, const char* message_utf8) {
#ifdef __EMSCRIPTEN__
	enum retrom_dialog_kind kind = RETROM_DIALOG_INFO;
	if (type == MESSAGEBOX_ERROR)
		kind = RETROM_DIALOG_ERROR;
	retrom_show_dialog(kind, title_utf8 ? title_utf8 : "xsystem35", message_utf8 ? message_utf8 : "");
#else
	uint32_t flags = 0;
	switch (type) {
	case MESSAGEBOX_ERROR: flags = SDL_MESSAGEBOX_ERROR; break;
	case MESSAGEBOX_WARNING: flags = SDL_MESSAGEBOX_WARNING; break;
	case MESSAGEBOX_INFO: flags = SDL_MESSAGEBOX_INFORMATION; break;
	}
	SDL_ShowSimpleMessageBox(flags, title_utf8, message_utf8, gfx_getWindow());
#endif
}
