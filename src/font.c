/*
 * Copyright (C) 1997-1998 Masaki Chikama (Wren) <chikama@kasumi.ipl.mech.nagoya-u.ac.jp>
 *               1998-                           <masaki-c@is.aist-nara.ac.jp>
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
#include "config.h"

#include <stdlib.h>
#include <string.h>
#include "sdl_compat.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H
#include FT_MULTIPLE_MASTERS_H

#ifdef _WIN32
#include "win/resources.h"
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "portab.h"
#include "system.h"
#include "cache.h"
#include "font.h"
#include "utfsjis.h"

// 26.6 fixed point helpers.
#define FT_FLOOR(x) ((x) >> 6)
#define FT_CEIL(x)  (((x) + 63) >> 6)

#define GLYPH_CACHE_LIMIT (4 * 1024 * 1024)

typedef struct {
	FT_Face face;
	FT_Face fallback;
	int ascent;  // distance from the top of a rendered surface to the baseline
	int height;  // height of a rendered surface
} Font;

// Canonical 24-codepoint Simplified Chinese coverage probe (shared across Retrom VN cores).
static const uint32_t kScCoverageProbe[24] = {
	0x8FD9, /* 这 */ 0x4EEC, /* 们 */ 0x8BF4, /* 说 */ 0x6CA1, /* 没 */
	0x5BF9, /* 对 */ 0x8BA9, /* 让 */ 0x8FD8, /* 还 */ 0x8FDB, /* 进 */
	0x7ED9, /* 给 */ 0x8FC7, /* 过 */ 0x4F1A, /* 会 */ 0x6765, /* 来 */
	0x7740, /* 着 */ 0x91CC, /* 里 */ 0x4E48, /* 么 */ 0x4E3A, /* 为 */
	0x79CD, /* 种 */ 0x6837, /* 样 */ 0x70B9, /* 点 */ 0x5934, /* 头 */
	0x9CB7, /* 鲷 */ 0x908B, /* 邋 */ 0x9062, /* 遢 */ 0x9AA4, /* 骤 */
};

static FT_Library ft_library;

typedef struct Glyph {
	FT_Pos advance;
	int bitmap_left;
	int bitmap_top;
	FT_Bitmap bitmap;
} Glyph;

typedef struct {
	FontSpec spec;
	int code;
	bool antialias;
} GlyphKey;

static Cache *glyph_cache;

static struct {
	bool antialiase_on;
	bool cjk_font_priority;
	const char *name[FONTTYPEMAX];
	int index[FONTTYPEMAX];
	uint8_t *mem_buf[FONTTYPEMAX];
	size_t mem_size[FONTTYPEMAX];
	FT_Face face[FONTTYPEMAX];  // opened on first use, shared between all sizes
	bool sc_probed[FONTTYPEMAX];
	bool sc_covers[FONTTYPEMAX];

	const char *cjk_name;
	int cjk_index;
	uint8_t *cjk_mem_buf;
	size_t cjk_mem_size;
	FT_Face cjk_face;
	bool cjk_attempted;
} this;

// Variable fonts (e.g. NotoSansSC[wght].ttf) may default to weight 100 (Thin).
// Pin regular weight wght=400.0 (clamped to the axis bounds); static fonts ignore this.
static void pin_variable_font_regular_weight(FT_Face face) {
	if (!face || !FT_HAS_MULTIPLE_MASTERS(face))
		return;
	FT_MM_Var *mm = NULL;
	if (FT_Get_MM_Var(face, &mm) != 0 || !mm)
		return;
	if (mm->num_axis > 0 && mm->num_axis <= 16) {
		FT_Fixed coords[16];
		bool has_wght = false;
		for (FT_UInt i = 0; i < mm->num_axis; i++) {
			coords[i] = mm->axis[i].def;
			if (mm->axis[i].tag == FT_MAKE_TAG('w', 'g', 'h', 't')) {
				FT_Fixed target = (FT_Fixed)(400 << 16);
				if (target < mm->axis[i].minimum)
					target = mm->axis[i].minimum;
				if (target > mm->axis[i].maximum)
					target = mm->axis[i].maximum;
				coords[i] = target;
				has_wght = true;
			}
		}
		if (has_wght)
			FT_Set_Var_Design_Coordinates(face, mm->num_axis, coords);
	}
	FT_Done_MM_Var(ft_library, mm);
}

static bool face_covers_sc(FT_Face face) {
	if (!face || !FT_IS_SCALABLE(face))
		return false;
	if (!face->charmap || face->charmap->encoding != FT_ENCODING_UNICODE) {
		if (FT_Select_Charmap(face, FT_ENCODING_UNICODE) != 0)
			return false;
	}
	for (size_t i = 0; i < sizeof(kScCoverageProbe) / sizeof(kScCoverageProbe[0]); i++) {
		if (FT_Get_Char_Index(face, (FT_ULong)kScCoverageProbe[i]) == 0)
			return false;
	}
	return true;
}

static void prepare_opened_face(FT_Face face) {
	if (!face)
		return;
	// Prefer a Unicode charmap; if there is none, keep FreeType's choice.
	FT_Select_Charmap(face, FT_ENCODING_UNICODE);
	pin_variable_font_regular_weight(face);
}

static FT_Face open_memory_face(const uint8_t *buf, size_t size, int index) {
	if (!buf || size == 0)
		return NULL;
	FT_Face face = NULL;
	if (FT_New_Memory_Face(ft_library, buf, (FT_Long)size, index, &face) != 0)
		return NULL;
	prepare_opened_face(face);
	return face;
}

#if defined(_WIN32) || defined(__ANDROID__)
// Create a face from the whole content of `rw`. The memory holding the font
// file must outlive the face, and faces are never closed, so it is never freed.
static FT_Face face_from_rwops(SDL_IOStream *rw, int index) {
	Sint64 size = SDL_GetIOSize(rw);
	if (size <= 0) {
		SDL_CloseIO(rw);
		return NULL;
	}
	FT_Byte *buf = malloc(size);
	if (SDL_ReadIO(rw, buf, size) != (size_t)size) {
		free(buf);
		SDL_CloseIO(rw);
		return NULL;
	}
	SDL_CloseIO(rw);

	FT_Face face;
	if (FT_New_Memory_Face(ft_library, buf, size, index, &face)) {
		free(buf);
		return NULL;
	}
	return face;
}
#endif

static FT_Face open_face(const char *name, int index) {
	FT_Face face = NULL;

#ifdef _WIN32
	const char *system_font = NULL;
	if (!strcmp(name, DEFAULT_GOTHIC_TTF))
		system_font = "C:/Windows/Fonts/msgothic.ttc";
	else if (!strcmp(name, DEFAULT_MINCHO_TTF))
		system_font = "C:/Windows/Fonts/msmincho.ttc";
	if (system_font && FT_New_Face(ft_library, system_font, index, &face))
		face = NULL;

	if (!face) {
		SDL_IOStream *res = open_resource(name, "fonts");
		if (res)
			face = face_from_rwops(res, index);
	}
#endif
	if (!face && FT_New_Face(ft_library, name, index, &face))
		face = NULL;  // FT_New_Face() does not clear `face` on failure.
#ifdef __ANDROID__
	// The default fonts are stored as apk assets, which can only be opened
	// through SDL_IOFromFile. (It is not used as the first choice because it
	// does not resolve a relative path against the current directory, which a
	// custom font specified in .xsys35rc may use.)
	if (!face) {
		SDL_IOStream *rw = SDL_IOFromFile(name, "rb");
		if (rw)
			face = face_from_rwops(rw, index);
	}
#endif
	if (face) {
		prepare_opened_face(face);
	}
	return face;
}

static bool same_font_path(const char *a, int ai, const char *b, int bi) {
	return a && b && ai == bi && strcmp(a, b) == 0;
}

static FT_Face ensure_primary_face(FontType type) {
	if (this.face[type])
		return this.face[type];
	if (this.mem_buf[type] && this.mem_size[type] > 0) {
		this.face[type] = open_memory_face(this.mem_buf[type], this.mem_size[type], this.index[type]);
	} else if (this.name[type]) {
		this.face[type] = open_face(this.name[type], this.index[type]);
	}
	return this.face[type];
}

static FT_Face ensure_cjk_fallback_face(void) {
	if (this.cjk_face || this.cjk_attempted)
		return this.cjk_face;
	this.cjk_attempted = true;
	if (this.cjk_mem_buf && this.cjk_mem_size > 0) {
		this.cjk_face = open_memory_face(this.cjk_mem_buf, this.cjk_mem_size, this.cjk_index);
	} else if (this.cjk_name && *this.cjk_name) {
		this.cjk_face = open_face(this.cjk_name, this.cjk_index);
	}
	return this.cjk_face;
}

static bool apply_face_size(FT_Face face, int size) {
	if (!face || size <= 0)
		return false;
	// With a resolution of 0 (i.e. the default 72dpi), 1pt equals 1px.
	if (FT_Set_Char_Size(face, 0, size * 64, 0, 0) &&
	    FT_Set_Pixel_Sizes(face, 0, size)) {
		return false;
	}
	return true;
}

static bool should_use_cjk_as_primary(FontType type, FT_Face primary, FT_Face cjk) {
	if (!this.cjk_font_priority || !cjk)
		return false;
	if (!primary)
		return true;
	if (!this.mem_buf[type] && !this.cjk_mem_buf &&
	    same_font_path(this.name[type], this.index[type], this.cjk_name, this.cjk_index)) {
		return false;
	}
	if (!this.sc_probed[type]) {
		this.sc_covers[type] = face_covers_sc(primary);
		this.sc_probed[type] = true;
	}
	return !this.sc_covers[type];
}

// Since a face is shared between all sizes of a FontType, the size has to be
// applied on every call.
static bool font_select(FontSpec spec, Font *font) {
	if (spec.type >= FONTTYPEMAX) {
		WARNING("Invalid font type %d", spec.type);
		return false;
	}
	FT_Face configured = ensure_primary_face(spec.type);
	FT_Face cjk = NULL;
	if (this.cjk_mem_buf ||
	    (this.cjk_name && *this.cjk_name &&
	     (this.mem_buf[spec.type] || !same_font_path(this.name[spec.type], this.index[spec.type], this.cjk_name, this.cjk_index)))) {
		cjk = ensure_cjk_fallback_face();
	}

	FT_Face primary = configured;
	FT_Face fallback = cjk;
	if (should_use_cjk_as_primary(spec.type, configured, cjk)) {
		primary = cjk;
		fallback = (configured && configured != cjk) ? configured : NULL;
	} else if (!primary && cjk) {
		primary = cjk;
		fallback = NULL;
	}
	if (!primary)
		SYSERROR("Cannot open font %s", this.name[spec.type] ? this.name[spec.type] : "(null)");

	if (!apply_face_size(primary, spec.size)) {
		WARNING("Cannot set the size of font %s to %d", this.name[spec.type], spec.size);
		return false;
	}
	font->face = primary;
	font->fallback = fallback;
	font->ascent = FT_CEIL(primary->size->metrics.ascender);
	font->height = font->ascent - FT_FLOOR(primary->size->metrics.descender);
	return true;
}

// Distance from the top of the character cell to the baseline, the same value
// GDI reports as TEXTMETRIC::tmAscent. The original engine positions text by
// the cell top, so this determines where a glyph lands on the screen.
static int cell_ascent(const Font *font) {
	TT_OS2 *os2 = FT_Get_Sfnt_Table(font->face, FT_SFNT_OS2);
	if (!os2 || os2->version == 0xffff || !os2->usWinAscent)
		return font->ascent;
	int upem = font->face->units_per_EM;
	return (os2->usWinAscent * font->face->size->metrics.y_ppem + upem / 2) / upem;
}

int font_cell_overhang(FontSpec spec) {
	Font font;
	if (!font_select(spec, &font))
		return 0;
	return font.ascent - cell_ascent(&font);
}

static FT_Face load_glyph(FontSpec spec, FT_Face face, FT_Face fallback, int code) {
	FT_Face chosen = face;
	if (fallback && fallback != face &&
	    FT_Get_Char_Index(face, (FT_ULong)code) == 0 &&
	    FT_Get_Char_Index(fallback, (FT_ULong)code) != 0) {
		if (apply_face_size(fallback, spec.size))
			chosen = fallback;
	}
	if (FT_Load_Char(chosen, code, FT_LOAD_DEFAULT))
		return NULL;
	if (spec.weight == FONT_WEIGHT_BOLD) {
		// Approximate GDI's synthetic bold without changing the advance.
		// Expand outlines before rasterization so antialiased edges are
		// generated only once.
		FT_GlyphSlot slot = chosen->glyph;
		if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
			// At small sizes, use half-pixel emboldening to better match
			// GDI's synthetic bold for the thin bitmap glyphs of MS Gothic
			// and MS Mincho.
			int xstrength = spec.size <= 22 ? 32 : 64;
			if (FT_Outline_EmboldenXY(&slot->outline, xstrength, 0))
				return NULL;
		} else if (slot->format == FT_GLYPH_FORMAT_BITMAP) {
			if (FT_GlyphSlot_Own_Bitmap(slot) ||
			    FT_Bitmap_Embolden(ft_library, &slot->bitmap, 64, 0))
				return NULL;
		}
	}
	return chosen;
}

static uint32_t glyph_hash(const void *p) {
	const GlyphKey *key = p;
	uint32_t hash = (uint32_t)key->code;
	hash = hash * 31 + key->spec.type;
	hash = hash * 31 + key->spec.weight;
	hash = hash * 31 + key->spec.size;
	return hash * 31 + key->antialias;
}

static bool glyph_key_equal(const void *a, const void *b) {
	const GlyphKey *ka = a;
	const GlyphKey *kb = b;
	return ka->spec.type == kb->spec.type &&
	       ka->spec.weight == kb->spec.weight &&
	       ka->spec.size == kb->spec.size &&
	       ka->code == kb->code && ka->antialias == kb->antialias;
}

static void glyph_destroy(void *data) {
	Glyph *glyph = data;
	FT_Bitmap_Done(ft_library, &glyph->bitmap);
	free(glyph);
}

// Load and render a glyph on a cache miss. If allocation fails, return a
// temporary view of the face's glyph slot so text rendering can continue.
static const Glyph *get_glyph(FontSpec spec, FT_Face face, FT_Face fallback, int code, bool antialias) {
	GlyphKey key = {spec, code, antialias};
	const Glyph *cached = cache_get(glyph_cache, &key);
	if (cached)
		return cached;

	FT_Face used = load_glyph(spec, face, fallback, code);
	if (!used)
		return NULL;
	FT_GlyphSlot slot = used->glyph;
	static Glyph temporary;
	temporary.advance = slot->advance.x;
	FT_Bitmap_Init(&temporary.bitmap);
	if (FT_Render_Glyph(slot, antialias ? FT_RENDER_MODE_NORMAL : FT_RENDER_MODE_MONO))
		return &temporary;
	temporary.bitmap_left = slot->bitmap_left;
	temporary.bitmap_top = slot->bitmap_top;
	temporary.bitmap = slot->bitmap;

	size_t bitmap_size = slot->bitmap.rows * (size_t)abs(slot->bitmap.pitch);
	size_t cache_size = sizeof(Glyph) + bitmap_size;
	if (cache_size > GLYPH_CACHE_LIMIT)
		return &temporary;

	Glyph *glyph = calloc(1, sizeof(Glyph));
	if (!glyph)
		return &temporary;
	FT_Bitmap_Init(&glyph->bitmap);
	if (FT_Bitmap_Copy(ft_library, &slot->bitmap, &glyph->bitmap)) {
		FT_Bitmap_Done(ft_library, &glyph->bitmap);
		free(glyph);
		return &temporary;
	}
	glyph->advance = slot->advance.x;
	glyph->bitmap_left = slot->bitmap_left;
	glyph->bitmap_top = slot->bitmap_top;
	if (cache_insert(glyph_cache, &key, glyph, cache_size) != CACHE_INSERT_OK) {
		glyph_destroy(glyph);
		return &temporary;
	}
	return glyph;
}

// Total advance of `str_utf8`, in pixels. A negative `len` means the whole
// string, otherwise only its first `len` bytes are measured.
static int text_width(FontSpec spec, const Font *font, const char *str_utf8, int len,
		      bool antialias) {
	const char *end = len < 0 ? NULL : str_utf8 + len;
	int pen = 0;  // 26.6

	while (*str_utf8 && (!end || str_utf8 < end)) {
		const Glyph *glyph = get_glyph(spec, font->face, font->fallback,
		                               utf8_next_codepoint(&str_utf8), antialias);
		if (glyph)
			pen += glyph->advance;
	}
	return FT_CEIL(pen);
}

// Composite a rendered glyph into `dst`, which is either an ARGB8888 surface
// (the glyph is drawn in `color`, its coverage scaled by `color.a` becoming the
// alpha value) or an INDEX8 surface (covered pixels are set to the index 1).
static void blit_glyph(const FT_Bitmap *bmp, SDL_Surface *dst, int x, int y, SDL_Color color) {
	int bpp = sdl_SurfaceBytesPerPixel(dst);
	uint32_t rgb = color.r << 16 | color.g << 8 | color.b;

	for (unsigned int row = 0; row < bmp->rows; row++) {
		int dy = y + row;
		if (dy < 0 || dy >= dst->h)
			continue;
		const uint8_t *src = bmp->buffer + row * bmp->pitch;
		uint8_t *dst_row = (uint8_t *)dst->pixels + dy * dst->pitch;
		for (unsigned int col = 0; col < bmp->width; col++) {
			int dx = x + col;
			if (dx < 0 || dx >= dst->w)
				continue;
			uint8_t coverage;
			switch (bmp->pixel_mode) {
			case FT_PIXEL_MODE_MONO:
				coverage = src[col >> 3] & (0x80 >> (col & 7)) ? 255 : 0;
				break;
			case FT_PIXEL_MODE_GRAY:
				coverage = src[col];
				break;
			default:
				continue;
			}
			if (!coverage)
				continue;
			uint8_t *dp = dst_row + dx * bpp;
			if (bpp == 4)
				*(uint32_t *)dp = (uint32_t)(coverage * color.a / 255) << 24 | rgb;
			else
				*dp = 1;
		}
	}
}

SDL_Surface *font_render_text(FontSpec spec, const char *str_utf8, SDL_Color color, bool antialias) {
	Font font;
	if (!font_select(spec, &font))
		return NULL;
	int width = max(text_width(spec, &font, str_utf8, -1, antialias), 1);

	SDL_Surface *sf;
	if (antialias) {
		sf = sdl_CreateSurface(width, font.height, SDL_PIXELFORMAT_ARGB8888);
		if (sf)
			SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_BLEND);
	} else {
		sf = sdl_CreateSurface(width, font.height, SDL_PIXELFORMAT_INDEX8);
		if (sf) {
			SDL_Color pal[2] = {{0, 0, 0, 0}, {color.r, color.g, color.b, 255}};
			SDL_SetPaletteColors(SDL_GetSurfacePalette(sf), pal, 0, 2);
			SDL_SetSurfaceColorKey(sf, true, 0);
		}
	}
	if (!sf) {
		WARNING("Text rendering failed: %s", SDL_GetError());
		return NULL;
	}

	int pen = 0;  // 26.6
	while (*str_utf8) {
		const Glyph *glyph = get_glyph(spec, font.face, font.fallback,
		                               utf8_next_codepoint(&str_utf8), antialias);
		if (!glyph)
			continue;
		blit_glyph(&glyph->bitmap, sf, FT_FLOOR(pen) + glyph->bitmap_left,
		           font.ascent - glyph->bitmap_top, color);
		pen += glyph->advance;
	}
	return sf;
}

void font_measure_text(FontSpec spec, const char *str_utf8, int len, bool antialias,
		       int *w, int *h) {
	if (w) *w = 0;
	if (h) *h = 0;
	Font font;
	if (!font_select(spec, &font))
		return;
	if (h)
		*h = font.height;
	if (w)
		*w = text_width(spec, &font, str_utf8, len, antialias);
}

void font_init(void) {
	cache_clear(glyph_cache);
	this.antialiase_on = false;

	if (!ft_library && FT_Init_FreeType(&ft_library))
		SYSERROR("Failed to initialize FreeType");
	if (!glyph_cache) {
		CacheOps ops = {
			.key_size = sizeof(GlyphKey),
			.hash = glyph_hash,
			.equal = glyph_key_equal,
			.destroy = glyph_destroy,
		};
		glyph_cache = cache_new(GLYPH_CACHE_LIMIT, &ops);
	}
}

static void reset_primary_slot(FontType type) {
	if (this.face[type]) {
		FT_Done_Face(this.face[type]);
		this.face[type] = NULL;
	}
	free(this.mem_buf[type]);
	this.mem_buf[type] = NULL;
	this.mem_size[type] = 0;
	this.sc_probed[type] = false;
	this.sc_covers[type] = false;
}

static void reset_cjk_slot(void) {
	if (this.cjk_face) {
		FT_Done_Face(this.cjk_face);
		this.cjk_face = NULL;
	}
	free(this.cjk_mem_buf);
	this.cjk_mem_buf = NULL;
	this.cjk_mem_size = 0;
	this.cjk_attempted = false;
}

void font_set_name_and_index(FontType type, const char *name, int index) {
	if (type >= FONTTYPEMAX) {
		WARNING("Invalid font type %d", type);
		return;
	}
	// Cached glyphs include the font type but not the font file name.
	cache_clear(glyph_cache);
	reset_primary_slot(type);
	this.name[type] = name;
	this.index[type] = index;
}

void font_set_memory_face(FontType type, const uint8_t *data, size_t size, int index) {
	if (type >= FONTTYPEMAX) {
		WARNING("Invalid font type %d", type);
		return;
	}
	cache_clear(glyph_cache);
	reset_primary_slot(type);
	this.name[type] = NULL;
	this.index[type] = index;
	if (data && size > 0) {
		this.mem_buf[type] = malloc(size);
		if (this.mem_buf[type]) {
			memcpy(this.mem_buf[type], data, size);
			this.mem_size[type] = size;
		}
	}
}

void font_set_cjk_fallback(const char *name, int index) {
	cache_clear(glyph_cache);
	reset_cjk_slot();
	this.cjk_name = name;
	this.cjk_index = index;
}

void font_set_cjk_fallback_memory(const uint8_t *data, size_t size, int index) {
	cache_clear(glyph_cache);
	reset_cjk_slot();
	this.cjk_name = NULL;
	this.cjk_index = index;
	if (data && size > 0) {
		this.cjk_mem_buf = malloc(size);
		if (this.cjk_mem_buf) {
			memcpy(this.cjk_mem_buf, data, size);
			this.cjk_mem_size = size;
		}
	}
}

void font_set_cjk_font_priority(bool enable) {
	if (this.cjk_font_priority != enable) {
		this.cjk_font_priority = enable;
		cache_clear(glyph_cache);
	}
}

bool font_get_cjk_font_priority(void) {
	return this.cjk_font_priority;
}

bool font_is_using_cjk_primary(FontType type) {
	if (type >= FONTTYPEMAX)
		return false;
	FT_Face configured = ensure_primary_face(type);
	FT_Face cjk = NULL;
	if (this.cjk_mem_buf ||
	    (this.cjk_name && *this.cjk_name &&
	     (this.mem_buf[type] || !same_font_path(this.name[type], this.index[type], this.cjk_name, this.cjk_index)))) {
		cjk = ensure_cjk_fallback_face();
	}
	return should_use_cjk_as_primary(type, configured, cjk);
}

bool font_file_covers_sc(const char *name, int index) {
	if (!name || !*name)
		return false;
	if (!ft_library && FT_Init_FreeType(&ft_library))
		return false;
	FT_Face face = open_face(name, index);
	if (!face)
		return false;
	bool ok = face_covers_sc(face);
	FT_Done_Face(face);
	return ok;
}

bool font_memory_covers_sc(const uint8_t *data, size_t size, int index) {
	if (!data || size == 0)
		return false;
	if (!ft_library && FT_Init_FreeType(&ft_library))
		return false;
	FT_Face face = open_memory_face(data, size, index);
	if (!face)
		return false;
	bool ok = face_covers_sc(face);
	FT_Done_Face(face);
	return ok;
}

void font_set_antialias(bool enable) {
	this.antialiase_on = enable;
}

bool font_get_antialias(void) {
	return this.antialiase_on;
}

CacheStats font_get_cache_stats(void) {
	return cache_get_stats(glyph_cache);
}

#ifdef __EMSCRIPTEN__
bool load_mincho_font(void) {
	return true;
}
#endif
