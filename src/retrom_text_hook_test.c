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

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H

#include "font.h"
#include "hankaku.h"
#include "retrom_text_hook.h"
#include "sdl_compat.h"
#include "unittest.h"
#include "utfsjis.h"

/* ---------------- RTXTTHK1 binary builder for tests ---------------- */

typedef struct {
	uint8_t *data;
	size_t len;
	size_t cap;
} ByteBuf;

static void bb_init(ByteBuf *b) {
	b->data = NULL;
	b->len = 0;
	b->cap = 0;
}

static void bb_free(ByteBuf *b) {
	free(b->data);
	b->data = NULL;
	b->len = b->cap = 0;
}

static void bb_reserve(ByteBuf *b, size_t extra) {
	if (b->len + extra <= b->cap) return;
	size_t next = b->cap ? b->cap * 2 : 256;
	while (next < b->len + extra) next *= 2;
	b->data = realloc(b->data, next);
	ASSERT_TRUE(b->data != NULL);
	b->cap = next;
}

static void bb_push(ByteBuf *b, const void *src, size_t n) {
	bb_reserve(b, n);
	memcpy(b->data + b->len, src, n);
	b->len += n;
}

static void bb_push_u8(ByteBuf *b, uint8_t v) {
	bb_push(b, &v, 1);
}

static void bb_push_u32_le(ByteBuf *b, uint32_t v) {
	uint8_t raw[4] = {
		(uint8_t)(v & 0xffu),
		(uint8_t)((v >> 8) & 0xffu),
		(uint8_t)((v >> 16) & 0xffu),
		(uint8_t)((v >> 24) & 0xffu),
	};
	bb_push(b, raw, 4);
}

static void bb_push_u16_be(ByteBuf *b, uint16_t v) {
	uint8_t raw[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xffu) };
	bb_push(b, raw, 2);
}

static void bb_push_u32_be(ByteBuf *b, uint32_t v) {
	uint8_t raw[4] = {
		(uint8_t)((v >> 24) & 0xffu),
		(uint8_t)((v >> 16) & 0xffu),
		(uint8_t)((v >> 8) & 0xffu),
		(uint8_t)(v & 0xffu),
	};
	bb_push(b, raw, 4);
}

typedef struct {
	const char *key;
	const char *val;
} KV;

static void bb_push_section(ByteBuf *b, const KV *items, size_t count) {
	bb_push_u32_le(b, (uint32_t)count);
	for (size_t i = 0; i < count; i++) {
		uint32_t klen = (uint32_t)strlen(items[i].key);
		uint32_t vlen = (uint32_t)strlen(items[i].val);
		bb_push_u32_le(b, klen);
		bb_push(b, items[i].key, klen);
		bb_push_u32_le(b, vlen);
		bb_push(b, items[i].val, vlen);
	}
}

static void build_hook_blob(ByteBuf *out, uint32_t flags,
                            const KV *speakers, size_t n_speakers,
                            const KV *by_id, size_t n_by_id,
                            const KV *by_text, size_t n_by_text) {
	bb_init(out);
	bb_push(out, "RTXTTHK1", 8);
	bb_push_u32_le(out, 1u);
	bb_push_u32_le(out, flags);
	bb_push_section(out, speakers, n_speakers);
	bb_push_section(out, by_id, n_by_id);
	bb_push_section(out, by_text, n_by_text);
}

/* ---------------- Synthetic TrueType / Variable TTF builders ---------------- */

static void put16_be(uint8_t *p, uint16_t v) {
	p[0] = (uint8_t)(v >> 8);
	p[1] = (uint8_t)(v & 0xffu);
}

static void put32_be(uint8_t *p, uint32_t v) {
	p[0] = (uint8_t)((v >> 24) & 0xffu);
	p[1] = (uint8_t)((v >> 16) & 0xffu);
	p[2] = (uint8_t)((v >> 8) & 0xffu);
	p[3] = (uint8_t)(v & 0xffu);
}

static int cmp_u16(const void *a, const void *b) {
	uint16_t ua = *(const uint16_t *)a;
	uint16_t ub = *(const uint16_t *)b;
	return (ua > ub) - (ua < ub);
}

typedef struct {
	const char tag[4];
	const uint8_t *data;
	size_t len;
} SfntTable;

static void assemble_sfnt(ByteBuf *out, const SfntTable *tables, size_t ntables) {
	bb_init(out);
	uint16_t search_range = 16;
	uint16_t entry_selector = 0;
	while ((size_t)(search_range * 2) <= ntables * 16) {
		search_range *= 2;
		entry_selector++;
	}
	uint16_t range_shift = (uint16_t)(ntables * 16 - search_range);
	bb_push_u32_be(out, 0x00010000u);
	bb_push_u16_be(out, (uint16_t)ntables);
	bb_push_u16_be(out, search_range);
	bb_push_u16_be(out, entry_selector);
	bb_push_u16_be(out, range_shift);

	size_t dir_start = out->len;
	for (size_t i = 0; i < ntables; i++) {
		uint8_t zeros[16] = {0};
		bb_push(out, zeros, 16);
	}
	for (size_t i = 0; i < ntables; i++) {
		while (out->len % 4 != 0) bb_push_u8(out, 0);
		uint32_t off = (uint32_t)out->len;
		bb_push(out, tables[i].data, tables[i].len);
		uint8_t *entry = out->data + dir_start + i * 16;
		memcpy(entry, tables[i].tag, 4);
		put32_be(entry + 4, 0);
		put32_be(entry + 8, off);
		put32_be(entry + 12, (uint32_t)tables[i].len);
	}
}

static void build_cmap_format4(ByteBuf *out, const uint16_t *codepoints, size_t count) {
	uint16_t *sorted = malloc((count + 1) * sizeof(uint16_t));
	ASSERT_TRUE(sorted != NULL);
	memcpy(sorted, codepoints, count * sizeof(uint16_t));
	qsort(sorted, count, sizeof(uint16_t), cmp_u16);
	size_t unique = 0;
	for (size_t i = 0; i < count; i++) {
		if (unique == 0 || sorted[i] != sorted[unique - 1])
			sorted[unique++] = sorted[i];
	}

	uint16_t seg_count = (uint16_t)(unique + 1);
	uint16_t seg_count_x2 = (uint16_t)(seg_count * 2);
	uint16_t search_range = 2;
	uint16_t entry_selector = 0;
	while (search_range * 2 <= seg_count_x2) {
		search_range *= 2;
		entry_selector++;
	}
	uint16_t range_shift = (uint16_t)(seg_count_x2 - search_range);
	uint16_t subtable_len = (uint16_t)(16 + seg_count * 8);

	bb_init(out);
	bb_push_u16_be(out, 0); // version
	bb_push_u16_be(out, 1); // numTables
	bb_push_u16_be(out, 3); // platformID = Windows
	bb_push_u16_be(out, 1); // encodingID = Unicode BMP
	bb_push_u32_be(out, 12); // offset

	bb_push_u16_be(out, 4); // format 4
	bb_push_u16_be(out, subtable_len);
	bb_push_u16_be(out, 0); // language
	bb_push_u16_be(out, seg_count_x2);
	bb_push_u16_be(out, search_range);
	bb_push_u16_be(out, entry_selector);
	bb_push_u16_be(out, range_shift);

	// endCode
	for (size_t i = 0; i < unique; i++) bb_push_u16_be(out, sorted[i]);
	bb_push_u16_be(out, 0xFFFFu);
	bb_push_u16_be(out, 0); // reservedPad
	// startCode
	for (size_t i = 0; i < unique; i++) bb_push_u16_be(out, sorted[i]);
	bb_push_u16_be(out, 0xFFFFu);
	// idDelta: map every codepoint to glyph 1 -> (cp + delta) mod 65536 == 1
	for (size_t i = 0; i < unique; i++) {
		uint16_t delta = (uint16_t)((1u - sorted[i]) & 0xFFFFu);
		bb_push_u16_be(out, delta);
	}
	bb_push_u16_be(out, 1); // sentinel 0xFFFF -> glyph 0
	// idRangeOffset = 0
	for (size_t i = 0; i < seg_count; i++) bb_push_u16_be(out, 0);
	free(sorted);
}

static void build_synthetic_ttf(ByteBuf *out, const uint16_t *codepoints, size_t count,
                                uint8_t rect_width, uint16_t advance_em) {
	uint8_t head[54] = {0};
	head[1] = 1;
	put32_be(head + 12, 0x5F0F3CF5u);
	put16_be(head + 18, 1000);

	uint8_t hhea[36] = {0};
	hhea[1] = 1;
	put16_be(hhea + 4, 800);
	put16_be(hhea + 6, (uint16_t)(int16_t)-200);
	put16_be(hhea + 34, 2);

	uint8_t maxp[32] = {0};
	put32_be(maxp, 0x00010000u);
	put16_be(maxp + 4, 2); // numGlyphs = 2
	put16_be(maxp + 6, 4); // maxPoints
	put16_be(maxp + 8, 1); // maxContours

	uint8_t hmtx[8] = {0};
	put16_be(hmtx + 0, 500);
	put16_be(hmtx + 4, advance_em);

	// Glyph 1: filled rectangle (0,0)-(rect_width, 700)
	uint8_t glyf[22] = {
		0, 1, // numberOfContours = 1
		0, 0, 0, 0, // xMin, yMin
		0, rect_width, 2, 188, // xMax, yMax = 700
		0, 3, // endPtsOfContours[0] = 3
		0, 0, // instructionLength = 0
		0x31, 0x33, 0x11, 0x23,
		rect_width, rect_width,
		2, 188,
	};
	uint8_t loca[6] = {0};
	put16_be(loca + 4, (uint16_t)(sizeof(glyf) / 2));

	ByteBuf cmap;
	build_cmap_format4(&cmap, codepoints, count);

	SfntTable tables[] = {
		{"cmap", cmap.data, cmap.len},
		{"glyf", glyf, sizeof(glyf)},
		{"head", head, sizeof(head)},
		{"hhea", hhea, sizeof(hhea)},
		{"hmtx", hmtx, sizeof(hmtx)},
		{"loca", loca, sizeof(loca)},
		{"maxp", maxp, sizeof(maxp)},
	};
	assemble_sfnt(out, tables, sizeof(tables) / sizeof(tables[0]));
	bb_free(&cmap);
}

// Synthetic variable font: 'A' is 100 em wide at default wght=100, expands +400 em at wght=900
// (so wght=400 renders 250 em wide, strictly thicker than default wght=100).
static void build_synthetic_variable_wght_ttf(ByteBuf *out) {
	uint8_t head[54] = {0};
	head[1] = 1;
	put32_be(head + 12, 0x5F0F3CF5u);
	put16_be(head + 18, 1000);

	uint8_t hhea[36] = {0};
	hhea[1] = 1;
	put16_be(hhea + 4, 800);
	put16_be(hhea + 6, (uint16_t)(int16_t)-200);
	put16_be(hhea + 34, 2);

	uint8_t maxp[32] = {0};
	put32_be(maxp, 0x00010000u);
	put16_be(maxp + 4, 2);
	put16_be(maxp + 6, 4);
	put16_be(maxp + 8, 1);

	uint8_t hmtx[8] = {0};
	put16_be(hmtx + 0, 500);
	put16_be(hmtx + 4, 700);

	uint8_t glyf[22] = {
		0, 1,
		0, 0, 0, 0,
		0, 100, 2, 188,
		0, 3,
		0, 0,
		0x31, 0x33, 0x11, 0x23,
		100, 100,
		2, 188,
	};
	uint8_t loca[6] = {0};
	put16_be(loca + 4, (uint16_t)(sizeof(glyf) / 2));

	uint16_t cp_a = 'A';
	ByteBuf cmap;
	build_cmap_format4(&cmap, &cp_a, 1);

	// fvar: 1 axis ("wght"), min=100, default=100, max=900, 2 named instances (100, 400)
	uint8_t fvar[52] = {0};
	put16_be(fvar + 0, 1); // majorVersion
	put16_be(fvar + 4, 16); // axesArrayOffset
	put16_be(fvar + 6, 2); // reserved (countSizePairs)
	put16_be(fvar + 8, 1); // axisCount
	put16_be(fvar + 10, 20); // axisSize
	put16_be(fvar + 12, 2); // instanceCount
	put16_be(fvar + 14, 8); // instanceSize = 4 + axisCount * 4
	memcpy(fvar + 16, "wght", 4);
	put32_be(fvar + 20, 100u << 16);
	put32_be(fvar + 24, 100u << 16);
	put32_be(fvar + 28, 900u << 16);
	put16_be(fvar + 34, 256);
	// Instance 1: wght=100.0
	put16_be(fvar + 36, 257);
	put32_be(fvar + 40, 100u << 16);
	// Instance 2: wght=400.0
	put16_be(fvar + 44, 258);
	put32_be(fvar + 48, 400u << 16);

	// gvar: 1 tuple at peak +1.0 (wght=900) expanding p1 and p2 X by +400 em.
	// Per OpenType gvar spec, set PRIVATE_POINT_NUMBERS (0x2000) with leading 0x00 (all points).
	uint8_t serialized[19];
	serialized[0] = 0x00; // packed point numbers: 0 => all points (4 outline + 4 phantom)
	serialized[1] = 0x47; // 16-bit deltas for 8 points (X)
	int16_t dxs[8] = {0, 400, 400, 0, 0, 0, 0, 0};
	for (int i = 0; i < 8; i++) put16_be(serialized + 2 + i * 2, (uint16_t)dxs[i]);
	serialized[18] = 0x87; // 8 zero deltas (Y)

	uint8_t glyph1_gvar[30] = {0};
	put16_be(glyph1_gvar + 0, 1); // tupleVariationCount = 1
	put16_be(glyph1_gvar + 2, 10); // dataOffset = 4 + 6
	put16_be(glyph1_gvar + 4, (uint16_t)sizeof(serialized));
	put16_be(glyph1_gvar + 6, 0xA000u); // EMBEDDED_PEAK_TUPLE | PRIVATE_POINT_NUMBERS
	put16_be(glyph1_gvar + 8, 0x4000u); // peak = +1.0 (F2DOT14)
	memcpy(glyph1_gvar + 10, serialized, sizeof(serialized));

	uint8_t gvar[26 + sizeof(glyph1_gvar)] = {0};
	put16_be(gvar + 0, 1);
	put16_be(gvar + 4, 1);
	put32_be(gvar + 8, 26);
	put16_be(gvar + 12, 2);
	put16_be(gvar + 14, 0);
	put32_be(gvar + 16, 26);
	put16_be(gvar + 20, 0);
	put16_be(gvar + 22, 0);
	put16_be(gvar + 24, (uint16_t)(sizeof(glyph1_gvar) / 2));
	memcpy(gvar + 26, glyph1_gvar, sizeof(glyph1_gvar));

	SfntTable tables[] = {
		{"cmap", cmap.data, cmap.len},
		{"fvar", fvar, sizeof(fvar)},
		{"glyf", glyf, sizeof(glyf)},
		{"gvar", gvar, sizeof(gvar)},
		{"head", head, sizeof(head)},
		{"hhea", hhea, sizeof(hhea)},
		{"hmtx", hmtx, sizeof(hmtx)},
		{"loca", loca, sizeof(loca)},
		{"maxp", maxp, sizeof(maxp)},
	};
	assemble_sfnt(out, tables, sizeof(tables) / sizeof(tables[0]));
	bb_free(&cmap);
}

static size_t surface_ink_pixels(SDL_Surface *sf) {
	ASSERT_TRUE(sf != NULL);
	size_t count = 0;
	int bpp = sdl_SurfaceBytesPerPixel(sf);
	for (int y = 0; y < sf->h; y++) {
		const uint8_t *row = (const uint8_t *)sf->pixels + y * sf->pitch;
		for (int x = 0; x < sf->w; x++) {
			if (bpp == 4) {
				uint32_t px = *(const uint32_t *)(row + x * 4);
				if ((px >> 24) > 0) count++;
			} else {
				if (row[x] != 0) count++;
			}
		}
	}
	return count;
}

static const uint16_t kAllScProbe[24] = {
	0x8FD9, 0x4EEC, 0x8BF4, 0x6CA1, 0x5BF9, 0x8BA9, 0x8FD8, 0x8FDB,
	0x7ED9, 0x8FC7, 0x4F1A, 0x6765, 0x7740, 0x91CC, 0x4E48, 0x4E3A,
	0x79CD, 0x6837, 0x70B9, 0x5934, 0x9CB7, 0x908B, 0x9062, 0x9AA4,
};

static void test_rtxtthk1_parse_and_validation(void) {
	retrom_text_hook_clear();
	ASSERT_FALSE(retrom_text_hook_is_active());
	ASSERT_FALSE(retrom_text_hook_font_priority());

	// Empty table with font_priority=1
	ByteBuf blob;
	build_hook_blob(&blob, RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY, NULL, 0, NULL, 0, NULL, 0);
	ASSERT_EQUAL((int)blob.len, 28);
	ASSERT_TRUE(retrom_text_hook_load(blob.data, blob.len));
	ASSERT_TRUE(retrom_text_hook_is_active());
	ASSERT_TRUE(retrom_text_hook_font_priority());
	ASSERT_FALSE(retrom_text_hook_has_mappings());
	bb_free(&blob);

	// Empty table with font_priority=0
	build_hook_blob(&blob, 0, NULL, 0, NULL, 0, NULL, 0);
	ASSERT_TRUE(retrom_text_hook_load(blob.data, blob.len));
	ASSERT_TRUE(retrom_text_hook_is_active());
	ASSERT_FALSE(retrom_text_hook_font_priority());
	bb_free(&blob);

	// Invalid magic
	build_hook_blob(&blob, 1, NULL, 0, NULL, 0, NULL, 0);
	blob.data[0] = 'X';
	ASSERT_FALSE(retrom_text_hook_load(blob.data, blob.len));
	ASSERT_FALSE(retrom_text_hook_is_active());
	bb_free(&blob);

	// Wrong version
	build_hook_blob(&blob, 1, NULL, 0, NULL, 0, NULL, 0);
	blob.data[8] = 2;
	ASSERT_FALSE(retrom_text_hook_load(blob.data, blob.len));
	bb_free(&blob);

	// Truncated
	build_hook_blob(&blob, 1, NULL, 0, NULL, 0, NULL, 0);
	ASSERT_FALSE(retrom_text_hook_load(blob.data, blob.len - 1));
	bb_free(&blob);

	// Trailing garbage
	build_hook_blob(&blob, 1, NULL, 0, NULL, 0, NULL, 0);
	bb_push_u8(&blob, 0);
	ASSERT_FALSE(retrom_text_hook_load(blob.data, blob.len));
	bb_free(&blob);

	// Invalid UTF-8 in key
	KV bad_utf8[] = {{ "\xFF\xFE", "ok" }};
	build_hook_blob(&blob, 1, NULL, 0, NULL, 0, bad_utf8, 1);
	ASSERT_FALSE(retrom_text_hook_load(blob.data, blob.len));
	bb_free(&blob);
}

static void test_utf8_interception_and_normalization(void) {
	const char *anomaly = "\xE3\x80\x90Retrom\xE5\xAE\x9E\xE6\xB5\x8B\xE3\x80\x91\xE9\xB2\xB7\xE9\xB1\xBC\xE7\x83\xA7\xC2\xB7\xE9\x82\x8B\xE9\x81\xA2\xC2\xB7\xE9\xAA\xA4";
	// 【Retrom实测】鲷鱼烧·邋遢·骤

	KV speakers[] = {
		{ "\xE7\x9C\x9F\xE7\x94\xB1\xE7\xBE\x8E", "\xE7\x9C\x9F\xE7\x94\xB1\xE7\xBE\x8E\xE5\xAE\x9E\xE6\xB5\x8B" }, // 真由美 -> 真由美实测
	};
	KV by_id[] = {
		{ "msg_001", anomaly },
	};
	KV by_text[] = {
		{ "\xE5\xA4\xA7\xE4\xB8\x88\xE5\xA4\xAB\xE3\x81\xA0\xE3\x82\x88\xE3\x80\x82", anomaly }, // 大丈夫だよ。 -> 【Retrom实测】鲷鱼烧·邋遢·骤
		{ "\xE3\x80\x8C\xE3\x81\x8A\xE3\x81\xAF\xE3\x82\x88\xE3\x81\x86\xE3\x80\x8D", "\xE3\x80\x8C\xE6\x97\xA9\xE4\xB8\x8A\xE5\xA5\xBD\xE3\x80\x8D" }, // 「おはよう」 -> 「早上好」
		{ "\xE5\x8D\xB3\xE5\xB0\x86\xE8\xBF\x94\xE5\x9B\x9E\xE5\x88\x9D\xE5\xA7\x8B\xE7\x95\x8C\xE9\x9D\xA2", anomaly }, // 即将返回初始界面 -> anomaly
		{ "\xE6\x98\xA8\xE6\x97\xA5\xE3\x81\xA4\xE3\x82\x81\xE3\x81\xA6\xE3\x81\x8A\xE3\x81\x84\xE3\x81\x9F\xE3\x81\x8B\xE3\x82\x89\xE3\x80\x82", "\xE6\x98\xA8\xE5\xA4\xA9\xE5\xB0\xB1\xE6\x94\xB6\xE6\x8B\xBE\xE5\xA5\xBD\xE4\xBA\x86\xE3\x80\x82" }, // 昨日つめておいたから。 -> 昨天就收拾好了。
	};

	ByteBuf blob;
	build_hook_blob(&blob, RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY,
	                speakers, 1, by_id, 1, by_text, 4);
	ASSERT_TRUE(retrom_text_hook_load(blob.data, blob.len));
	ASSERT_EQUAL((int)retrom_text_hook_speaker_count(), 1);
	ASSERT_EQUAL((int)retrom_text_hook_by_id_count(), 1);
	ASSERT_EQUAL((int)retrom_text_hook_by_text_count(), 4);
	bb_free(&blob);

	// byId lookup
	char *id_res = retrom_text_hook_resolve_by_id("msg_001");
	ASSERT_STRCMP(id_res, anomaly);
	free(id_res);

	// Shift-JIS source bytes (with hankaku kana converted by han2zen, matching xsystem35 runtime!)
	// 大丈夫だよ。 in SJIS: 91 E5 8F E4 95 76 82 BE 82 E6 81 42
	const uint8_t sjis_src[] = { 0x91, 0xE5, 0x8F, 0xE4, 0x95, 0x76, 0x82, 0xBE, 0x82, 0xE6, 0x81, 0x42, 0x00 };
	uint8_t *zen = han2zen(sjis_src, SHIFT_JIS);
	char *utf8_from_sjis = codeconv(UTF8, SHIFT_JIS, (const char *)zen);
	char *tr_sjis = retrom_text_hook_translate_utf8(utf8_from_sjis);
	ASSERT_STRCMP(tr_sjis, anomaly);
	// Double-translation guard: already-translated output must NOT be re-translated.
	ASSERT_TRUE(retrom_text_hook_is_translated_output(tr_sjis));
	ASSERT_NULL(retrom_text_hook_translate_utf8(tr_sjis));
	free(tr_sjis);
	free(utf8_from_sjis);
	free(zen);

	// GBK source bytes -> UTF-8 Simplified Chinese interception (no CP932 loss!)
	char *gbk_src = codeconv(GBK, UTF8, "\xE5\x8D\xB3\xE5\xB0\x86\xE8\xBF\x94\xE5\x9B\x9E\xE5\x88\x9D\xE5\xA7\x8B\xE7\x95\x8C\xE9\x9D\xA2");
	char *utf8_from_gbk = codeconv(UTF8, GBK, gbk_src);
	char *tr_gbk = retrom_text_hook_translate_utf8(utf8_from_gbk);
	ASSERT_STRCMP(tr_gbk, anomaly);
	free(tr_gbk);
	free(utf8_from_gbk);
	free(gbk_src);

	// Leading/trailing fullwidth & ASCII whitespace preservation
	char *ws_res = retrom_text_hook_translate_utf8("\xE3\x80\x80\xE5\xA4\xA7\xE4\xB8\x88\xE5\xA4\xAB\xE3\x81\xA0\xE3\x82\x88\xE3\x80\x82  ");
	ASSERT_TRUE(ws_res != NULL);
	ASSERT_TRUE(strncmp(ws_res, "\xE3\x80\x80", 3) == 0);
	ASSERT_TRUE(strstr(ws_res, anomaly) == ws_res + 3);
	ASSERT_STRCMP(ws_res + 3 + strlen(anomaly), "  ");
	free(ws_res);

	// Speaker 【name】 lookup and speaker+dialogue split
	char *spk = retrom_text_hook_translate_utf8("\xE3\x80\x90\xE7\x9C\x9F\xE7\x94\xB1\xE7\xBE\x8E\xE3\x80\x91");
	ASSERT_STRCMP(spk, "\xE3\x80\x90\xE7\x9C\x9F\xE7\x94\xB1\xE7\xBE\x8E\xE5\xAE\x9E\xE6\xB5\x8B\xE3\x80\x91");
	free(spk);

	char *combined = retrom_text_hook_translate_utf8(
		"\xE7\x9C\x9F\xE7\x94\xB1\xE7\xBE\x8E \xE3\x80\x8C\xE3\x81\x8A\xE3\x81\xAF\xE3\x82\x88\xE3\x81\x86\xE3\x80\x8D");
	ASSERT_STRCMP(combined,
		"\xE7\x9C\x9F\xE7\x94\xB1\xE7\xBE\x8E\xE5\xAE\x9E\xE6\xB5\x8B \xE3\x80\x8C\xE6\x97\xA9\xE4\xB8\x8A\xE5\xA5\xBD\xE3\x80\x8D");
	free(combined);

	// Multi-line fallback + CRLF normalization
	char *multi = retrom_text_hook_translate_utf8(
		"\xE5\xA4\xA7\xE4\xB8\x88\xE5\xA4\xAB\xE3\x81\xA0\xE3\x82\x88\xE3\x80\x82\r\n"
		"\xE6\x98\xA8\xE6\x97\xA5\xE3\x81\xA4\xE3\x82\x81\xE3\x81\xA6\xE3\x81\x8A\xE3\x81\x84\xE3\x81\x9F\xE3\x81\x8B\xE3\x82\x89\xE3\x80\x82");
	ASSERT_TRUE(multi != NULL);
	ASSERT_TRUE(strncmp(multi, anomaly, strlen(anomaly)) == 0);
	ASSERT_TRUE(multi[strlen(anomaly)] == '\n');
	free(multi);

	// SACT buffer translation preserving \n<sizeByte> and stripping |RB|base|ruby| for lookup
	char sact_raw[256];
	char *sjis_line1 = codeconv(SHIFT_JIS, UTF8, "|RB|\xE5\xA4\xA7\xE4\xB8\x88\xE5\xA4\xAB|\xE3\x81\xA0\xE3\x81\x84\xE3\x81\x98\xE3\x82\x87\xE3\x81\x86\xE3\x81\xB6|\xE3\x81\xA0\xE3\x82\x88\xE3\x80\x82");
	char *sjis_line2 = codeconv(SHIFT_JIS, UTF8, "\xE3\x80\x8C\xE3\x81\x8A\xE3\x81\xAF\xE3\x82\x88\xE3\x81\x86\xE3\x80\x8D");
	snprintf(sact_raw, sizeof(sact_raw), "%s\n%c%s", sjis_line1, (char)20, sjis_line2);
	bool sact_changed = false;
	char *sact_out = retrom_text_hook_translate_sact_buf(sact_raw, SHIFT_JIS, &sact_changed);
	ASSERT_TRUE(sact_changed);
	ASSERT_TRUE(sact_out != NULL);
	ASSERT_TRUE(strncmp(sact_out, anomaly, strlen(anomaly)) == 0);
	ASSERT_EQUAL((unsigned char)sact_out[strlen(anomaly)], '\n');
	ASSERT_EQUAL((unsigned char)sact_out[strlen(anomaly) + 1], 20);
	ASSERT_STRCMP(sact_out + strlen(anomaly) + 2, "\xE3\x80\x8C\xE6\x97\xA9\xE4\xB8\x8A\xE5\xA5\xBD\xE3\x80\x8D");
	free(sact_out);
	free(sjis_line1);
	free(sjis_line2);

	retrom_text_hook_clear();
}

static void test_sc_coverage_probe_and_font_priority(void) {
	font_init();

	// 1. Real JP-only fonts bundled in xsystem35-sdl2 fail the 24-char SC_COVERAGE_PROBE.
	ASSERT_FALSE(font_file_covers_sc(TEST_FONT_DIR "/MTLc3m.ttf", 0));
	ASSERT_FALSE(font_file_covers_sc(TEST_FONT_DIR "/mincho.ttf", 0));

	// 2. Synthetic Full SC font covering all 24 SC_COVERAGE_PROBE chars + anomaly string chars.
	const uint16_t full_sc_cps[] = {
		0x8FD9, 0x4EEC, 0x8BF4, 0x6CA1, 0x5BF9, 0x8BA9, 0x8FD8, 0x8FDB,
		0x7ED9, 0x8FC7, 0x4F1A, 0x6765, 0x7740, 0x91CC, 0x4E48, 0x4E3A,
		0x79CD, 0x6837, 0x70B9, 0x5934, 0x9CB7, 0x908B, 0x9062, 0x9AA4,
		0x3010, 0x3011, 0x00B7, 0x5B9E, 0x6D4B, 0x9C7C, 0x70E7,
		'R', 'e', 't', 'r', 'o', 'm',
	};
	ByteBuf full_sc_ttf;
	build_synthetic_ttf(&full_sc_ttf, full_sc_cps, sizeof(full_sc_cps) / sizeof(full_sc_cps[0]), 180, 600);
	ASSERT_TRUE(font_memory_covers_sc(full_sc_ttf.data, full_sc_ttf.len, 0));

	// Host CJK fallback font (distinct advance 800em and covers rare glyph U+7F55 '罕' too).
	const uint16_t host_cjk_cps[] = {
		0x8FD9, 0x4EEC, 0x8BF4, 0x6CA1, 0x5BF9, 0x8BA9, 0x8FD8, 0x8FDB,
		0x7ED9, 0x8FC7, 0x4F1A, 0x6765, 0x7740, 0x91CC, 0x4E48, 0x4E3A,
		0x79CD, 0x6837, 0x70B9, 0x5934, 0x9CB7, 0x908B, 0x9062, 0x9AA4,
		0x3010, 0x3011, 0x00B7, 0x5B9E, 0x6D4B, 0x9C7C, 0x70E7, 0x7F55,
		'R', 'e', 't', 'r', 'o', 'm',
	};
	ByteBuf host_cjk_ttf;
	build_synthetic_ttf(&host_cjk_ttf, host_cjk_cps, sizeof(host_cjk_cps) / sizeof(host_cjk_cps[0]), 220, 800);
	ASSERT_TRUE(font_memory_covers_sc(host_cjk_ttf.data, host_cjk_ttf.len, 0));

	// 3. Synthetic subset font missing 鲷(9CB7), 邋(908B), 遢(9062) — has the other 21 probe chars!
	uint16_t subset_cps[21];
	size_t si = 0;
	for (size_t i = 0; i < 24; i++) {
		if (kAllScProbe[i] == 0x9CB7 || kAllScProbe[i] == 0x908B || kAllScProbe[i] == 0x9062)
			continue;
		subset_cps[si++] = kAllScProbe[i];
	}
	ASSERT_EQUAL((int)si, 21);
	ByteBuf subset_ttf;
	build_synthetic_ttf(&subset_ttf, subset_cps, si, 180, 600);
	ASSERT_FALSE(font_memory_covers_sc(subset_ttf.data, subset_ttf.len, 0));

	// Wire host CJK fallback
	font_set_cjk_fallback_memory(host_cjk_ttf.data, host_cjk_ttf.len, 0);

	// Case A: Full SC game font under font_priority=true -> PRESERVED as primary, host CJK as per-glyph fallback.
	font_set_memory_face(FONT_GOTHIC, full_sc_ttf.data, full_sc_ttf.len, 0);
	font_set_cjk_font_priority(true);
	ASSERT_FALSE(font_is_using_cjk_primary(FONT_GOTHIC));
	FontSpec spec = { FONT_GOTHIC, FONT_WEIGHT_NORMAL, 24 };
	SDL_Color white = { 255, 255, 255, 255 };
	int w_primary = 0, w_fallback = 0;
	font_measure_text(spec, "\xE8\xBF\x99", -1, true, &w_primary, NULL); // 这 from primary (600em)
	font_measure_text(spec, "\xE7\xBD\x95", -1, true, &w_fallback, NULL); // 罕 falls back to host CJK (800em)
	ASSERT_TRUE(w_primary > 0);
	ASSERT_TRUE(w_fallback > w_primary);

	// Case B: JP-only MTLc3m.ttf under font_priority=true -> SWITCHES to host CJK fallback!
	font_set_name_and_index(FONT_GOTHIC, TEST_FONT_DIR "/MTLc3m.ttf", 0);
	font_set_cjk_font_priority(true);
	ASSERT_TRUE(font_is_using_cjk_primary(FONT_GOTHIC));

	// Render the full anomaly string '【Retrom实测】鲷鱼烧·邋遢·骤' and assert crisp non-zero ink!
	const char *anomaly = "\xE3\x80\x90Retrom\xE5\xAE\x9E\xE6\xB5\x8B\xE3\x80\x91\xE9\xB2\xB7\xE9\xB1\xBC\xE7\x83\xA7\xC2\xB7\xE9\x82\x8B\xE9\x81\xA2\xC2\xB7\xE9\xAA\xA4";
	SDL_Surface *sf = font_render_text(spec, anomaly, white, true);
	ASSERT_TRUE(sf != NULL);
	ASSERT_TRUE(sf->w > 100);
	ASSERT_TRUE(surface_ink_pixels(sf) > 200);
	SDL_DestroySurface(sf);

	// Under font_priority=false, JP-only font stays primary (while missing glyphs still fall back).
	font_set_cjk_font_priority(false);
	ASSERT_FALSE(font_is_using_cjk_primary(FONT_GOTHIC));

	// Case C: Subset font missing 鲷/邋/遢 under font_priority=true -> SWITCHES to host CJK fallback!
	font_set_memory_face(FONT_GOTHIC, subset_ttf.data, subset_ttf.len, 0);
	font_set_cjk_font_priority(true);
	ASSERT_TRUE(font_is_using_cjk_primary(FONT_GOTHIC));

	// Case D: Variable font wght=400.0 pinning verification!
	ByteBuf var_ttf;
	build_synthetic_variable_wght_ttf(&var_ttf);
	font_set_cjk_font_priority(false);
	font_set_cjk_fallback(NULL, 0);
	font_set_memory_face(FONT_GOTHIC, var_ttf.data, var_ttf.len, 0);

	FontSpec var_spec = { FONT_GOTHIC, FONT_WEIGHT_NORMAL, 40 };
	SDL_Surface *loaded_a = font_render_text(var_spec, "A", white, true);
	ASSERT_TRUE(loaded_a != NULL);
	size_t ink_loaded = surface_ink_pixels(loaded_a);
	SDL_DestroySurface(loaded_a);

	// Compare directly against raw FreeType at default wght=100 vs explicit wght=400.
	FT_Library ft_lib = NULL;
	FT_Face ft_face = NULL;
	ASSERT_EQUAL(FT_Init_FreeType(&ft_lib), 0);
	ASSERT_EQUAL(FT_New_Memory_Face(ft_lib, var_ttf.data, (FT_Long)var_ttf.len, 0, &ft_face), 0);
	ASSERT_EQUAL(FT_Set_Char_Size(ft_face, 0, 40 * 64, 0, 0), 0);
	ASSERT_EQUAL(FT_Load_Char(ft_face, 'A', FT_LOAD_RENDER), 0);
	unsigned int w_thin = ft_face->glyph->bitmap.width;
	size_t ink_thin = 0;
	for (unsigned int y = 0; y < ft_face->glyph->bitmap.rows; y++) {
		for (unsigned int x = 0; x < ft_face->glyph->bitmap.width; x++) {
			if (ft_face->glyph->bitmap.buffer[y * ft_face->glyph->bitmap.pitch + x] > 0)
				ink_thin++;
		}
	}

	FT_Fixed wght400 = (FT_Fixed)(400 << 16);
	ASSERT_EQUAL(FT_Set_Var_Design_Coordinates(ft_face, 1, &wght400), 0);
	ASSERT_EQUAL(FT_Load_Char(ft_face, 'A', FT_LOAD_RENDER), 0);
	unsigned int w_reg = ft_face->glyph->bitmap.width;
	size_t ink_reg = 0;
	for (unsigned int y = 0; y < ft_face->glyph->bitmap.rows; y++) {
		for (unsigned int x = 0; x < ft_face->glyph->bitmap.width; x++) {
			if (ft_face->glyph->bitmap.buffer[y * ft_face->glyph->bitmap.pitch + x] > 0)
				ink_reg++;
		}
	}
	FT_Done_Face(ft_face);
	FT_Done_FreeType(ft_lib);

	ASSERT_TRUE(w_reg > w_thin);
	ASSERT_TRUE(ink_loaded > ink_thin);
	ASSERT_EQUAL((int)ink_loaded, (int)ink_reg);

	// Restore default test fonts so subsequent tests (if any) stay clean.
	font_set_cjk_font_priority(false);
	font_set_cjk_fallback(NULL, 0);
	font_set_name_and_index(FONT_GOTHIC, TEST_FONT_DIR "/MTLc3m.ttf", 0);
	font_set_name_and_index(FONT_MINCHO, TEST_FONT_DIR "/mincho.ttf", 0);

	bb_free(&var_ttf);
	bb_free(&subset_ttf);
	bb_free(&host_cjk_ttf);
	bb_free(&full_sc_ttf);
}

void retrom_text_hook_test(void) {
	test_rtxtthk1_parse_and_validation();
	test_utf8_interception_and_normalization();
	test_sc_coverage_probe_and_font_priority();
}
