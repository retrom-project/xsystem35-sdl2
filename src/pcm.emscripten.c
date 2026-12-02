/*
 * pcm.emscripten.c  PCM audio for Retrom Emscripten pthread + WebAudio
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

#include <stdlib.h>
#include <string.h>
#include <emscripten.h>

#include "portab.h"
#include "ald_manager.h"
#include "audio_meta.h"
#include "music_pcm.h"
#include "music_private.h"
#include "nact.h"
#include "retrom_host.h"

bool muspcm_init(int audio_buffer_size) {
	(void)audio_buffer_size;
	wai_load(nact->files.wai);
	return true;
}

static int pcm_channel(int no) {
	if (!wai_loaded())
		return SE_VOLVAL_CH;
	int ch = wai_mixch(no);
	if ((unsigned)ch >= 16)
		ch = 0;
	return ch;
}

void muspcm_exit(void) {
	muspcm_reset();
}

void muspcm_reset(void) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.reset();
	});
}

static bool pcm_load_bytes_sync(int slot, int cache_kind, int cache_no, const uint8_t *buf, uint32_t len, int ch) {
	if (retrom_is_shutting_down() || !buf || len == 0)
		return false;
	uint8_t *copy = malloc(len);
	if (!copy)
		return false;
	memcpy(copy, buf, len);
	retrom_pcm_load_begin();
	MAIN_THREAD_ASYNC_EM_ASM({
		const ptr = $3;
		const size = $4;
		const bytes = Module.HEAPU8.slice(ptr, ptr + size);
		_free(ptr);
		if (Module.shell && Module.shell.pcm) {
			Module.shell.pcm.loadBytes($0, $1, $2, bytes, $5).then(
				(ok) => _retrom_pcm_load_resolve(ok ? 1 : 0),
				() => _retrom_pcm_load_resolve(0)
			);
		} else {
			_retrom_pcm_load_resolve(0);
		}
	}, slot, cache_kind, cache_no, copy, len, ch);
	return retrom_pcm_load_wait() != 0;
}

static bool pcm_try_cached(int slot, int cache_kind, int cache_no, int ch) {
	return MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.pcm) {
			return Module.shell.pcm.loadCached($0, $1, $2, $3) ? 1 : 0;
		}
		return 0;
	}, slot, cache_kind, cache_no, ch) != 0;
}

bool muspcm_load_no(int slot, int no) {
	int ch = pcm_channel(no);
	if (pcm_try_cached(slot, 1, no, ch))
		return true;
	dridata *dfile = ald_getdata(DRIFILE_WAVE, no - 1);
	if (!dfile)
		return false;
	bool ok = pcm_load_bytes_sync(slot, 1, no, dfile->data, (uint32_t)dfile->size, ch);
	ald_freedata(dfile);
	return ok;
}

bool muspcm_load_bgm(int slot, int no) {
	if (pcm_try_cached(slot, 2, no, BGM_VOLVAL_CH))
		return true;
	dridata *dfile = ald_getdata(DRIFILE_BGM, no - 1);
	if (!dfile)
		return false;
	bool ok = pcm_load_bytes_sync(slot, 2, no, dfile->data, (uint32_t)dfile->size, BGM_VOLVAL_CH);
	ald_freedata(dfile);
	return ok;
}

bool muspcm_load_data(int slot, uint8_t *buf, uint32_t len) {
	return pcm_load_bytes_sync(slot, 0, 0, buf, len, SE_VOLVAL_CH);
}

bool muspcm_load_mixlr(int slot, int noL, int noR) {
	if (retrom_is_shutting_down())
		return false;
	dridata *dl = ald_getdata(DRIFILE_WAVE, noL - 1);
	dridata *dr = ald_getdata(DRIFILE_WAVE, noR - 1);
	if (!dl || !dr) {
		if (dl) ald_freedata(dl);
		if (dr) ald_freedata(dr);
		return false;
	}
	uint8_t *copyL = malloc(dl->size);
	uint8_t *copyR = malloc(dr->size);
	if (!copyL || !copyR) {
		free(copyL);
		free(copyR);
		ald_freedata(dl);
		ald_freedata(dr);
		return false;
	}
	memcpy(copyL, dl->data, dl->size);
	memcpy(copyR, dr->data, dr->size);
	uint32_t lenL = (uint32_t)dl->size;
	uint32_t lenR = (uint32_t)dr->size;
	ald_freedata(dl);
	ald_freedata(dr);

	retrom_pcm_load_begin();
	MAIN_THREAD_ASYNC_EM_ASM({
		const bytesL = Module.HEAPU8.slice($1, $1 + $2);
		const bytesR = Module.HEAPU8.slice($3, $3 + $4);
		_free($1);
		_free($3);
		if (Module.shell && Module.shell.pcm) {
			Module.shell.pcm.loadMixLR($0, bytesL, bytesR, $5).then(
				(ok) => _retrom_pcm_load_resolve(ok ? 1 : 0),
				() => _retrom_pcm_load_resolve(0)
			);
		} else {
			_retrom_pcm_load_resolve(0);
		}
	}, slot, copyL, lenL, copyR, lenR, SE_VOLVAL_CH);
	return retrom_pcm_load_wait() != 0;
}

void muspcm_unload(int slot) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.unload($0);
	}, slot);
}

bool muspcm_start(int slot, int loop) {
	return MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.pcm) return Module.shell.pcm.start($0, $1) ? 1 : 0;
		return 0;
	}, slot, loop) != 0;
}

void muspcm_stop(int slot) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.stop($0);
	}, slot);
}

void muspcm_fadeout(int slot, int msec) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.fadeout($0, $1);
	}, slot, msec);
}

void muspcm_pause(int slot) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.pause($0);
	}, slot);
}

void muspcm_unpause(int slot) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.resume($0);
	}, slot);
}

int muspcm_getpos(int slot) {
	return MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.pcm) return Module.shell.pcm.getPos($0) | 0;
		return 0;
	}, slot);
}

void muspcm_setvol(int slot, int lv) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.setVol($0, $1);
	}, slot, lv);
}

int muspcm_getwavelen(int slot) {
	int len = MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.pcm) return Module.shell.pcm.getWaveLen($0) | 0;
		return 0;
	}, slot);
	return len > 65535 ? 65535 : len;
}

bool muspcm_isplaying(int slot) {
	return MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.pcm) return Module.shell.pcm.isPlaying($0) ? 1 : 0;
		return 0;
	}, slot) != 0;
}

void muspcm_waitend(int slot) {
	while (!retrom_is_shutting_down() && muspcm_isplaying(slot)) {
		retrom_sleep_ms(16);
	}
}

void muspcm_reapply_valance(void) {
	int *copy = malloc(16 * sizeof(int));
	if (!copy) return;
	memcpy(copy, prv.volval, 16 * sizeof(int));
	MAIN_THREAD_ASYNC_EM_ASM({
		const ptr = $0;
		const arr = Module.HEAP32.slice(ptr >> 2, (ptr >> 2) + 16);
		_free(ptr);
		if (Module.shell && Module.shell.pcm) Module.shell.pcm.setValance(arr);
	}, copy);
}
