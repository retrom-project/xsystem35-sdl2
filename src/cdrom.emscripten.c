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
#include "music_private.h"
#include "scheduler.h"
#include "system.h"

#define MAX_PLAYLIST_TRACKS 256
#define MAX_AUDIO_TRACK_BYTES (96L * 1024L * 1024L)
static char *g_tracks[MAX_PLAYLIST_TRACKS];
static bool g_enabled = false;

static void clear_playlist(void) {
	for (int i = 0; i < MAX_PLAYLIST_TRACKS; i++) {
		free(g_tracks[i]);
		g_tracks[i] = NULL;
	}
	prv.cd_maxtrk = 0;
	g_enabled = false;
}

static bool cdrom_init(char *playlist) {
	clear_playlist();
	const char *path = (playlist && *playlist) ? playlist : DEFAULT_PLAYLIST_PATH;
	FILE *fp = fopen(path, "r");
	if (fp) {
		// playlist.txt: line 1 is the data track; audio tracks start at track 2.
		char skip[512];
		if (!fgets(skip, sizeof(skip), fp)) {
			fclose(fp);
			return false;
		}
	} else {
		// _inmm.ini lists audio tracks starting immediately at track 2.
		fp = fopen("_inmm.ini", "r");
	}
	if (!fp)
		return false;

	char line[512];
	for (int track = 2; track < MAX_PLAYLIST_TRACKS; track++) {
		if (!fgets(line, sizeof(line), fp))
			break;
		char *start = line;
		if (track == 2 && (unsigned char)start[0] == 0xef &&
		    (unsigned char)start[1] == 0xbb && (unsigned char)start[2] == 0xbf) {
			start += 3;
		}
		for (char *p = start; *p; p++) {
			if (*p == '\\') *p = '/';
			else if (*p == '\r' || *p == '\n') { *p = '\0'; break; }
		}
		if (start[0]) {
			g_tracks[track] = strdup(start);
			prv.cd_maxtrk = track;
		}
	}
	fclose(fp);
	g_enabled = prv.cd_maxtrk >= 2;
	return g_enabled;
}

static void cdrom_reapply_volume(void) {
	int vol = prv.volval[BGM_VOLVAL_CH];
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.cdPlayer) {
			Module.shell.cdPlayer.setValance($0);
		}
	}, vol);
}

static bool cdrom_start(int trk, int loop) {
	if (!g_enabled || trk < 2 || trk >= MAX_PLAYLIST_TRACKS || !g_tracks[trk])
		return false;

	int want_loop = (loop == 0) ? 1 : 0;
	cdrom_reapply_volume();

	int hit = MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.cdPlayer && Module.shell.cdPlayer.playCached) {
			return Module.shell.cdPlayer.playCached($0, $1) ? 1 : 0;
		}
		return 0;
	}, trk, want_loop);
	if (hit)
		return true;

	FILE *fp = fopen(g_tracks[trk], "rb");
	if (!fp)
		return false;
	fseek(fp, 0, SEEK_END);
	long sz = ftell(fp);
	if (sz <= 0 || sz > MAX_AUDIO_TRACK_BYTES) {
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
	}, trk, buf, (uint32_t)sz, want_loop);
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
	return g_enabled;
}

static bool cdrom_fadestart(int time, int volume, int stop) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.cdPlayer && Module.shell.cdPlayer.fade) {
			Module.shell.cdPlayer.fade($0, $1 / 100, $2 !== 0);
		}
	}, time, volume, stop);
	return true;
}

static bool cdrom_fading(void) {
	scheduler_on_event(SCHEDULER_EVENT_AUDIO_CHECK);
	return MAIN_THREAD_EM_ASM_INT({
		if (Module.shell && Module.shell.cdPlayer && Module.shell.cdPlayer.isFading) {
			return Module.shell.cdPlayer.isFading() ? 1 : 0;
		}
		return 0;
	}) != 0;
}

static void cdrom_fadestop(void) {
	MAIN_THREAD_ASYNC_EM_ASM({
		if (Module.shell && Module.shell.cdPlayer && Module.shell.cdPlayer.stopFade) {
			Module.shell.cdPlayer.stopFade();
		}
	});
}

cdromdevice_t cdrom_emscripten = {
	.init = cdrom_init,
	.exit = cdrom_exit,
	.reset = cdrom_reset,
	.start = cdrom_start,
	.stop = cdrom_stop,
	.getpos = cdrom_getPlayingInfo,
	.is_available = cdrom_is_available,
	.reapply_volume = cdrom_reapply_volume,
	.fadestart = cdrom_fadestart,
	.fading = cdrom_fading,
	.fadestop = cdrom_fadestop,
};
