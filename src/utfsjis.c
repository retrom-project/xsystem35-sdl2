/*
 * utfsjis.c -- utf-8/sjis related function
 *
 * Copyright (C) 1997 Yutaka OIWA <oiwa@is.s.u-tokyo.ac.jp>
 *
 * written for Satoshi KURAMOCHI's "eplaymidi"
 *                                   <satoshi@ueda.info.waseda.ac.jp>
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
/* $Id: eucsjis.c,v 1.2 2000/09/20 10:33:16 chikama Exp $ */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "portab.h"
#include "utfsjis.h"
#include "s2utbl.h"
#include "g2utbl.h"

char* codeconv(CharacterEncoding tocode,
			   CharacterEncoding fromcode,
			   const char *str) {
	if (tocode == fromcode)
		return strdup(str);
	if (tocode == UTF8 && fromcode == SHIFT_JIS)
		return (char *)sjis2utf((const uint8_t *)str);
	if (tocode == SHIFT_JIS && fromcode == UTF8)
		return (char *)utf2sjis((const uint8_t *)str);
	if (tocode == UTF8 && fromcode == GBK)
		return (char *)gbk2utf((const uint8_t *)str);
	if (tocode == GBK && fromcode == UTF8)
		return (char *)utf2gbk((const uint8_t *)str);
	if (tocode == GBK && fromcode == SHIFT_JIS) {
		uint8_t *utf = sjis2utf((const uint8_t *)str);
		uint8_t *gbk = utf2gbk(utf);
		free(utf);
		return (char *)gbk;
	}
	if (tocode == SHIFT_JIS && fromcode == GBK) {
		uint8_t *utf = gbk2utf((const uint8_t *)str);
		uint8_t *sjis = utf2sjis(utf);
		free(utf);
		return (char *)sjis;
	}
	return NULL;
}

static uint8_t *append_utf8(uint8_t *dstp, int c) {
	if (c <= 0x7f) {
		*dstp++ = (uint8_t)c;
	} else if (c <= 0x7ff) {
		*dstp++ = (uint8_t)(0xc0 | (c >> 6));
		*dstp++ = (uint8_t)(0x80 | (c & 0x3f));
	} else {
		*dstp++ = (uint8_t)(0xe0 | (c >> 12));
		*dstp++ = (uint8_t)(0x80 | ((c >> 6) & 0x3f));
		*dstp++ = (uint8_t)(0x80 | (c & 0x3f));
	}
	return dstp;
}

uint8_t *sjis2utf(const uint8_t *src) {
	uint8_t* dst = malloc(strlen((const char *)src) * 3 + 1);
	uint8_t* dstp = dst;

	while (*src) {
		if (*src <= 0x7f) {
			*dstp++ = *src++;
			continue;
		}

		int c;
		if (*src >= 0xa0 && *src <= 0xdf) {
			c = 0xff60 + *src - 0xa0;
			src++;
		} else if (*(src + 1) >= 0x40) {
			c = s2u[*src - 0x80][*(src+1) - 0x40];
			src += 2;
		} else {
			c = '?';
			src++;
		}

		dstp = append_utf8(dstp, c);
	}
	*dstp = '\0';
	return dst;
}

uint8_t *gbk2utf(const uint8_t *src) {
	uint8_t *dst = malloc(strlen((const char *)src) * 3 + 1);
	uint8_t *dstp = dst;

	while (*src) {
		uint8_t b1 = *src;
		if (b1 <= 0x7f) {
			*dstp++ = *src++;
			continue;
		}
		if (b1 == 0x80) {
			dstp = append_utf8(dstp, 0x20ac);
			src++;
			continue;
		}
		if (b1 >= 0x81 && b1 <= 0xfe && src[1] >= 0x40 && src[1] <= 0xfe && src[1] != 0x7f) {
			int c = g2u[b1 - 0x81][src[1] - 0x40];
			src += 2;
			dstp = append_utf8(dstp, c ? c : 0xfffd);
			continue;
		}
		dstp = append_utf8(dstp, 0xfffd);
		src++;
	}
	*dstp = '\0';
	return dst;
}

static int unicode_to_gbk(int u) {
	if (u == 0x20ac)
		return 0x80;
	// Prefer GB2312 area (0xA1..0xF7, 0xA1..0xFE) first.
	for (int b1 = 0xa1; b1 <= 0xf7; b1++) {
		for (int b2 = 0xa1; b2 <= 0xfe; b2++) {
			if (g2u[b1 - 0x81][b2 - 0x40] == u)
				return (b1 << 8) | b2;
		}
	}
	for (int b1 = 0x81; b1 <= 0xfe; b1++) {
		for (int b2 = 0x40; b2 <= 0xfe; b2++) {
			if (b2 == 0x7f)
				continue;
			if (g2u[b1 - 0x81][b2 - 0x40] == u)
				return (b1 << 8) | b2;
		}
	}
	return 0;
}

uint8_t *utf2gbk(const uint8_t *src) {
	uint8_t *dst = malloc(strlen((const char *)src) + 1);
	uint8_t *dstp = dst;

	while (*src) {
		if (*src <= 0x7f) {
			*dstp++ = *src++;
			continue;
		}

		int u;
		if (*src <= 0xdf && src[1]) {
			u = ((src[0] & 0x1f) << 6) | (src[1] & 0x3f);
			src += 2;
		} else if (*src <= 0xef && src[1] && src[2]) {
			u = ((src[0] & 0x0f) << 12) | ((src[1] & 0x3f) << 6) | (src[2] & 0x3f);
			src += 3;
		} else {
			*dstp++ = '?';
			do src++; while ((*src & 0xc0) == 0x80);
			continue;
		}

		int c = unicode_to_gbk(u);
		if (c > 0xff) {
			*dstp++ = (uint8_t)(c >> 8);
			*dstp++ = (uint8_t)(c & 0xff);
		} else if (c > 0) {
			*dstp++ = (uint8_t)c;
		} else {
			*dstp++ = '?';
		}
	}
	*dstp = '\0';
	return dst;
}

static int unicode_to_sjis(int u) {
	// U+30FB (KATAKANA MIDDLE DOT) is used as replacement character in
	// s2utbl.h, so needs special treatment.
	if (u == 0x30fb)
		return 0x8145;

	for (int b1 = 0x80; b1 <= 0xff; b1++) {
		if (b1 >= 0xa0 && b1 <= 0xdf)
			continue;
		for (int b2 = 0x40; b2 <= 0xff; b2++) {
			if (u == s2u[b1 - 0x80][b2 - 0x40])
				return b1 << 8 | b2;
		}
	}
	return 0;
}

uint8_t *utf2sjis(const uint8_t *src) {
	uint8_t* dst = malloc(strlen(src) + 1);
	uint8_t* dstp = dst;

	while (*src) {
		if (*src <= 0x7f) {
			*dstp++ = *src++;
			continue;
		}

		int u;
		if (*src <= 0xdf) {
			u = (src[0] & 0x1f) << 6 | (src[1] & 0x3f);
			src += 2;
		} else if (*src <= 0xef) {
			u = (src[0] & 0xf) << 12 | (src[1] & 0x3f) << 6 | (src[2] & 0x3f);
			src += 3;
		} else {
			*dstp++ = '?';
			do src++; while ((*src & 0xc0) == 0x80);
			continue;
		}

		if (u > 0xff60 && u <= 0xff9f) {
			*dstp++ = u - 0xff60 + 0xa0;
		} else {
			int c = unicode_to_sjis(u);
			if (c) {
				*dstp++ = c >> 8;
				*dstp++ = c & 0xff;
			} else {
				*dstp++ = '?';
			}
		}
	}
	*dstp = '\0';
	return dst;
}

bool encoding_has_hankaku(const uint8_t *src, CharacterEncoding enc) {
	while (*src) {
		if (enc == UTF8) {
			if (*src <= 0x7f)
				return true;
			do src++; while (UTF8_TRAIL_BYTE(*src));
		} else if (is_mb_lead_byte(*src, enc) && *(src + 1)) {
			src += 2;
		} else {
			return true;
		}
	}
	return false;
}

bool encoding_has_zenkaku(const uint8_t *src, CharacterEncoding enc) {
	while (*src) {
		if (enc == UTF8) {
			if (*src >= 0x80)
				return true;
			src++;
		} else if (is_mb_lead_byte(*src, enc) && *(src + 1)) {
			return true;
		} else {
			src++;
		}
	}
	return false;
}

/* src 内に半角カナもしくはASCII文字があるかどうか */
bool sjis_has_hankaku(const uint8_t *src) {
	return encoding_has_hankaku(src, SHIFT_JIS);
}

/* src 内に 全角文字があるかどうか */
bool sjis_has_zenkaku(const uint8_t *src) {
	return encoding_has_zenkaku(src, SHIFT_JIS);
}

void encoding_score_sample(const uint8_t *data, size_t len, long *sjis_score, long *gbk_score) {
	long s_score = 0;
	long g_score = 0;

	size_t i = 0;
	while (i < len) {
		uint8_t b1 = data[i];
		if (b1 < 0x80) {
			i++;
			continue;
		}
		if (b1 >= 0xa1 && b1 <= 0xdf) {
			s_score += 1;
			i++;
			continue;
		}
		if ((b1 >= 0x81 && b1 <= 0x9f) || (b1 >= 0xe0 && b1 <= 0xef)) {
			if (i + 1 < len) {
				uint8_t b2 = data[i + 1];
				if (b2 >= 0x40 && b2 <= 0xfc && b2 != 0x7f) {
					uint16_t u = s2u[b1 - 0x80][b2 - 0x40];
					bool valid = u != 0 && !(u == 0x30fb && !(b1 == 0x81 && b2 == 0x45));
					if (valid) {
						if (u >= 0x3040 && u <= 0x30ff)
							s_score += 5;
						else if (b1 <= 0x9f)
							s_score += 3;
						else
							s_score += 1;
					} else {
						s_score -= 6;
					}
					i += 2;
					continue;
				}
			}
			s_score -= 6;
			i++;
			continue;
		}
		s_score -= 6;
		i++;
	}

	i = 0;
	while (i < len) {
		uint8_t b1 = data[i];
		if (b1 < 0x80) {
			i++;
			continue;
		}
		if (b1 >= 0x81 && b1 <= 0xfe && i + 1 < len) {
			uint8_t b2 = data[i + 1];
			if (b2 >= 0x40 && b2 <= 0xfe && b2 != 0x7f) {
				uint16_t u = g2u[b1 - 0x81][b2 - 0x40];
				if (u != 0) {
					if (b1 >= 0xa1 && b1 <= 0xf7 && b2 >= 0xa1 && b2 <= 0xfe) {
						if ((b1 >= 0xa1 && b1 <= 0xa3) || (b1 >= 0xb0 && b1 <= 0xf7))
							g_score += 3;
						else
							g_score += 1;
						if (b2 >= 0xe0 || b1 >= 0xeb)
							g_score += 2;
					} else {
						g_score -= 1;
					}
				} else {
					g_score -= 6;
				}
				i += 2;
				continue;
			}
		}
		g_score -= 8;
		i++;
	}

	if (sjis_score)
		*sjis_score += s_score;
	if (gbk_score)
		*gbk_score += g_score;
}

int utf8_next_codepoint(const char **msg) {
	int code;
	const unsigned char *s = (const unsigned char *)*msg;

	if (*s <= 0x7f) {
		code = *s++;
	} else if (*s <= 0xbf) {
		// Invalid UTF-8 sequence
		code = '?';
		s++;
	} else if (*s <= 0xdf) {
		code = (s[0] & 0x1f) << 6 | (s[1] & 0x3f);
		s += 2;
	} else if (*s <= 0xef) {
		code = (s[0] & 0xf) << 12 | (s[1] & 0x3f) << 6 | (s[2] & 0x3f);
		s += 3;
	} else if (*s <= 0xf7) {
		code = (s[0] & 0x7) << 18 | (s[1] & 0x3f) << 12 | (s[2] & 0x3f) << 6 | (s[3] & 0x3f);
		s += 4;
	} else {
		code = 0xfffd;  // REPLACEMENT CHARACTER
		s++;
		while (0x80 <= *s && *s <= 0xbf)
			s++;
	}
	*msg = (const char *)s;
	return code;
}

char *advance_char(const char *s, CharacterEncoding e) {
	switch (e) {
	case SHIFT_JIS:
		return (char *)s + ((CHECKSJIS1BYTE(*s) && *(s + 1)) ? 2 : 1);
	case GBK:
		return (char *)s + ((CHECKGBK1BYTE(*s) && *(s + 1)) ? 2 : 1);
	case UTF8:
		while (UTF8_TRAIL_BYTE(*++s))
			;
		return (char *)s;
	}
	return NULL;
}
