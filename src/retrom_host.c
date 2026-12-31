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

#ifdef __EMSCRIPTEN__

#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdl_compat.h"
#include <emscripten.h>
#include <emscripten/html5.h>
#include <emscripten/threading.h>

#include "retrom_frame_clock.h"
#include "retrom_host.h"
#include "retrom_wasmfs.h"

static _Atomic int32_t g_host_paused = 0;
static _Atomic int32_t g_host_shutdown = 0;
static _Atomic uint32_t g_frame_count = 0;
static _Atomic int32_t g_ready_sent = 0;
static RetromFrameClock g_frame_clock = {0};

static _Atomic int32_t g_dialog_state = 0; /* 0=idle, 1=pending, 2=resolved, -1=aborted */
static _Atomic int32_t g_dialog_result = 0;

static _Atomic int32_t g_pcm_load_state = 0; /* 0=idle, 1=pending, 2=resolved, -1=aborted */
static _Atomic int32_t g_pcm_load_result = 0;

static _Atomic int32_t g_screenshot_state = 0; /* 0=idle, 1=requested, 2=ready, -1=failed */
static uint8_t *g_screenshot_rgba = NULL;
static int g_screenshot_w = 0;
static int g_screenshot_h = 0;

EMSCRIPTEN_KEEPALIVE
void retrom_set_paused(int paused)
{
	int32_t next = paused ? 1 : 0;
	atomic_store_explicit(&g_host_paused, next, memory_order_release);
	if (!next) {
		emscripten_futex_wake((volatile void *)&g_host_paused, INT_MAX);
	}
}

EMSCRIPTEN_KEEPALIVE
void retrom_request_shutdown(void)
{
	atomic_store_explicit(&g_host_shutdown, 1, memory_order_release);
	atomic_store_explicit(&g_host_paused, 0, memory_order_release);
	emscripten_futex_wake((volatile void *)&g_host_paused, INT_MAX);

	if (atomic_load_explicit(&g_dialog_state, memory_order_acquire) == 1) {
		atomic_store_explicit(&g_dialog_result, 0, memory_order_release);
		atomic_store_explicit(&g_dialog_state, -1, memory_order_release);
		emscripten_futex_wake((volatile void *)&g_dialog_state, INT_MAX);
	}

	if (atomic_load_explicit(&g_pcm_load_state, memory_order_acquire) == 1) {
		atomic_store_explicit(&g_pcm_load_result, 0, memory_order_release);
		atomic_store_explicit(&g_pcm_load_state, -1, memory_order_release);
		emscripten_futex_wake((volatile void *)&g_pcm_load_state, INT_MAX);
	}

	retrom_content_abort();

	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = SDL_EVENT_QUIT;
	SDL_PushEvent(&ev);
}

bool retrom_is_paused(void)
{
	return atomic_load_explicit(&g_host_paused, memory_order_acquire) != 0;
}

bool retrom_is_shutting_down(void)
{
	return atomic_load_explicit(&g_host_shutdown, memory_order_acquire) != 0;
}

void retrom_fulfill_screenshot_if_requested(void)
{
	if (atomic_load_explicit(&g_screenshot_state, memory_order_acquire) != 1)
		return;

	free(g_screenshot_rgba);
	g_screenshot_rgba = NULL;
	g_screenshot_w = 0;
	g_screenshot_h = 0;

	retrom_capture_main_surface(&g_screenshot_rgba, &g_screenshot_w, &g_screenshot_h);
	if (g_screenshot_rgba && g_screenshot_w > 0 && g_screenshot_h > 0) {
		atomic_store_explicit(&g_screenshot_state, 2, memory_order_release);
	} else {
		atomic_store_explicit(&g_screenshot_state, -1, memory_order_release);
	}
}

bool retrom_check_pause_or_shutdown(void)
{
	if (atomic_load_explicit(&g_host_shutdown, memory_order_acquire))
		return true;

	bool was_paused = false;
	while (atomic_load_explicit(&g_host_paused, memory_order_acquire) &&
	       !atomic_load_explicit(&g_host_shutdown, memory_order_acquire)) {
		was_paused = true;
		retrom_fulfill_screenshot_if_requested();
		emscripten_futex_wait((volatile void *)&g_host_paused, 1, 25.0);
	}
	if (was_paused) {
		retrom_frame_clock_on_resume(&g_frame_clock, emscripten_get_now());
	}

	return atomic_load_explicit(&g_host_shutdown, memory_order_acquire) != 0;
}

void retrom_sleep_ms(int ms)
{
	if (ms <= 0) {
		retrom_check_pause_or_shutdown();
		retrom_fulfill_screenshot_if_requested();
		return;
	}
	int remaining = ms;
	while (remaining > 0) {
		if (retrom_check_pause_or_shutdown())
			return;
		int slice = remaining > 16 ? 16 : remaining;
		double t0 = emscripten_get_now();
		SDL_Delay((Uint32)slice);
		double t1 = emscripten_get_now();
		if (!retrom_is_paused()) {
			uint32_t ticks = retrom_frame_clock_on_sleep(&g_frame_clock, t0, t1);
			if (ticks > 0) {
				atomic_fetch_add_explicit(&g_frame_count, ticks, memory_order_relaxed);
			}
		} else {
			retrom_frame_clock_on_resume(&g_frame_clock, t1);
		}
		retrom_fulfill_screenshot_if_requested();
		remaining -= slice;
	}
}

EMSCRIPTEN_KEEPALIVE
void retrom_remove_event_listeners(void)
{
	emscripten_html5_remove_all_event_listeners();
}

void retrom_notify_exit(int code)
{
	retrom_save_flush_all();
	MAIN_THREAD_EM_ASM({
		if (typeof _retrom_remove_event_listeners === "function") {
			_retrom_remove_event_listeners();
		}
		if (Module.shell && Module.shell.on_exit) {
			Module.shell.on_exit($0);
		}
	}, code);
}

void retrom_notify_error(const char *msg)
{
	char *copy = strdup(msg ? msg : "xsystem35 error");
	MAIN_THREAD_EM_ASM({
		const s = UTF8ToString($0);
		_free($0);
		if (Module.shell && Module.shell.on_error) {
			Module.shell.on_error(s);
		}
	}, copy);
}

void retrom_notify_size(int width, int height)
{
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.on_size) {
			Module.shell.on_size($0, $1);
		}
	}, width, height);
}

void retrom_notify_ready(void)
{
	int32_t expected = 0;
	if (atomic_compare_exchange_strong_explicit(&g_ready_sent, &expected, 1,
	                                            memory_order_acq_rel, memory_order_acquire)) {
		MAIN_THREAD_ASYNC_EM_ASM({
			if (Module.shell && Module.shell.on_ready) {
				Module.shell.on_ready();
			}
		});
	}
}

void retrom_on_frame_presented(void)
{
	retrom_notify_ready();
	if (!retrom_is_paused()) {
		uint32_t delta = retrom_frame_clock_on_present(&g_frame_clock, emscripten_get_now());
		if (delta > 0) {
			atomic_fetch_add_explicit(&g_frame_count, delta, memory_order_relaxed);
		}
	}
	retrom_fulfill_screenshot_if_requested();
}

void retrom_on_tick(void)
{
	retrom_fulfill_screenshot_if_requested();
}

EMSCRIPTEN_KEEPALIVE
uint32_t retrom_get_frame_count(void)
{
	return atomic_load_explicit(&g_frame_count, memory_order_relaxed);
}

EMSCRIPTEN_KEEPALIVE
void retrom_dialog_resolve(int result)
{
	atomic_store_explicit(&g_dialog_result, (int32_t)result, memory_order_release);
	atomic_store_explicit(&g_dialog_state, 2, memory_order_release);
	emscripten_futex_wake((volatile void *)&g_dialog_state, INT_MAX);
}

int retrom_show_dialog(enum retrom_dialog_kind kind, const char *title_utf8, const char *message_utf8)
{
	if (retrom_is_shutting_down())
		return 0;

	char *title_copy = strdup(title_utf8 ? title_utf8 : "xsystem35");
	char *msg_copy = strdup(message_utf8 ? message_utf8 : "");

	atomic_store_explicit(&g_dialog_result, 0, memory_order_release);
	atomic_store_explicit(&g_dialog_state, 1, memory_order_release);

	MAIN_THREAD_ASYNC_EM_ASM({
		const title = UTF8ToString($1);
		const msg = UTF8ToString($2);
		_free($1);
		_free($2);
		if (Module.shell && Module.shell.show_dialog) {
			Module.shell.show_dialog($0, title, msg);
		} else {
			_retrom_dialog_resolve(0);
		}
	}, (int)kind, title_copy, msg_copy);

	while (atomic_load_explicit(&g_dialog_state, memory_order_acquire) == 1 &&
	       !atomic_load_explicit(&g_host_shutdown, memory_order_acquire)) {
		emscripten_futex_wait((volatile void *)&g_dialog_state, 1, 50.0);
	}

	int result = (int)atomic_load_explicit(&g_dialog_result, memory_order_acquire);
	atomic_store_explicit(&g_dialog_state, 0, memory_order_release);
	return result;
}

void retrom_pcm_load_begin(void)
{
	atomic_store_explicit(&g_pcm_load_result, 0, memory_order_release);
	atomic_store_explicit(&g_pcm_load_state, 1, memory_order_release);
}

EMSCRIPTEN_KEEPALIVE
void retrom_pcm_load_resolve(int ok)
{
	atomic_store_explicit(&g_pcm_load_result, ok ? 1 : 0, memory_order_release);
	atomic_store_explicit(&g_pcm_load_state, 2, memory_order_release);
	emscripten_futex_wake((volatile void *)&g_pcm_load_state, INT_MAX);
}

int retrom_pcm_load_wait(void)
{
	while (atomic_load_explicit(&g_pcm_load_state, memory_order_acquire) == 1 &&
	       !atomic_load_explicit(&g_host_shutdown, memory_order_acquire)) {
		emscripten_futex_wait((volatile void *)&g_pcm_load_state, 1, 25.0);
	}
	int ok = (int)atomic_load_explicit(&g_pcm_load_result, memory_order_acquire);
	atomic_store_explicit(&g_pcm_load_state, 0, memory_order_release);
	return ok;
}

EMSCRIPTEN_KEEPALIVE
void retrom_host_request_screenshot(void)
{
	atomic_store_explicit(&g_screenshot_state, 1, memory_order_release);
}

EMSCRIPTEN_KEEPALIVE
int retrom_host_get_screenshot_status(void)
{
	return (int)atomic_load_explicit(&g_screenshot_state, memory_order_acquire);
}

EMSCRIPTEN_KEEPALIVE
uint8_t *retrom_host_get_screenshot_ptr(void)
{
	return g_screenshot_rgba;
}

EMSCRIPTEN_KEEPALIVE
int retrom_host_get_screenshot_width(void)
{
	return g_screenshot_w;
}

EMSCRIPTEN_KEEPALIVE
int retrom_host_get_screenshot_height(void)
{
	return g_screenshot_h;
}

EMSCRIPTEN_KEEPALIVE
void retrom_host_free_screenshot(void)
{
	if (atomic_load_explicit(&g_screenshot_state, memory_order_acquire) != 1) {
		free(g_screenshot_rgba);
		g_screenshot_rgba = NULL;
		g_screenshot_w = 0;
		g_screenshot_h = 0;
		atomic_store_explicit(&g_screenshot_state, 0, memory_order_release);
	}
}

/* Override SDL2's SDL_assert.c so its Emscripten window.prompt() fallback is never linked. */
static SDL_AssertionHandler g_assert_handler = NULL;
static void *g_assert_userdata = NULL;

static SDL_assert_state retrom_default_assert_handler(const SDL_assert_data *data, void *userdata)
{
	(void)userdata;
	if (data) {
		fprintf(stderr, "SDL assertion ignored: %s (%s:%d %s)\n",
		        data->condition ? data->condition : "",
		        data->filename ? data->filename : "",
		        data->linenum,
		        data->function ? data->function : "");
	}
	return SDL_ASSERTION_IGNORE;
}

SDL_assert_state SDL_ReportAssertion(SDL_assert_data *data, const char *func, const char *file, int line)
{
	if (data) {
		data->function = func;
		data->filename = file;
		data->linenum = line;
		data->trigger_count++;
	}
	SDL_AssertionHandler h = g_assert_handler ? g_assert_handler : retrom_default_assert_handler;
	return h(data, g_assert_userdata);
}

void SDL_AssertionsQuit(void) {}

void SDL_SetAssertionHandler(SDL_AssertionHandler handler, void *userdata)
{
	g_assert_handler = handler;
	g_assert_userdata = userdata;
}

const SDL_assert_data *SDL_GetAssertionReport(void) { return NULL; }
void SDL_ResetAssertionReport(void) {}
SDL_AssertionHandler SDL_GetDefaultAssertionHandler(void) { return retrom_default_assert_handler; }

SDL_AssertionHandler SDL_GetAssertionHandler(void **userdata)
{
	if (userdata) *userdata = g_assert_userdata;
	return g_assert_handler ? g_assert_handler : retrom_default_assert_handler;
}

#endif /* __EMSCRIPTEN__ */
