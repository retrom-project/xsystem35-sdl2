/*
 * Synthetic regression tests for Wave 3 bytecode/module audit fixes.
 * Zero copyrighted assets: all scenarios, surfaces, and audio states are synthetic.
 *
 * Copyright (C) 2026 Retrom Project
 * GPL-2.0-or-later
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "portab.h"
#include "sdl_compat.h"
#include "unittest.h"
#include "nact.h"
#include "variable.h"
#include "scenario.h"
#include "cali.h"
#include "modules.h"
#include "input.h"
#include "input_modal.h"
#include "music.h"
#include "music_private.h"
#include "filecheck.h"
#include "ags.h"
#include "Gpx/surface.h"
#include "cmd_check.h"

/* Real production symbols under test */
extern const Module module_ShCalc;
extern const Module module_ShArray;
extern const Module module_ShString;
extern const Module module_ShPort;
extern const Module module_ShGraph;
extern const Module module_ShSound;
extern const Module module_MsgSkip;
extern const Module module_Gpx;

/* -------------------------------------------------------------------------
 * Minimal runtime stubs (recording calls for assertions)
 * ------------------------------------------------------------------------- */

static NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;
bool daiakuji_cx_hack = false;
bool RawKeyInfo[NUM_KEYCODES];

static int stub_msgbox_calls = 0;
static int stub_msgskip_init_calls = 0;
static char stub_msgskip_path[256];

static int stub_pcm_start_calls = 0;
static int stub_pcm_last_start_slot = -1;
static int stub_pcm_last_start_loop = -99;
static int stub_pcm_pause_calls = 0;
static int stub_pcm_last_pause_slot = -1;
static int stub_pcm_unpause_calls = 0;
static int stub_pcm_last_unpause_slot = -1;
static int stub_pcm_stop_calls = 0;
static int stub_pcm_fadeout_calls = 0;
static bool stub_pcm_playing[129];
static int stub_pcm_pos[129];

static int stub_cd_start_calls = 0;
static int stub_cd_fadestart_calls = 0;
static int stub_cd_fadestop_calls = 0;
static bool stub_cd_fading_state = false;

void sys_error(char *format, ...) {
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
	fprintf(stderr, "\n");
	exit(1);
}

void sys_message(int level, char *format, ...) {
	(void)level;
	(void)format;
}

uint32_t sys_get_ticks(void) { return 0; }
void sys_sleep(int msec) { (void)msec; }
void sys_show_message_box(enum messagebox_type type, const char *title, const char *message) {
	(void)type; (void)title; (void)message;
	stub_msgbox_calls++;
}

/* Message / Selection / Input modal stubs (for cmdb.c / cmdn.c / ShPort.c) */
void msg_nextPage(bool restore) { (void)restore; }
void msg_openWindow(int W, int C1, int C2, int N, int M) { (void)W; (void)C1; (void)C2; (void)N; (void)M; }
void msg_getMessageLocation(SDL_Point *p) { p->x = 0; p->y = 0; }
void msg_setMessageLocation(int x, int y) { (void)x; (void)y; }
void sl_restoreTextColor(uint8_t type, uint8_t color) { (void)type; (void)color; }
void sl_restoreTextSize(uint8_t type, int size) { (void)type; (void)size; }
int sel_getRegistoredElementNumber(void) { return 0; }
int sel_getRegistoredElementWidth(void) { return 0; }
int sel_getRegistoredElement_strlen(void) { return 0; }
bool input_modal_number(INPUTNUM_PARAM *p) { (void)p; return false; }

/* MsgSkip stubs */
void msgskip_init(const char *path) {
	stub_msgskip_init_calls++;
	strncpy(stub_msgskip_path, path ? path : "", sizeof(stub_msgskip_path) - 1);
	stub_msgskip_path[sizeof(stub_msgskip_path) - 1] = '\0';
}
void msgskip_pause(bool pause) { (void)pause; }

/* AGS stubs for ShGraph / ShString */
bool ags_check_param(int *x, int *y, int *w, int *h) {
	if (!nact->ags.dib) return false;
	if (*x < 0) { *w += *x; *x = 0; }
	if (*y < 0) { *h += *y; *y = 0; }
	if (*x + *w > nact->ags.dib->width) *w = nact->ags.dib->width - *x;
	if (*y + *h > nact->ags.dib->height) *h = nact->ags.dib->height - *y;
	return *w > 0 && *h > 0;
}
void ags_copyArea(int sx, int sy, int w, int h, int dx, int dy) {
	(void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy;
}
void ags_updateArea(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void ags_setWindowTitle(const char *title) { (void)title; }
surface_t *ags_getDIB(void) { return nact->ags.dib; }

/* Gpx helper stubs (only needed to link Gpx.c) */
void gr_init(void) {}
surface_t *sf_create_surface(int w, int h) { (void)w; (void)h; return NULL; }
surface_t *sf_create_pixel(int w, int h) { (void)w; (void)h; return NULL; }
surface_t *sf_create_alpha(int w, int h) { (void)w; (void)h; return NULL; }
surface_t *sf_loadcg_no(int no) { (void)no; return NULL; }
void sf_free(surface_t *s) { (void)s; }
void gr_copy(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_copy_bright(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_copy_alpha_map(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_blend(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_blend_alpha_map(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_fill(surface_t *d, int dx, int dy, int w, int h, int r, int g, int b) { (void)d;(void)dx;(void)dy;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gr_fill_alpha_color(surface_t *d, int dx, int dy, int w, int h, int r, int g, int b, int lv) { (void)d;(void)dx;(void)dy;(void)w;(void)h;(void)r;(void)g;(void)b;(void)lv; }
void gr_fill_alpha_map(surface_t *d, int x, int y, int w, int h, int lv) { (void)d;(void)x;(void)y;(void)w;(void)h;(void)lv; }
void gr_fill_alpha_overborder(surface_t *d, int dx, int dy, int w, int h, int s, int dd) { (void)d;(void)dx;(void)dy;(void)w;(void)h;(void)s;(void)dd; }
void gr_copy_stretch(surface_t *d, int dx, int dy, int dw, int dh, surface_t *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gr_copy_stretch_blend_alpha_map(surface_t *d, int dx, int dy, int dw, int dh, surface_t *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gr_draw_amap(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_copy_sprite(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int r, int g, int b) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gr_copy_use_amap_under(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_blend_alpha_map_alpha(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_copy_alpha_map_sprite(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_blend_alpha_map_color(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int r, int g, int b) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gr_blend_alpha_map_color_alpha(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int r, int g, int b, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)r;(void)g;(void)b;(void)lv; }
void gr_blend_use_amap_color(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int r, int g, int b, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)r;(void)g;(void)b;(void)lv; }
void gr_blend_alpha_map_src_only(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_blend_alpha_map_bright(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_blend_screen(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_blend_multiply(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_blend_screen_alpha(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h, int lv) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)lv; }
void gr_satur_dp_dpxsa(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_screen_da_daxsa(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_add_da_daxsa(surface_t *d, int dx, int dy, surface_t *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gr_copy_stretch_blend(surface_t *d, int dx, int dy, int dw, int dh, surface_t *s, int sx, int sy, int sw, int sh, int lv) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh;(void)lv; }
void ecopy(int type, surface_t *d, int dx, int dy, surface_t *s1, int s1x, int s1y, surface_t *s2, int s2x, int s2y, int w, int h, int t, int p) {
	(void)type;(void)d;(void)dx;(void)dy;(void)s1;(void)s1x;(void)s1y;(void)s2;(void)s2x;(void)s2y;(void)w;(void)h;(void)t;(void)p;
}
void gr_blend_alpha_wds_stretch2x2(surface_t *s1, int sx1, int sy1, surface_t *s2, int sx2, int sy2, int w, int h, surface_t *d, int dx, int dy) {
	(void)s1;(void)sx1;(void)sy1;(void)s2;(void)sx2;(void)sy2;(void)w;(void)h;(void)d;(void)dx;(void)dy;
}
void gr_blend_alpha_wds(surface_t *s1, int sx1, int sy1, surface_t *s2, int sx2, int sy2, int w, int h, surface_t *d, int dx, int dy) {
	(void)s1;(void)sx1;(void)sy1;(void)s2;(void)sx2;(void)sy2;(void)w;(void)h;(void)d;(void)dx;(void)dy;
}
void gpx_effect(int no, int dx, int dy, surface_t *s1, int sx1, int sy1, surface_t *s2, int sx2, int sy2, int w, int h, int time, vmvar_t *var) {
	(void)no;(void)dx;(void)dy;(void)s1;(void)sx1;(void)sy1;(void)s2;(void)sx2;(void)sy2;(void)w;(void)h;(void)time;(void)var;
}

/* Audio backend stubs (music.c / music_cdrom.c / music_midi.c) */
bool musbgm_init(DRIFILETYPE type, int base_no) { (void)type; (void)base_no; return true; }
void musbgm_exit(void) {}
void musbgm_reset(void) {}
void musbgm_reapply_valance(void) {}
bool midi_init(mididevice_t *dev) { (void)dev; return false; }

static bool stub_cd_init(char *p) { (void)p; return true; }
static void stub_cd_exit(void) {}
static void stub_cd_reset(void) {}
static bool stub_cd_start(int trk, int loop) { (void)trk; (void)loop; stub_cd_start_calls++; return true; }
static void stub_cd_stop(void) {}
static bool stub_cd_getpos(cd_time *t) { (void)t; return false; }
static bool stub_cd_is_avail(void) { return true; }
static bool stub_cd_fadestart(int time, int vol, int stop) {
	(void)time; (void)vol; (void)stop;
	stub_cd_fadestart_calls++;
	stub_cd_fading_state = (time > 0);
	return true;
}
static bool stub_cd_fading(void) { return stub_cd_fading_state; }
static void stub_cd_fadestop(void) { stub_cd_fadestop_calls++; stub_cd_fading_state = false; }

cdromdevice_t cdrom_bgm = {
	.init = stub_cd_init, .exit = stub_cd_exit, .reset = stub_cd_reset,
	.start = stub_cd_start, .stop = stub_cd_stop, .getpos = stub_cd_getpos,
	.is_available = stub_cd_is_avail,
};
cdromdevice_t cdrom_mp3 = {
	.init = stub_cd_init, .exit = stub_cd_exit, .reset = stub_cd_reset,
	.start = stub_cd_start, .stop = stub_cd_stop, .getpos = stub_cd_getpos,
	.is_available = stub_cd_is_avail,
	.fadestart = stub_cd_fadestart,
	.fading = stub_cd_fading,
	.fadestop = stub_cd_fadestop,
};

bool muspcm_init(int buf) { (void)buf; return true; }
void muspcm_exit(void) {}
void muspcm_reset(void) { memset(stub_pcm_playing, 0, sizeof(stub_pcm_playing)); memset(stub_pcm_pos, 0, sizeof(stub_pcm_pos)); }
bool muspcm_load_no(int slot, int no) { (void)slot; (void)no; return true; }
bool muspcm_load_bgm(int slot, int no) { (void)slot; (void)no; return true; }
bool muspcm_load_mixlr(int slot, int noL, int noR) { (void)slot; (void)noL; (void)noR; return true; }
bool muspcm_load_data(int slot, uint8_t *buf, uint32_t len) { (void)slot; (void)buf; (void)len; return true; }
void muspcm_unload(int slot) { if (slot >= 0 && slot < 129) { stub_pcm_playing[slot] = false; stub_pcm_pos[slot] = 0; } }
bool muspcm_start(int slot, int loop) {
	stub_pcm_start_calls++;
	stub_pcm_last_start_slot = slot;
	stub_pcm_last_start_loop = loop;
	if (slot >= 0 && slot < 129) {
		stub_pcm_playing[slot] = true;
		stub_pcm_pos[slot] = 500;
	}
	return true;
}
void muspcm_stop(int slot) {
	stub_pcm_stop_calls++;
	if (slot >= 0 && slot < 129) { stub_pcm_playing[slot] = false; stub_pcm_pos[slot] = 0; }
}
void muspcm_fadeout(int slot, int msec) { (void)slot; (void)msec; stub_pcm_fadeout_calls++; }
void muspcm_pause(int slot) {
	stub_pcm_pause_calls++;
	stub_pcm_last_pause_slot = slot;
	if (slot >= 0 && slot < 129) { stub_pcm_playing[slot] = false; stub_pcm_pos[slot] = 0; }
}
void muspcm_unpause(int slot) {
	stub_pcm_unpause_calls++;
	stub_pcm_last_unpause_slot = slot;
	if (slot >= 0 && slot < 129) { stub_pcm_playing[slot] = true; stub_pcm_pos[slot] = 501; }
}
int muspcm_getpos(int slot) { return (slot >= 0 && slot < 129) ? stub_pcm_pos[slot] : 0; }
void muspcm_setvol(int slot, int lv) { (void)slot; (void)lv; }
int muspcm_getwavelen(int slot) { (void)slot; return 1000; }
bool muspcm_isplaying(int slot) { return (slot >= 0 && slot < 129) ? stub_pcm_playing[slot] : false; }
void muspcm_waitend(int slot) { (void)slot; }
void muspcm_reapply_valance(void) {}

/* -------------------------------------------------------------------------
 * Synthetic CALI bytecode builder & module dispatcher
 * ------------------------------------------------------------------------- */

typedef struct {
	uint8_t data[1024];
	int len;
} CaliBuf;

static void cb_reset(CaliBuf *cb) { cb->len = 0; }

static void cb_push_imm_raw(CaliBuf *cb, int val) {
	ASSERT_TRUE(val >= 0 && val <= 0x3fff);
	if (val <= 0x33) {
		cb->data[cb->len++] = (uint8_t)(0x40 | val);
	} else {
		cb->data[cb->len++] = (uint8_t)((val >> 8) & 0x3f);
		cb->data[cb->len++] = (uint8_t)(val & 0xff);
	}
}

static void cb_val(CaliBuf *cb, int val) {
	ASSERT_TRUE(val >= 0 && val <= 0xffff);
	if (val <= 0x3fff) {
		cb_push_imm_raw(cb, val);
	} else {
		// Encode val as (val / 256) * 256 + (val % 256)
		cb_push_imm_raw(cb, val >> 8);
		cb_push_imm_raw(cb, 256);
		cb->data[cb->len++] = 0x77; // OP_MUL
		cb_push_imm_raw(cb, val & 0xff);
		cb->data[cb->len++] = 0x79; // OP_ADD
	}
	cb->data[cb->len++] = 0x7f; // OP_END
}

static void cb_var(CaliBuf *cb, int var_id) {
	if (var_id <= 0x3f) {
		cb->data[cb->len++] = (uint8_t)(0x80 | var_id);
	} else if (var_id <= 0xff) {
		cb->data[cb->len++] = 0xc0;
		cb->data[cb->len++] = (uint8_t)var_id;
	} else {
		cb->data[cb->len++] = (uint8_t)(0xc0 | (var_id >> 8));
		cb->data[cb->len++] = (uint8_t)(var_id & 0xff);
	}
	cb->data[cb->len++] = 0x7f; // OP_END
}

static void cb_begin(const CaliBuf *cb) {
	sl_sco = cb->data;
	sl_page = 0;
	sl_index = 0;
}

static void call_mod(const Module *mod, const char *name, const CaliBuf *cb) {
	for (int i = 0; i < mod->nfunc; i++) {
		if (strcmp(mod->funcs[i].name, name) == 0) {
			cb_begin(cb);
			mod->funcs[i].entrypoint();
			ASSERT_EQUAL(sl_index, cb->len);
			return;
		}
	}
	fprintf(stderr, "Module function not found: %s.%s\n", mod->name, name);
	exit(1);
}

/* -------------------------------------------------------------------------
 * Regression tests
 * ------------------------------------------------------------------------- */

static void test_cmdn_div_by_zero(void) {
	CaliBuf cb;
	// N/ var, num=0, cnt=3 -> zeroes all 3 vars without trapping
	sysVar[10] = 100;
	sysVar[11] = 200;
	sysVar[12] = 300;
	sysVar[13] = 400;
	cb_reset(&cb);
	cb_var(&cb, 10);
	cb_val(&cb, 0);
	cb_val(&cb, 3);
	cb_begin(&cb);
	commandN_DIV();
	ASSERT_EQUAL(sysVar[10], 0);
	ASSERT_EQUAL(sysVar[11], 0);
	ASSERT_EQUAL(sysVar[12], 0);
	ASSERT_EQUAL(sysVar[13], 400);

	// N/ normal division
	sysVar[10] = 100;
	sysVar[11] = 25;
	cb_reset(&cb);
	cb_var(&cb, 10);
	cb_val(&cb, 5);
	cb_val(&cb, 2);
	cb_begin(&cb);
	commandN_DIV();
	ASSERT_EQUAL(sysVar[10], 20);
	ASSERT_EQUAL(sysVar[11], 5);

	// ND/ div-by-zero stores 0
	longVar[0] = 999.0;
	longVar[1] = 12345.0;
	longVar[2] = 0.0;
	cb_reset(&cb);
	cb_val(&cb, 0);
	cb_val(&cb, 1);
	cb_val(&cb, 2);
	cb_begin(&cb);
	commandND_DIV();
	ASSERT_TRUE(longVar[0] == 0.0);

	// ND/ normal division
	longVar[2] = 5.0;
	cb_reset(&cb);
	cb_val(&cb, 0);
	cb_val(&cb, 1);
	cb_val(&cb, 2);
	cb_begin(&cb);
	commandND_DIV();
	ASSERT_TRUE(longVar[0] == 2469.0);
}

static void test_cmdb_bounds(void) {
	CaliBuf cb;
	nact->sel.wininfo[2].x = 12;
	nact->sel.wininfo[2].y = 34;
	nact->sel.wininfo[2].width = 56;
	nact->sel.wininfo[2].height = 78;
	nact->sel.win = &nact->sel.wininfo[2];
	nact->msg.wininfo[3].x = 90;
	nact->msg.wininfo[3].y = 100;
	nact->msg.wininfo[3].width = 200;
	nact->msg.wininfo[3].height = 150;
	nact->msg.win = &nact->msg.wininfo[3];

	// B31 valid index
	sysVar[1] = sysVar[2] = 999;
	cb_reset(&cb); cb_val(&cb, 2); cb_var(&cb, 1); cb_var(&cb, 2);
	cb_begin(&cb); commandB31();
	ASSERT_EQUAL(sysVar[1], 12);
	ASSERT_EQUAL(sysVar[2], 34);

	// B31..B34 out-of-range index must safely return without OOB read or overwrite
	sysVar[1] = 777; sysVar[2] = 888;
	cb_reset(&cb); cb_val(&cb, SELWINMAX); cb_var(&cb, 1); cb_var(&cb, 2);
	cb_begin(&cb); commandB31();
	ASSERT_EQUAL(sysVar[1], 777);
	ASSERT_EQUAL(sysVar[2], 888);

	cb_reset(&cb); cb_val(&cb, MSGWINMAX); cb_var(&cb, 1); cb_var(&cb, 2);
	cb_begin(&cb); commandB33();
	ASSERT_EQUAL(sysVar[1], 777);
	ASSERT_EQUAL(sysVar[2], 888);

	// B21/B23 still read active window (binary-verified behavior)
	cb_reset(&cb); cb_val(&cb, 0); cb_var(&cb, 1); cb_var(&cb, 2);
	cb_begin(&cb); commandB21();
	ASSERT_EQUAL(sysVar[1], 12);
	ASSERT_EQUAL(sysVar[2], 34);

	cb_reset(&cb); cb_val(&cb, 0); cb_var(&cb, 1); cb_var(&cb, 2);
	cb_begin(&cb); commandB23();
	ASSERT_EQUAL(sysVar[1], 90);
	ASSERT_EQUAL(sysVar[2], 100);
}

static void test_shcalc(void) {
	CaliBuf cb;

	// Default numbase must be 1 (before any SetIntNumBase call).
	sysVar[1] = 1234;
	sysVar[2] = 0;
	cb_reset(&cb); cb_var(&cb, 1);
	call_mod(&module_ShCalc, "SetIntNum16", &cb);
	cb_reset(&cb); cb_var(&cb, 2);
	call_mod(&module_ShCalc, "GetIntNum16", &cb);
	ASSERT_EQUAL(sysVar[2], 1234);

	// SubIntNum16 clamps underflow to 0.
	sysVar[3] = 2000;
	cb_reset(&cb); cb_var(&cb, 3);
	call_mod(&module_ShCalc, "SubIntNum16", &cb);
	cb_reset(&cb); cb_var(&cb, 2);
	call_mod(&module_ShCalc, "GetIntNum16", &cb);
	ASSERT_EQUAL(sysVar[2], 0);

	// 32-bit Set/Add/Sub/Mul/Div/Get + saturation at 0xffffffff.
	sysVar[10] = 0x1170; sysVar[11] = 0x0001; // 70000
	sysVar[12] = 0x86a0; sysVar[13] = 0x0001; // 100000
	cb_reset(&cb); cb_var(&cb, 10);
	call_mod(&module_ShCalc, "SetIntNum32", &cb);
	cb_reset(&cb); cb_var(&cb, 12);
	call_mod(&module_ShCalc, "SubIntNum32", &cb); // clamps to 0
	cb_reset(&cb); cb_var(&cb, 20);
	call_mod(&module_ShCalc, "GetIntNum32", &cb);
	ASSERT_EQUAL(sysVar[20], 0);
	ASSERT_EQUAL(sysVar[21], 0);

	// MulIntNum32 & DivIntNum32: 70000 * 70000 = 4900000000 -> saturates to 0xffffffff in GetIntNum32
	cb_reset(&cb); cb_var(&cb, 10);
	call_mod(&module_ShCalc, "SetIntNum32", &cb);
	cb_reset(&cb); cb_var(&cb, 10);
	call_mod(&module_ShCalc, "MulIntNum32", &cb);
	cb_reset(&cb); cb_var(&cb, 20);
	call_mod(&module_ShCalc, "GetIntNum32", &cb);
	ASSERT_EQUAL(sysVar[20], 0xffff);
	ASSERT_EQUAL(sysVar[21], 0xffff);

	// Divide 4900000000 by 70000 -> 70000
	cb_reset(&cb); cb_var(&cb, 10);
	call_mod(&module_ShCalc, "DivIntNum32", &cb);
	cb_reset(&cb); cb_var(&cb, 20);
	call_mod(&module_ShCalc, "GetIntNum32", &cb);
	ASSERT_EQUAL(sysVar[20], 0x1170);
	ASSERT_EQUAL(sysVar[21], 0x0001);

	// CmpIntNum16 / CmpIntNum32 compare unscaled accumulator even when numbase != 1.
	cb_reset(&cb); cb_val(&cb, 10);
	call_mod(&module_ShCalc, "SetIntNumBase", &cb);
	sysVar[1] = 5; // accumulator = 5 * 10 = 50
	cb_reset(&cb); cb_var(&cb, 1);
	call_mod(&module_ShCalc, "SetIntNum16", &cb);
	sysVar[2] = 50; // unscaled 50 == accumulator 50
	cb_reset(&cb); cb_var(&cb, 2); cb_val(&cb, 1); cb_var(&cb, 3);
	call_mod(&module_ShCalc, "CmpIntNum16", &cb);
	ASSERT_EQUAL(sysVar[3], 1);
	sysVar[2] = 60; // accumulator (50) < 60 -> op 2 true, op 3 false
	cb_reset(&cb); cb_var(&cb, 2); cb_val(&cb, 2); cb_var(&cb, 3);
	call_mod(&module_ShCalc, "CmpIntNum16", &cb);
	ASSERT_EQUAL(sysVar[3], 1);
	cb_reset(&cb); cb_var(&cb, 2); cb_val(&cb, 3); cb_var(&cb, 3);
	call_mod(&module_ShCalc, "CmpIntNum16", &cb);
	ASSERT_EQUAL(sysVar[3], 0);
	// CmpIntNum32 with unscaled 50
	sysVar[4] = 50; sysVar[5] = 0;
	cb_reset(&cb); cb_var(&cb, 4); cb_val(&cb, 1); cb_var(&cb, 3);
	call_mod(&module_ShCalc, "CmpIntNum32", &cb);
	ASSERT_EQUAL(sysVar[3], 1);
	// Restore numbase = 1
	cb_reset(&cb); cb_val(&cb, 1);
	call_mod(&module_ShCalc, "SetIntNumBase", &cb);

	// GetLengthNum32 thresholds 1..9
	const uint32_t lens_in[]  = { 0, 9, 10, 99, 100, 99999999u, 100000000u };
	const int      lens_exp[] = { 1, 1,  2,  2,   3,         8,          9 };
	for (size_t i = 0; i < sizeof(lens_in) / sizeof(lens_in[0]); i++) {
		sysVar[30] = (vmvar_t)(lens_in[i] & 0xffff);
		sysVar[31] = (vmvar_t)(lens_in[i] >> 16);
		cb_reset(&cb); cb_var(&cb, 30); cb_var(&cb, 32);
		call_mod(&module_ShCalc, "GetLengthNum32", &cb);
		ASSERT_EQUAL(sysVar[32], lens_exp[i]);
	}

	// NumToRate & NumToRateNum div-by-zero & 64-bit intermediate & ceil
	cb_reset(&cb); cb_val(&cb, 100); cb_val(&cb, 0); cb_val(&cb, 50); cb_val(&cb, 0); cb_var(&cb, 40);
	call_mod(&module_ShCalc, "NumToRate", &cb);
	ASSERT_EQUAL(sysVar[40], 0);
	cb_reset(&cb); cb_val(&cb, 60000); cb_val(&cb, 60000); cb_val(&cb, 60000); cb_val(&cb, 0); cb_var(&cb, 40);
	call_mod(&module_ShCalc, "NumToRate", &cb);
	ASSERT_EQUAL(sysVar[40], 60000);
	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 1); cb_val(&cb, 3); cb_val(&cb, 1); cb_var(&cb, 40);
	call_mod(&module_ShCalc, "NumToRateNum", &cb);
	ASSERT_EQUAL(sysVar[40], 4);
	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 1); cb_val(&cb, 0); cb_val(&cb, 1); cb_var(&cb, 40);
	call_mod(&module_ShCalc, "NumToRateNum", &cb);
	ASSERT_EQUAL(sysVar[40], 0);

	// SetRandomSeed (variable ref!) + Park-Miller LCG GetRandomNumA
	sysVar[50] = 2; sysVar[51] = 1; // seed = 65538
	cb_reset(&cb); cb_var(&cb, 50);
	call_mod(&module_ShCalc, "SetRandomSeed", &cb);
	// Expected step 1: 16807 * 65538 - 2836 * 0 = 1101497166
	// (int)(1101497166.0 * 0.04656612875245797) = 51292458 -> % 100 + 1 = 59
	cb_reset(&cb); cb_val(&cb, 100); cb_var(&cb, 52);
	call_mod(&module_ShCalc, "GetRandomNumA", &cb);
	ASSERT_EQUAL(sysVar[52], 59);
	cb_reset(&cb); cb_val(&cb, 0); cb_var(&cb, 52);
	call_mod(&module_ShCalc, "GetRandomNumA", &cb);
	ASSERT_EQUAL(sysVar[52], 0);

	// NumToBit: 0 -> 0, 1 -> 1, 16 -> 0x8000, 17 -> 0
	const int bit_in[]  = { 0, 1, 2, 16, 17 };
	const int bit_exp[] = { 0, 1, 2, 0x8000, 0 };
	for (size_t i = 0; i < sizeof(bit_in) / sizeof(bit_in[0]); i++) {
		cb_reset(&cb); cb_val(&cb, bit_in[i]); cb_var(&cb, 60);
		call_mod(&module_ShCalc, "NumToBit", &cb);
		ASSERT_EQUAL(sysVar[60], bit_exp[i]);
	}
}

static void test_sharray(void) {
	CaliBuf cb;

	// GetAtArray with cnt == 0 sets *vResult = 0
	sysVar[1] = 999; sysVar[2] = 555;
	cb_reset(&cb); cb_var(&cb, 1); cb_val(&cb, 0); cb_val(&cb, 1); cb_var(&cb, 2);
	call_mod(&module_ShArray, "GetAtArray", &cb);
	ASSERT_EQUAL(sysVar[2], 0);

	// DivAtArray leaves *vAry1 unchanged when *vAry2 == 0
	sysVar[10] = 42; sysVar[11] = 100;
	sysVar[20] = 0;  sysVar[21] = 4;
	cb_reset(&cb); cb_var(&cb, 10); cb_var(&cb, 20); cb_val(&cb, 2);
	call_mod(&module_ShArray, "DivAtArray", &cb);
	ASSERT_EQUAL(sysVar[10], 42);
	ASSERT_EQUAL(sysVar[11], 25);

	// AndEquArray uses logical AND (initial vResults = 2 must yield 1, not 2 & 1 = 0!)
	sysVar[10] = 7; sysVar[11] = 8;
	sysVar[20] = 2; sysVar[21] = 2;
	cb_reset(&cb); cb_var(&cb, 10); cb_val(&cb, 2); cb_val(&cb, 7); cb_var(&cb, 20);
	call_mod(&module_ShArray, "AndEquArray", &cb);
	ASSERT_EQUAL(sysVar[20], 1);
	ASSERT_EQUAL(sysVar[21], 0);

	// OrNotArray sets 1 (not bitwise OR 2 | 1 = 3)
	sysVar[10] = 5; sysVar[11] = 7;
	sysVar[20] = 2; sysVar[21] = 2;
	cb_reset(&cb); cb_var(&cb, 10); cb_val(&cb, 2); cb_val(&cb, 7); cb_var(&cb, 20);
	call_mod(&module_ShArray, "OrNotArray", &cb);
	ASSERT_EQUAL(sysVar[20], 1);
	ASSERT_EQUAL(sysVar[21], 2);

	// GrepLowOrderArray pass 2 must include elements equal to max (<= max)
	sysVar[30] = 50; sysVar[31] = 100; // min=10, max=100; 50 already marked, 100 unmarked
	sysVar[40] = 1;  sysVar[41] = 0;
	sysVar[50] = 99; sysVar[51] = 99;
	cb_reset(&cb);
	cb_var(&cb, 30); cb_val(&cb, 2); cb_val(&cb, 10); cb_val(&cb, 100);
	cb_var(&cb, 40); cb_var(&cb, 50); cb_var(&cb, 51);
	call_mod(&module_ShArray, "GrepLowOrderArray", &cb);
	ASSERT_EQUAL(sysVar[51], 1);
	ASSERT_EQUAL(sysVar[50], 1);
	ASSERT_EQUAL(sysVar[41], 1);
}

static void test_shstring(void) {
	CaliBuf cb;
	v_set_encoding(SHIFT_JIS);

	// SetStringNum16 skips leading non-digits, stops at trailing non-digits
	svar_set(1, "save_042.asd");
	sysVar[1] = 999;
	cb_reset(&cb); cb_val(&cb, 1); cb_var(&cb, 1);
	call_mod(&module_ShString, "SetStringNum16", &cb);
	ASSERT_EQUAL(sysVar[1], 42);

	// Full-width digits (SJIS 0x82 0x4f..0x58) mixed with ASCII digits
	svar_set(2, "No.\x82\x51\x82\x52" "5xyz"); // '２''３''5' -> 235
	sysVar[2] = 0;
	cb_reset(&cb); cb_val(&cb, 2); cb_var(&cb, 2);
	call_mod(&module_ShString, "SetStringNum16", &cb);
	ASSERT_EQUAL(sysVar[2], 235);

	// No digits -> leaves target variable unchanged
	svar_set(3, "no_digits_here");
	sysVar[3] = 777;
	cb_reset(&cb); cb_val(&cb, 3); cb_var(&cb, 3);
	call_mod(&module_ShString, "SetStringNum16", &cb);
	ASSERT_EQUAL(sysVar[3], 777);

	// SetStringNum32
	svar_set(4, "score=70000pts");
	sysVar[4] = 0; sysVar[5] = 0;
	cb_reset(&cb); cb_val(&cb, 4); cb_var(&cb, 4);
	call_mod(&module_ShString, "SetStringNum32", &cb);
	ASSERT_EQUAL(sysVar[4], 70000 & 0xffff);
	ASSERT_EQUAL(sysVar[5], 70000 >> 16);

	svar_set(5, "empty");
	sysVar[4] = 111; sysVar[5] = 222;
	cb_reset(&cb); cb_val(&cb, 5); cb_var(&cb, 4);
	call_mod(&module_ShString, "SetStringNum32", &cb);
	ASSERT_EQUAL(sysVar[4], 111);
	ASSERT_EQUAL(sysVar[5], 222);
}

static void test_shport(void) {
	CaliBuf cb;
	memset(RawKeyInfo, 0, sizeof(RawKeyInfo));

	// ShPort.Init
	cb_reset(&cb); cb_val(&cb, 0);
	call_mod(&module_ShPort, "Init", &cb);

	// Keymap slot 10 (up to KEYMAP_MAX=10), 16-bit mask, multi-binding OR
	cb_reset(&cb); cb_val(&cb, 10);
	call_mod(&module_ShPort, "InitKeyStatus", &cb);

	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 13); cb_val(&cb, 0x0001);
	call_mod(&module_ShPort, "SetKeyStatus", &cb);
	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 13); cb_val(&cb, 0x0200);
	call_mod(&module_ShPort, "SetKeyStatus", &cb);

	RawKeyInfo[13] = 1;
	sysVar[1] = 0;
	cb_reset(&cb); cb_val(&cb, 10); cb_var(&cb, 1);
	call_mod(&module_ShPort, "GetKeyStatus", &cb);
	ASSERT_EQUAL(sysVar[1], 0x0201);

	// Uninitialized valid slot 9 returns 0 safely
	sysVar[2] = 999;
	cb_reset(&cb); cb_val(&cb, 9); cb_var(&cb, 2);
	call_mod(&module_ShPort, "GetKeyStatus", &cb);
	ASSERT_EQUAL(sysVar[2], 0);

	// Out-of-range slots 0 and 11 rejected safely
	sysVar[3] = 999;
	cb_reset(&cb); cb_val(&cb, 0); cb_var(&cb, 3);
	call_mod(&module_ShPort, "GetKeyStatus", &cb);
	ASSERT_EQUAL(sysVar[3], 0);
	cb_reset(&cb); cb_val(&cb, 11); cb_var(&cb, 3);
	call_mod(&module_ShPort, "GetKeyStatus", &cb);
	ASSERT_EQUAL(sysVar[3], 0);

	// OutputMessageBox sets *res = 1
	stub_msgbox_calls = 0;
	svar_set(1, "Title");
	svar_set(2, "Body");
	sysVar[4] = 0;
	cb_reset(&cb); cb_val(&cb, 0); cb_val(&cb, 0); cb_val(&cb, 1); cb_val(&cb, 2); cb_var(&cb, 4); cb_val(&cb, 0);
	call_mod(&module_ShPort, "OutputMessageBox", &cb);
	ASSERT_EQUAL(stub_msgbox_calls, 1);
	ASSERT_EQUAL(sysVar[4], 1);

	// InputOpenFile & InputSaveFile read ARG5 as variable ref and set *res = 0
	sysVar[5] = 99;
	cb_reset(&cb); cb_val(&cb, 0); cb_val(&cb, 1); cb_val(&cb, 1); cb_val(&cb, 1); cb_val(&cb, 1); cb_var(&cb, 5); cb_val(&cb, 0);
	call_mod(&module_ShPort, "InputOpenFile", &cb);
	ASSERT_EQUAL(sysVar[5], 0);

	sysVar[6] = 99;
	cb_reset(&cb); cb_val(&cb, 0); cb_val(&cb, 1); cb_val(&cb, 1); cb_val(&cb, 1); cb_val(&cb, 1); cb_var(&cb, 6); cb_val(&cb, 0);
	call_mod(&module_ShPort, "InputSaveFile", &cb);
	ASSERT_EQUAL(sysVar[6], 0);
}

static void test_shgraph(void) {
	CaliBuf cb;

	// Create a synthetic 32x32 32-bit DIB surface
	SDL_Surface *sdl_sf = sdl_CreateSurface(32, 32, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(sdl_sf != NULL);
	surface_t dib = { .width = 32, .height = 32, .sdl_surface = sdl_sf, .alpha = NULL };
	nact->ags.dib = &dib;

	// Fill pixels with (10,20,30), set (1,1) to (100,150,200)
	uint32_t bg = PIX24(10, 20, 30);
	uint32_t target = PIX24(100, 150, 200);
	uint32_t repl = PIX24(5, 6, 7);
	for (int y = 0; y < 32; y++) {
		uint32_t *row = (uint32_t *)((uint8_t *)sdl_sf->pixels + y * sdl_sf->pitch);
		for (int x = 0; x < 32; x++)
			row[x] = bg;
	}
	((uint32_t *)((uint8_t *)sdl_sf->pixels + 1 * sdl_sf->pitch))[1] = target;

	// ChangeEquColor replaces ONLY pixels == (100,150,200) with (5,6,7)
	sysVar[1] = 100; sysVar[2] = 150; sysVar[3] = 200;
	sysVar[4] = 5;   sysVar[5] = 6;   sysVar[6] = 7;
	cb_reset(&cb);
	cb_val(&cb, 0); cb_val(&cb, 0); cb_val(&cb, 4); cb_val(&cb, 4);
	cb_var(&cb, 1); cb_var(&cb, 4); cb_val(&cb, 0);
	call_mod(&module_ShGraph, "ChangeEquColor", &cb);
	ASSERT_EQUAL(((uint32_t *)((uint8_t *)sdl_sf->pixels + 1 * sdl_sf->pitch))[1], repl);
	ASSERT_EQUAL(((uint32_t *)((uint8_t *)sdl_sf->pixels + 0 * sdl_sf->pitch))[0], bg);

	// ResetAnimeData(40) must NOT overflow s0[39]
	cb_reset(&cb); cb_val(&cb, 0);
	call_mod(&module_ShGraph, "ResetAnimeData", &cb);
	cb_reset(&cb); cb_val(&cb, 40);
	call_mod(&module_ShGraph, "ResetAnimeData", &cb);

	// PlayAnimeData audio dispatch: wavno = (81 << 8) | 84 pauses 81 and plays 84
	mus_init(0);
	mus_wav_play(81, 1); // mark slot 81 playing so mus_wav_pause pauses it
	stub_pcm_pause_calls = 0;
	stub_pcm_start_calls = 0;
	stub_pcm_fadeout_calls = 0;
	stub_pcm_stop_calls = 0;

	// SetAnimeRect(4, 4, 8, 8)
	cb_reset(&cb); cb_val(&cb, 4); cb_val(&cb, 4); cb_val(&cb, 8); cb_val(&cb, 8);
	call_mod(&module_ShGraph, "SetAnimeRect", &cb);
	// SetAnimeSrc(1, 0, 0, 2, 2, 1, 1, &pal)
	sysVar[10] = 0; sysVar[11] = 0; sysVar[12] = 0;
	cb_reset(&cb); cb_val(&cb, 1); cb_val(&cb, 0); cb_val(&cb, 0); cb_val(&cb, 2); cb_val(&cb, 2);
	cb_val(&cb, 1); cb_val(&cb, 1); cb_var(&cb, 10);
	call_mod(&module_ShGraph, "SetAnimeSrc", &cb);
	// SetAnimeDst(1, &x, &y, 9990, 10000, 10000, 10000) -> x=0 + 9990 - 10000 = -10 -> clamped to 0!
	sysVar[20] = 0; sysVar[21] = 4;
	cb_reset(&cb); cb_val(&cb, 1); cb_var(&cb, 20); cb_var(&cb, 21);
	cb_val(&cb, 9990); cb_val(&cb, 10000); cb_val(&cb, 10000); cb_val(&cb, 10000);
	call_mod(&module_ShGraph, "SetAnimeDst", &cb);
	// AddAnimeData(1, 1, 1, 1, &frame, (81 << 8) | 84)
	sysVar[22] = 0;
	cb_reset(&cb); cb_val(&cb, 1); cb_val(&cb, 1); cb_val(&cb, 1); cb_val(&cb, 1);
	cb_var(&cb, 22); cb_val(&cb, (81 << 8) | 84);
	call_mod(&module_ShGraph, "AddAnimeData", &cb);
	// PlayAnimeData(1, 0, 0, 0, 0, 0)
	cb_reset(&cb); cb_val(&cb, 1); cb_val(&cb, 0); cb_val(&cb, 0); cb_val(&cb, 0); cb_val(&cb, 0); cb_val(&cb, 0);
	call_mod(&module_ShGraph, "PlayAnimeData", &cb);

	ASSERT_EQUAL(stub_pcm_fadeout_calls, 0);
	ASSERT_EQUAL(stub_pcm_stop_calls, 0);
	ASSERT_EQUAL(stub_pcm_pause_calls, 1);
	ASSERT_EQUAL(stub_pcm_last_pause_slot, 81 + 1);
	ASSERT_EQUAL(stub_pcm_start_calls, 1);
	ASSERT_EQUAL(stub_pcm_last_start_slot, 84 + 1);
	ASSERT_EQUAL(stub_pcm_last_start_loop, 1);
	// Sprite at clamped (0, 4) must be clipped out by maprect=(4,4,8,8), leaving (0,4) unchanged
	ASSERT_EQUAL(((uint32_t *)((uint8_t *)sdl_sf->pixels + 4 * sdl_sf->pitch))[0], bg);

	nact->ags.dib = NULL;
	SDL_DestroySurface(sdl_sf);
}

static void test_shsound_and_music(void) {
	CaliBuf cb;
	mus_init(0);
	mus_reset();

	// wavPlay(5, 1) -> loop=0 (infinite), wavPlay(5, 0) -> loop=1 (one-shot)
	stub_pcm_start_calls = 0;
	cb_reset(&cb); cb_val(&cb, 5); cb_val(&cb, 1);
	call_mod(&module_ShSound, "wavPlay", &cb);
	ASSERT_EQUAL(stub_pcm_last_start_slot, 5 + 1);
	ASSERT_EQUAL(stub_pcm_last_start_loop, 0);

	// wavPause(5) then wavPlay(5, 0) -> resumes paused slot via muspcm_unpause
	stub_pcm_pause_calls = 0;
	stub_pcm_unpause_calls = 0;
	cb_reset(&cb); cb_val(&cb, 5);
	call_mod(&module_ShSound, "wavPause", &cb);
	ASSERT_EQUAL(stub_pcm_pause_calls, 1);
	ASSERT_EQUAL(stub_pcm_last_pause_slot, 5 + 1);

	cb_reset(&cb); cb_val(&cb, 5); cb_val(&cb, 0);
	call_mod(&module_ShSound, "wavPlay", &cb);
	ASSERT_EQUAL(stub_pcm_unpause_calls, 1);
	ASSERT_EQUAL(stub_pcm_last_unpause_slot, 5 + 1);

	// wavIsPlay & wavIsPlayRange return strictly 0 or 1 (not raw ms!)
	sysVar[1] = 999;
	cb_reset(&cb); cb_val(&cb, 5); cb_var(&cb, 1);
	call_mod(&module_ShSound, "wavIsPlay", &cb);
	ASSERT_EQUAL(sysVar[1], 1);

	sysVar[2] = 999;
	cb_reset(&cb); cb_val(&cb, 4); cb_val(&cb, 4); cb_var(&cb, 2);
	call_mod(&module_ShSound, "wavIsPlayRange", &cb);
	ASSERT_EQUAL(sysVar[2], 1);

	cb_reset(&cb); cb_val(&cb, 5);
	call_mod(&module_ShSound, "wavStop", &cb);
	cb_reset(&cb); cb_val(&cb, 4); cb_val(&cb, 4); cb_var(&cb, 2);
	call_mod(&module_ShSound, "wavIsPlayRange", &cb);
	ASSERT_EQUAL(sysVar[2], 0);

	// wavPlayRing exact ShSound.dll semantics
	sysVar[10] = 0; // out of [10, 13) -> wraps to 10, then 11, 12, 10
	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 3); cb_var(&cb, 10);
	call_mod(&module_ShSound, "wavPlayRing", &cb);
	ASSERT_EQUAL(stub_pcm_last_start_slot, 10 + 1);
	ASSERT_EQUAL(sysVar[10], 11);

	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 3); cb_var(&cb, 10);
	call_mod(&module_ShSound, "wavPlayRing", &cb);
	ASSERT_EQUAL(stub_pcm_last_start_slot, 11 + 1);
	ASSERT_EQUAL(sysVar[10], 12);

	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 3); cb_var(&cb, 10);
	call_mod(&module_ShSound, "wavPlayRing", &cb);
	ASSERT_EQUAL(stub_pcm_last_start_slot, 12 + 1);
	ASSERT_EQUAL(sysVar[10], 10);

	// wavPlayRing with cnt == 0 must not divide by zero
	stub_pcm_start_calls = 0;
	cb_reset(&cb); cb_val(&cb, 10); cb_val(&cb, 0); cb_var(&cb, 10);
	call_mod(&module_ShSound, "wavPlayRing", &cb);
	ASSERT_EQUAL(stub_pcm_start_calls, 0);

	// Channel 128 is out of range (valid channels are 0..127)
	ASSERT_FALSE(mus_wav_play(128, 1));
	ASSERT_EQUAL(mus_wav_get_playposition(128), 0);

	// MIX_CD fadeout wiring + cd_current_track reset on stop=1
	stub_cd_start_calls = 0;
	stub_cd_fadestart_calls = 0;
	stub_cd_fadestop_calls = 0;
	ASSERT_TRUE(muscd_start(2, 0));
	ASSERT_EQUAL(stub_cd_start_calls, 1);
	ASSERT_TRUE(mus_mixer_fadeout_start(MIX_CD, 500, 0, 1));
	ASSERT_EQUAL(stub_cd_fadestart_calls, 1);
	ASSERT_TRUE(mus_mixer_fadeout_get_state(MIX_CD));
	mus_mixer_fadeout_stop(MIX_CD);
	ASSERT_EQUAL(stub_cd_fadestop_calls, 1);
	ASSERT_FALSE(mus_mixer_fadeout_get_state(MIX_CD));
	// Because fadeout had stop=1, replaying track 2 must actually restart it
	ASSERT_TRUE(muscd_start(2, 0));
	ASSERT_EQUAL(stub_cd_start_calls, 2);
}

static void test_msgskip_and_gpx(void) {
	CaliBuf cb;
	fc_init(".");

	// MsgSkip.Start sets *p1 = 3 on empty filename, 0 on valid filename
	svar_set(1, "");
	sysVar[1] = 99;
	stub_msgskip_init_calls = 0;
	cb_reset(&cb); cb_var(&cb, 1); cb_val(&cb, 1);
	call_mod(&module_MsgSkip, "Start", &cb);
	ASSERT_EQUAL(sysVar[1], 3);
	ASSERT_EQUAL(stub_msgskip_init_calls, 0);

	svar_set(2, "test.msgskip");
	sysVar[1] = 99;
	cb_reset(&cb); cb_var(&cb, 1); cb_val(&cb, 2);
	call_mod(&module_MsgSkip, "Start", &cb);
	ASSERT_EQUAL(sysVar[1], 0);
	ASSERT_EQUAL(stub_msgskip_init_calls, 1);

	// Gpx.IsSurface / Gpx.Free bounds safety
	sysVar[1] = 99;
	cb_reset(&cb); cb_val(&cb, 256); cb_var(&cb, 1);
	call_mod(&module_Gpx, "IsSurface", &cb);
	ASSERT_EQUAL(sysVar[1], 0);

	cb_reset(&cb); cb_val(&cb, 256);
	call_mod(&module_Gpx, "Free", &cb);
}

int main(void) {
	v_init();
	test_cmdn_div_by_zero();
	v_reset();
	test_cmdb_bounds();
	v_reset();
	test_shcalc();
	v_reset();
	test_sharray();
	v_reset();
	test_shstring();
	v_reset();
	test_shport();
	v_reset();
	test_shgraph();
	v_reset();
	test_shsound_and_music();
	v_reset();
	test_msgskip_and_gpx();
	v_reset();
	printf("audit_regression_tests: ALL PASSED\n");
	return 0;
}
