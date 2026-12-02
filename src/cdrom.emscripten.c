/*
 * cdrom.emscripten.c  CD-ROM / playlist.txt playback for Retrom Emscripten
 *
 * Copyright (C) 2017 <KichikuouChrome@gmail.com>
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <emscripten.h>
#include "portab.h"
#include "cdrom.h"
#include "scheduler.h"
#include "system.h"

#define MAX_PLAYLIST_TRACKS 100
static char *g_tracks[MAX_PLAYLIST_TRACKS];
static int g_num_tracks = 0;

static void clear_playlist(void) {
	for (int i = 0; i < g_num_tracks; i++) {
		free(g_tracks[i]);
		g_tracks[i] = NULL;
	}
	g_num_tracks = 0;
}

static bool cdrom_init(char *playlist) {
	clear_playlist();
	const char *path = (playlist && *playlist) ? playlist : "playlist.txt";
	FILE *fp = fopen(path, "r");
	if (!fp)
		return true;
	char line[512];
	while (g_num_tracks < MAX_PLAYLIST_TRACKS && fgets(line, sizeof(line), fp)) {
		for (char *p = line; *p; p++) {
			if (*p == '\\') *p = '/';
			else if (*p == '\r' || *p == '\n') { *p = '\0'; break; }
		}
		g_tracks[g_num_tracks++] = line[0] ? strdup(line) : NULL;
	}
	fclose(fp);
	return true;
}

static bool cdrom_start(int trk, int loop) {
	if (trk <= 0 || trk > g_num_tracks || !g_tracks[trk - 1])
		return false;
	FILE *fp = fopen(g_tracks[trk - 1], "rb");
	if (!fp)
		return false;
	fseek(fp, 0, SEEK_END);
	long sz = ftell(fp);
	if (sz <= 0 || sz > 64 * 1024 * 1024) {
		fclose(fp);
		return false;
	}
	uint8_t *buf = malloc((size_t)sz);
	if (!buf) {
		fclose(fp);
		return false;
	}
	fseek(fp, 0, SEEK_SET);
	if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
		free(buf);
		fclose(fp);
		return false;
	}
	fclose(fp);

	MAIN_THREAD_ASYNC_EM_ASM({
		const bytes = Module.HEAPU8.slice($1, $1 + $2);
		_free($1);
		if (Module.shell && Module.shell.cdPlayer) {
			Module.shell.cdPlayer.playBytes($0, bytes, $3);
		}
	}, trk, buf, (uint32_t)sz, loop == 0 ? 1 : 0);
	return true;
}

static void cdrom_stop(void) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.cdPlayer) Module.shell.cdPlayer.stop(0);
	});
}

static void cdrom_exit(void) {
	cdrom_stop();
	clear_playlist();
}

static void cdrom_reset(void) {
	cdrom_stop();
}

static bool cdrom_getPlayingInfo(cd_time *info) {
	scheduler_on_event(SCHEDULER_EVENT_AUDIO_CHECK);
	int t = MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.cdPlayer) return Module.shell.cdPlayer.getPosition() | 0;
		return 0;
	});
	if (!t)
		return false;
	info->t = t & 0xff;
	t >>= 8;
	info->f = t % CD_FPS;
	t /= CD_FPS;
	info->s = t % 60;
	info->m = t / 60;
	return true;
}

static bool cdrom_is_available(void) {
	for (int i = 1; i < g_num_tracks; i++) {
		if (g_tracks[i]) return true;
	}
	return false;
}

cdromdevice_t cdrom_emscripten = {
	.init = cdrom_init,
	.exit = cdrom_exit,
	.reset = cdrom_reset,
	.start = cdrom_start,
	.stop = cdrom_stop,
	.getpos = cdrom_getPlayingInfo,
	.is_available = cdrom_is_available,
};
