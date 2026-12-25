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

#include "retrom_text_hook.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

extern "C" {
#include "utfsjis.h"
}

namespace {

constexpr size_t kMaxPayloadBytes = 64u * 1024u * 1024u;
constexpr uint32_t kMaxSectionEntries = 2000000u;
constexpr uint32_t kMaxStringBytes = 1048576u;
constexpr size_t kMaxRecordedOutputs = 65536u;

constexpr const char kFullwidthSpace[] = "\xE3\x80\x80"; // U+3000
constexpr size_t kFullwidthSpaceLen = 3u;
constexpr const char kLeftLenticular[] = "\xE3\x80\x90";  // 【
constexpr const char kRightLenticular[] = "\xE3\x80\x91"; // 】
constexpr size_t kLenticularLen = 3u;
constexpr const char kLeftCorner[] = "\xE3\x80\x8C";       // 「
constexpr const char kLeftDoubleCorner[] = "\xE3\x80\x8E"; // 『
constexpr size_t kCornerLen = 3u;

inline uint32_t read_u32_le(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8u) |
         (static_cast<uint32_t>(p[2]) << 16u) |
         (static_cast<uint32_t>(p[3]) << 24u);
}

bool is_valid_utf8(const uint8_t *data, size_t len) {
  size_t i = 0;
  while (i < len) {
    uint8_t c = data[i];
    if (c <= 0x7Fu) {
      i += 1;
    } else if (c >= 0xC2u && c <= 0xDFu) {
      if (i + 1 >= len || (data[i + 1] & 0xC0u) != 0x80u) return false;
      i += 2;
    } else if (c == 0xE0u) {
      if (i + 2 >= len || data[i + 1] < 0xA0u || data[i + 1] > 0xBFu ||
          (data[i + 2] & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if ((c >= 0xE1u && c <= 0xECu) || (c >= 0xEEu && c <= 0xEFu)) {
      if (i + 2 >= len || (data[i + 1] & 0xC0u) != 0x80u ||
          (data[i + 2] & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if (c == 0xEDu) {
      if (i + 2 >= len || data[i + 1] < 0x80u || data[i + 1] > 0x9Fu ||
          (data[i + 2] & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if (c == 0xF0u) {
      if (i + 3 >= len || data[i + 1] < 0x90u || data[i + 1] > 0xBFu ||
          (data[i + 2] & 0xC0u) != 0x80u || (data[i + 3] & 0xC0u) != 0x80u) return false;
      i += 4;
    } else if (c >= 0xF1u && c <= 0xF3u) {
      if (i + 3 >= len || (data[i + 1] & 0xC0u) != 0x80u ||
          (data[i + 2] & 0xC0u) != 0x80u || (data[i + 3] & 0xC0u) != 0x80u) return false;
      i += 4;
    } else if (c == 0xF4u) {
      if (i + 3 >= len || data[i + 1] < 0x80u || data[i + 1] > 0x8Fu ||
          (data[i + 2] & 0xC0u) != 0x80u || (data[i + 3] & 0xC0u) != 0x80u) return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

bool read_section(const uint8_t *data, size_t size, size_t &pos,
                  std::unordered_map<std::string, std::string> &out) {
  if (pos + 4u > size) return false;
  uint32_t count = read_u32_le(data + pos);
  pos += 4u;
  if (count > kMaxSectionEntries) return false;
  out.clear();
  out.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    if (pos + 4u > size) return false;
    uint32_t key_len = read_u32_le(data + pos);
    pos += 4u;
    if (key_len > kMaxStringBytes || pos + key_len + 4u > size) return false;
    if (!is_valid_utf8(data + pos, key_len)) return false;
    std::string key(reinterpret_cast<const char *>(data + pos), key_len);
    pos += key_len;

    uint32_t val_len = read_u32_le(data + pos);
    pos += 4u;
    if (val_len > kMaxStringBytes || pos + val_len > size) return false;
    if (!is_valid_utf8(data + pos, val_len)) return false;
    std::string val(reinterpret_cast<const char *>(data + pos), val_len);
    pos += val_len;

    out[std::move(key)] = std::move(val);
  }
  return true;
}

inline bool is_ascii_ws(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool starts_with(const std::string &s, const char *prefix, size_t len) {
  return s.size() >= len && s.compare(0, len, prefix, len) == 0;
}

inline bool ends_with(const std::string &s, const char *suffix, size_t len) {
  return s.size() >= len && s.compare(s.size() - len, len, suffix, len) == 0;
}

void split_whitespace(const std::string &s, std::string &prefix,
                      std::string &core, std::string &suffix) {
  size_t start = 0;
  while (start < s.size()) {
    if (is_ascii_ws(s[start])) {
      ++start;
    } else if (s.size() - start >= kFullwidthSpaceLen &&
               s.compare(start, kFullwidthSpaceLen, kFullwidthSpace, kFullwidthSpaceLen) == 0) {
      start += kFullwidthSpaceLen;
    } else {
      break;
    }
  }
  size_t end = s.size();
  while (end > start) {
    if (is_ascii_ws(s[end - 1])) {
      --end;
    } else if (end - start >= kFullwidthSpaceLen &&
               s.compare(end - kFullwidthSpaceLen, kFullwidthSpaceLen, kFullwidthSpace, kFullwidthSpaceLen) == 0) {
      end -= kFullwidthSpaceLen;
    } else {
      break;
    }
  }
  prefix.assign(s, 0, start);
  core.assign(s, start, end - start);
  suffix.assign(s, end, s.size() - end);
}

std::string normalize_newlines(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\r') {
      if (i + 1 < s.size() && s[i + 1] == '\n') {
        ++i;
      }
      out.push_back('\n');
    } else {
      out.push_back(s[i]);
    }
  }
  return out;
}

bool unwrap_lenticular(const std::string &s, std::string &inner) {
  if (s.size() <= kLenticularLen * 2u) return false;
  if (!starts_with(s, kLeftLenticular, kLenticularLen) ||
      !ends_with(s, kRightLenticular, kLenticularLen)) {
    return false;
  }
  std::string cand = s.substr(kLenticularLen, s.size() - kLenticularLen * 2u);
  if (cand.empty() || cand.find(kRightLenticular) != std::string::npos) {
    return false;
  }
  inner = std::move(cand);
  return true;
}

std::string wrap_lenticular_if_needed(const std::string &s) {
  std::string inner;
  if (unwrap_lenticular(s, inner)) return s;
  std::string out;
  out.reserve(kLenticularLen * 2u + s.size());
  out.append(kLeftLenticular, kLenticularLen);
  out.append(s);
  out.append(kRightLenticular, kLenticularLen);
  return out;
}

std::string strip_sact_ruby(const std::string &s) {
  if (s.find("|RB|") == std::string::npos) return s;
  std::string out;
  out.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    if (s.compare(i, 4u, "|RB|") == 0) {
      size_t base_start = i + 4u;
      size_t sep = s.find('|', base_start);
      if (sep != std::string::npos) {
        size_t end = s.find('|', sep + 1u);
        if (end != std::string::npos) {
          out.append(s, base_start, sep - base_start);
          i = end + 1u;
          continue;
        }
      }
    }
    out.push_back(s[i++]);
  }
  return out;
}

char *dup_cstr(const std::string &s) {
  char *out = static_cast<char *>(std::malloc(s.size() + 1u));
  if (!out) return nullptr;
  std::memcpy(out, s.data(), s.size());
  out[s.size()] = '\0';
  return out;
}

class TextHookState {
public:
  bool active = false;
  bool font_priority = false;
  std::unordered_map<std::string, std::string> speakers;
  std::unordered_map<std::string, std::string> by_id;
  std::unordered_map<std::string, std::string> by_text;
  std::unordered_set<std::string> translated_outputs;
  size_t dynamic_recorded = 0;

  void clear() {
    active = false;
    font_priority = false;
    speakers.clear();
    by_id.clear();
    by_text.clear();
    translated_outputs.clear();
    dynamic_recorded = 0;
  }

  void record_static_output(const std::string &val) {
    if (val.empty()) return;
    translated_outputs.insert(val);
    std::string pre, core, suf;
    split_whitespace(val, pre, core, suf);
    if (!core.empty() && core != val) {
      translated_outputs.insert(core);
    }
  }

  void record_dynamic_output(const std::string &val) {
    if (val.empty() || dynamic_recorded >= kMaxRecordedOutputs) return;
    if (translated_outputs.insert(val).second) {
      ++dynamic_recorded;
    }
  }

  bool is_translated_output(const std::string &s) const {
    if (!active || s.empty()) return false;
    if (translated_outputs.find(s) != translated_outputs.end()) return true;
    std::string pre, core, suf;
    split_whitespace(s, pre, core, suf);
    return !core.empty() && translated_outputs.find(core) != translated_outputs.end();
  }

  bool load(const uint8_t *data, size_t size) {
    clear();
    if (!data || size < 28u || size > kMaxPayloadBytes) return false;
    if (std::memcmp(data, RETROM_TEXT_HOOK_MAGIC, 8u) != 0) return false;
    uint32_t version = read_u32_le(data + 8u);
    if (version != RETROM_TEXT_HOOK_VERSION) return false;
    uint32_t flags = read_u32_le(data + 12u);

    std::unordered_map<std::string, std::string> parsed_speakers;
    std::unordered_map<std::string, std::string> parsed_by_id;
    std::unordered_map<std::string, std::string> parsed_by_text;
    size_t pos = 16u;
    if (!read_section(data, size, pos, parsed_speakers)) return false;
    if (!read_section(data, size, pos, parsed_by_id)) return false;
    if (!read_section(data, size, pos, parsed_by_text)) return false;
    if (pos != size) return false;

    speakers = std::move(parsed_speakers);
    by_id = std::move(parsed_by_id);
    by_text = std::move(parsed_by_text);
    font_priority = (flags & RETROM_TEXT_HOOK_FLAG_FONT_PRIORITY) != 0u;
    active = true;

    for (const auto &kv : speakers) {
      if (!kv.second.empty() && kv.second != kv.first) {
        record_static_output(kv.second);
        record_static_output(wrap_lenticular_if_needed(kv.second));
      }
    }
    for (const auto &kv : by_id) {
      if (!kv.second.empty() && kv.second != kv.first) {
        record_static_output(kv.second);
      }
    }
    for (const auto &kv : by_text) {
      if (!kv.second.empty() && kv.second != kv.first) {
        record_static_output(kv.second);
      }
    }
    return true;
  }

  bool find_exact_text(const std::string &key, std::string &out) const {
    if (key.empty() || by_text.empty()) return false;
    auto it = by_text.find(key);
    if (it != by_text.end() && !it->second.empty()) {
      out = it->second;
      return true;
    }
    return false;
  }

  bool resolve_speaker_core(const std::string &core, std::string &out) const {
    if (core.empty()) return false;
    std::string inner;
    if (unwrap_lenticular(core, inner)) {
      if (find_exact_text(core, out)) return true;
      auto it = speakers.find(inner);
      if (it != speakers.end() && !it->second.empty()) {
        out = wrap_lenticular_if_needed(it->second);
        return true;
      }
      auto it_full = speakers.find(core);
      if (it_full != speakers.end() && !it_full->second.empty()) {
        out = wrap_lenticular_if_needed(it_full->second);
        return true;
      }
      return false;
    }
    auto it = speakers.find(core);
    if (it != speakers.end() && !it->second.empty()) {
      out = it->second;
      return true;
    }
    return false;
  }

  bool resolve_speaker(const std::string &input, std::string &out) const {
    if (!active || input.empty()) return false;
    std::string pre, core, suf;
    split_whitespace(input, pre, core, suf);
    std::string mapped;
    if (!resolve_speaker_core(core, mapped)) return false;
    out = pre + mapped + suf;
    return true;
  }

  bool resolve_by_id(const std::string &id, std::string &out) const {
    if (!active || id.empty() || by_id.empty()) return false;
    auto it = by_id.find(id);
    if (it != by_id.end() && !it->second.empty()) {
      out = it->second;
      return true;
    }
    return false;
  }

  bool translate_single_or_split(const std::string &input, std::string &out, bool allow_multiline) {
    if (!active || input.empty() || is_translated_output(input)) return false;

    if (find_exact_text(input, out) && out != input) {
      record_dynamic_output(out);
      return true;
    }

    std::string norm = normalize_newlines(input);
    if (norm != input && find_exact_text(norm, out) && out != input) {
      record_dynamic_output(out);
      return true;
    }

    std::string pre, core, suf;
    split_whitespace(input, pre, core, suf);
    if (core.empty() || is_translated_output(core)) return false;

    std::string mapped;
    if (find_exact_text(core, mapped) && mapped != core) {
      out = pre + mapped + suf;
      record_dynamic_output(out);
      return true;
    }

    std::string norm_core = normalize_newlines(core);
    if (norm_core != core && find_exact_text(norm_core, mapped) && mapped != norm_core) {
      out = pre + mapped + suf;
      record_dynamic_output(out);
      return true;
    }

    if (resolve_speaker_core(core, mapped) && mapped != core) {
      out = pre + mapped + suf;
      record_dynamic_output(out);
      return true;
    }

    // Try leading 【Speaker】 + body split.
    if (starts_with(core, kLeftLenticular, kLenticularLen)) {
      size_t close_pos = core.find(kRightLenticular, kLenticularLen);
      if (close_pos != std::string::npos && close_pos + kLenticularLen < core.size()) {
        std::string tag = core.substr(0, close_pos + kLenticularLen);
        std::string rest = core.substr(close_pos + kLenticularLen);
        std::string tag_out = tag;
        std::string rest_out = rest;
        bool tag_changed = resolve_speaker_core(tag, tag_out) && tag_out != tag;
        bool rest_changed = translate_single_or_split(rest, rest_out, allow_multiline) && rest_out != rest;
        if (tag_changed || rest_changed) {
          out = pre + tag_out + rest_out + suf;
          record_dynamic_output(out);
          return true;
        }
      }
    }

    // Try Speaker + optional spaces + 「Body」 or 『Body』 split.
    size_t quote_pos = core.find(kLeftCorner);
    size_t dquote_pos = core.find(kLeftDoubleCorner);
    if (dquote_pos != std::string::npos && (quote_pos == std::string::npos || dquote_pos < quote_pos)) {
      quote_pos = dquote_pos;
    }
    if (quote_pos != std::string::npos && quote_pos > 0) {
      std::string spk_part = core.substr(0, quote_pos);
      std::string body_part = core.substr(quote_pos);
      if (spk_part.find('\n') == std::string::npos) {
        std::string spk_pre, spk_core, spk_suf;
        split_whitespace(spk_part, spk_pre, spk_core, spk_suf);
        if (!spk_core.empty()) {
          std::string spk_mapped = spk_core;
          bool spk_changed = resolve_speaker_core(spk_core, spk_mapped) && spk_mapped != spk_core;
          std::string body_mapped = body_part;
          bool body_changed = translate_single_or_split(body_part, body_mapped, allow_multiline) && body_mapped != body_part;
          if (spk_changed || body_changed) {
            out = pre + spk_pre + spk_mapped + spk_suf + body_mapped + suf;
            record_dynamic_output(out);
            return true;
          }
        }
      }
    }

    // Multi-line fallback: translate each line independently preserving '\n'.
    if (allow_multiline && norm_core.find('\n') != std::string::npos) {
      std::string rebuilt;
      bool any_changed = false;
      size_t line_start = 0;
      while (line_start <= norm_core.size()) {
        size_t nl = norm_core.find('\n', line_start);
        std::string line = (nl == std::string::npos)
            ? norm_core.substr(line_start)
            : norm_core.substr(line_start, nl - line_start);
        std::string line_out;
        if (translate_single_or_split(line, line_out, false)) {
          rebuilt.append(line_out);
          any_changed = true;
        } else {
          rebuilt.append(line);
        }
        if (nl == std::string::npos) break;
        rebuilt.push_back('\n');
        line_start = nl + 1u;
      }
      if (any_changed) {
        out = pre + rebuilt + suf;
        record_dynamic_output(out);
        return true;
      }
    }

    return false;
  }
};

TextHookState g_hook;

std::string decode_to_utf8_str(const std::string &raw, int encoding) {
  if (raw.empty()) return std::string();
  CharacterEncoding enc = static_cast<CharacterEncoding>(encoding);
  if (enc == UTF8) return raw;
  char *converted = codeconv(UTF8, enc, raw.c_str());
  if (!converted) return raw;
  std::string out(converted);
  std::free(converted);
  return out;
}

} // namespace

extern "C" {

bool retrom_text_hook_load(const uint8_t *data, size_t size) {
  return g_hook.load(data, size);
}

bool retrom_text_hook_load_file(const char *path) {
  if (!path || !*path) return false;
  FILE *fp = std::fopen(path, "rb");
  if (!fp) return false;
  if (std::fseek(fp, 0, SEEK_END) != 0) {
    std::fclose(fp);
    return false;
  }
  long sz = std::ftell(fp);
  if (sz <= 0 || static_cast<size_t>(sz) > kMaxPayloadBytes) {
    std::fclose(fp);
    return false;
  }
  std::fseek(fp, 0, SEEK_SET);
  std::vector<uint8_t> buf(static_cast<size_t>(sz));
  size_t got = std::fread(buf.data(), 1, buf.size(), fp);
  std::fclose(fp);
  if (got != buf.size()) return false;
  return g_hook.load(buf.data(), buf.size());
}

void retrom_text_hook_clear(void) {
  g_hook.clear();
}

bool retrom_text_hook_is_active(void) {
  return g_hook.active;
}

bool retrom_text_hook_font_priority(void) {
  return g_hook.active && g_hook.font_priority;
}

bool retrom_text_hook_has_mappings(void) {
  return g_hook.active &&
         (!g_hook.speakers.empty() || !g_hook.by_id.empty() || !g_hook.by_text.empty());
}

size_t retrom_text_hook_speaker_count(void) {
  return g_hook.speakers.size();
}

size_t retrom_text_hook_by_id_count(void) {
  return g_hook.by_id.size();
}

size_t retrom_text_hook_by_text_count(void) {
  return g_hook.by_text.size();
}

char *retrom_text_hook_resolve_by_id(const char *id_utf8) {
  if (!id_utf8 || !*id_utf8) return nullptr;
  std::string out;
  if (!g_hook.resolve_by_id(id_utf8, out)) return nullptr;
  return dup_cstr(out);
}

char *retrom_text_hook_resolve_speaker(const char *speaker_utf8) {
  if (!speaker_utf8 || !*speaker_utf8) return nullptr;
  std::string out;
  if (!g_hook.resolve_speaker(speaker_utf8, out)) return nullptr;
  return dup_cstr(out);
}

char *retrom_text_hook_translate_utf8(const char *utf8) {
  if (!utf8 || !*utf8 || !g_hook.active) return nullptr;
  std::string out;
  if (!g_hook.translate_single_or_split(utf8, out, true)) return nullptr;
  return dup_cstr(out);
}

bool retrom_text_hook_is_translated_output(const char *utf8) {
  if (!utf8 || !*utf8) return false;
  return g_hook.is_translated_output(utf8);
}

char *retrom_text_hook_translate_sact_buf(const char *raw_buf, int encoding, bool *out_translated) {
  if (out_translated) *out_translated = false;
  if (!raw_buf) return nullptr;

  struct LineSeg {
    std::string utf8;
    bool has_nl;
    uint8_t nl_size;
  };

  std::vector<LineSeg> lines;
  const char *p = raw_buf;
  std::string cur_raw;
  while (*p) {
    if (*p == '\n') {
      uint8_t sz = static_cast<uint8_t>(p[1]);
      lines.push_back(LineSeg{decode_to_utf8_str(cur_raw, encoding), true, sz});
      cur_raw.clear();
      p += (p[1] != '\0') ? 2 : 1;
    } else {
      cur_raw.push_back(*p++);
    }
  }
  if (!cur_raw.empty() || lines.empty()) {
    lines.push_back(LineSeg{decode_to_utf8_str(cur_raw, encoding), false, 0});
  }

  uint8_t default_nl_size = 16;
  for (const auto &seg : lines) {
    if (seg.has_nl && seg.nl_size > 0) {
      default_nl_size = seg.nl_size;
      break;
    }
  }

  bool any_translated = false;

  // Try whole-block match first when there are multiple lines.
  if (g_hook.active && lines.size() > 1u) {
    std::string joined;
    for (size_t i = 0; i < lines.size(); ++i) {
      if (i > 0) joined.push_back('\n');
      joined.append(lines[i].utf8);
    }
    std::string whole_out;
    bool matched = g_hook.translate_single_or_split(joined, whole_out, false);
    if (!matched && joined.find("|RB|") != std::string::npos) {
      std::string stripped = strip_sact_ruby(joined);
      if (stripped != joined) {
        matched = g_hook.translate_single_or_split(stripped, whole_out, false);
      }
    }
    if (matched) {
      any_translated = true;
      std::string rebuilt;
      size_t start = 0;
      size_t line_idx = 0;
      while (start <= whole_out.size()) {
        size_t nl = whole_out.find('\n', start);
        if (nl == std::string::npos) {
          rebuilt.append(whole_out, start, whole_out.size() - start);
          break;
        }
        rebuilt.append(whole_out, start, nl - start);
        rebuilt.push_back('\n');
        uint8_t sz = (line_idx < lines.size() && lines[line_idx].has_nl && lines[line_idx].nl_size > 0)
            ? lines[line_idx].nl_size
            : default_nl_size;
        rebuilt.push_back(static_cast<char>(sz));
        start = nl + 1u;
        ++line_idx;
      }
      if (!lines.empty() && lines.back().has_nl && lines.back().utf8.empty()) {
        rebuilt.push_back('\n');
        rebuilt.push_back(static_cast<char>(lines.back().nl_size ? lines.back().nl_size : default_nl_size));
      }
      if (out_translated) *out_translated = true;
      return dup_cstr(rebuilt);
    }
  }

  // Per-line lookup (with |RB|base|ruby| fallback stripping).
  std::string rebuilt;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto &seg = lines[i];
    std::string line_out = seg.utf8;
    if (g_hook.active && !seg.utf8.empty()) {
      std::string translated;
      bool matched = g_hook.translate_single_or_split(seg.utf8, translated, false);
      if (!matched && seg.utf8.find("|RB|") != std::string::npos) {
        std::string stripped = strip_sact_ruby(seg.utf8);
        if (stripped != seg.utf8) {
          matched = g_hook.translate_single_or_split(stripped, translated, false);
        }
      }
      if (matched) {
        line_out = std::move(translated);
        any_translated = true;
      }
    }
    // Expand any '\n' inside a translated line to '\n' + nl_size.
    uint8_t nl_sz = seg.nl_size ? seg.nl_size : default_nl_size;
    for (char ch : line_out) {
      if (ch == '\n') {
        rebuilt.push_back('\n');
        rebuilt.push_back(static_cast<char>(nl_sz));
      } else {
        rebuilt.push_back(ch);
      }
    }
    if (seg.has_nl) {
      rebuilt.push_back('\n');
      rebuilt.push_back(static_cast<char>(seg.nl_size));
    }
  }

  if (out_translated) *out_translated = any_translated;
  return dup_cstr(rebuilt);
}

} // extern "C"
