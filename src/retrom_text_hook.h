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

#ifndef XSYSTEM35_RETROM_TEXT_HOOK_H
#define XSYSTEM35_RETROM_TEXT_HOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RETROM_TEXT_HOOK_MAGIC "RTXTTHK1"
#define RETROM_TEXT_HOOK_VERSION 1u
#define RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY (1u << 0)

/* Load and strictly validate an RTXTTHK1 binary dictionary table. */
bool retrom_text_hook_load(const uint8_t *data, size_t size);
bool retrom_text_hook_load_file(const char *path);
void retrom_text_hook_clear(void);

bool retrom_text_hook_is_active(void);
bool retrom_text_hook_font_priority(void);
bool retrom_text_hook_has_mappings(void);

size_t retrom_text_hook_speaker_count(void);
size_t retrom_text_hook_by_id_count(void);
size_t retrom_text_hook_by_text_count(void);

/* Lookup helpers. Non-NULL return values are heap-allocated (caller frees). */
char *retrom_text_hook_resolve_by_id(const char *id_utf8);
char *retrom_text_hook_resolve_speaker(const char *speaker_utf8);
char *retrom_text_hook_translate_utf8(const char *utf8);
bool retrom_text_hook_is_translated_output(const char *utf8);

/* Translates a SACT message buffer (encoding-native bytes with \n<sizeByte>
 * line breaks and optional |RB|base|ruby| spans) into a UTF-8 buffer that
 * preserves \n<sizeByte> tokens. Always returns a newly allocated UTF-8 string
 * (caller frees) when raw_buf is non-NULL. */
char *retrom_text_hook_translate_sact_buf(const char *raw_buf, int encoding, bool *out_translated);

#ifdef __cplusplus
}
#endif

#endif /* XSYSTEM35_RETROM_TEXT_HOOK_H */
