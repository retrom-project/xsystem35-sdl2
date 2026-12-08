/*
 * bgm.emscripten.c  BGM (*BA.ALD) Retrom Emscripten implementation
 *
 * Copyright (C) 2021 <KichikuouChrome@gmail.com>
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
#include "bgm.h"
#include "music_private.h"
#include "nact.h"
#include "retrom_host.h"
#include "system.h"

static DRIFILETYPE g_bgm_type = DRIFILE_BGM;
static int g_bgm_base_no = 0;

bool musbgm_init(DRIFILETYPE type, int base_no) {
	g_bgm_type = type;
	g_bgm_base_no = base_no;
	if (type == DRIFILE_BGM)
		return bgi_read(nact->files.bgi);
	return true;
}

void musbgm_exit(void) {
	musbgm_stopall(0);
}

void musbgm_reset(void) {
	musbgm_stopall(0);
}

bool musbgm_play(int no, int time, int vol, int loop_count) {
	dridata *dfile = ald_getdata(g_bgm_type, g_bgm_base_no + no - 1);
	if (!dfile || dfile->size <= 0) {
		if (dfile) ald_freedata(dfile);
		return false;
	}
	uint8_t *copy = malloc(dfile->size);
	if (!copy) {
		ald_freedata(dfile);
		return false;
	}
	memcpy(copy, dfile->data, dfile->size);
	uint32_t len = (uint32_t)dfile->size;
	ald_freedata(dfile);

	MAIN_THREAD_ASYNC_EM_ASM({
		const bytes = Module.HEAPU8.slice($1, $1 + $2);
		_free($1);
		if (Module.shell && Module.shell.cdPlayer) {
			Module.shell.cdPlayer.playBytes($0, bytes, $5);
			Module.shell.cdPlayer.fade($3, $4 / 100, false);
		}
	}, no, copy, len, time * 10, vol, loop_count == 0 ? 1 : 0);
	return true;
}

void musbgm_stop(int no, int time) {
	(void)no;
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.cdPlayer) Module.shell.cdPlayer.stop($0);
	}, time * 10);
}

void musbgm_fade(int no, int time, int vol) {
	(void)no;
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.cdPlayer) Module.shell.cdPlayer.fade($0, $1 / 100);
	}, time * 10, vol);
}

int musbgm_getpos(int no) {
	int t = MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.cdPlayer) return Module.shell.cdPlayer.getPosition() | 0;
		return 0;
	});
	if (!t || (t & 0xff) != no)
		return 0;
	return (t >> 8) * 100 / 75;
}

int musbgm_getlen(int no) {
	bgi_t *bgi = bgi_find(no);
	if (!bgi) return 0;
	return bgi->len / 441;
}

bool musbgm_isplaying(int no) {
	int t = MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.cdPlayer) return Module.shell.cdPlayer.getPosition() | 0;
		return 0;
	});
	return (t & 0xff) == no;
}

void musbgm_stopall(int time) {
	musbgm_stop(0, time);
}

void musbgm_wait(int no, int timeout) {
	for (int i = 0; i * 16 < timeout * 10; i++) {
		if (retrom_is_shutting_down() || !musbgm_isplaying(no))
			break;
		sys_wait_vsync();
	}
}

void musbgm_reapply_valance(void) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.cdPlayer) Module.shell.cdPlayer.setValance($0);
	}, prv.volval[BGM_VOLVAL_CH]);
}
