#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Return-path hint carried inside a tracker beacon's text.
//
// A direct message is ACKed along the receiver's stored path back to the sender
// (BaseChatMesh::sendAckTo). For a roaming tracker that stored path is stale, so a
// beacon can arrive and its ACK still get lost. The tracker therefore writes the
// reverse of the route it chose into the message, and the home companion uses it as
// its path back -- for this ACK and for whatever it sends next.
//
// Text form: "<hash size>:<hex of hashes>", first hop from the receiver first,
// e.g. "1:c7a3f2" = three 1-byte hops c7, a3, f2.
//   JSON beacon:  ...,"rp":"1:c7a3f2"}
//   TRK1 beacon:  11th CSV field, "TRK1,...,<q>,1:c7a3f2"

#define TRACKER_HINT_MAX_TEXT   (2 + 2 * 64)   // size digit, colon, hex of a full path

// Write the reverse of `path` (as sent by us) as a hint. Returns false if it does not fit.
inline bool trackerHintEncode(const uint8_t* path, uint8_t path_len, char* out, size_t out_size) {
  uint8_t n = path_len & 63, sz = (path_len >> 6) + 1;
  if (out_size < (size_t)(2 + n * sz * 2 + 1)) return false;
  static const char hex[] = "0123456789abcdef";
  char* p = out;
  *p++ = (char)('0' + sz);
  *p++ = ':';
  for (int i = n - 1; i >= 0; i--) {
    for (uint8_t b = 0; b < sz; b++) {
      uint8_t v = path[i * sz + b];
      *p++ = hex[v >> 4];
      *p++ = hex[v & 15];
    }
  }
  *p = 0;
  return true;
}

static inline int trackerHexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Parse a hint that runs from `s` up to `end` (exclusive). Returns the encoded path length,
// or 0xFF when malformed. Zero hops is valid (the sender heard us directly).
inline uint8_t trackerHintParse(const char* s, const char* end, uint8_t* out_path, uint8_t max_bytes) {
  if (end - s < 2 || s[1] != ':') return 0xFF;
  int sz = s[0] - '0';
  if (sz < 1 || sz > 3) return 0xFF;
  const char* h = s + 2;
  int hex_len = (int)(end - h);
  if (hex_len % (2 * sz) != 0) return 0xFF;
  int bytes = hex_len / 2, n = bytes / sz;
  if (bytes > max_bytes || n > 63) return 0xFF;
  for (int i = 0; i < bytes; i++) {
    int hi = trackerHexNibble(h[2 * i]), lo = trackerHexNibble(h[2 * i + 1]);
    if (hi < 0 || lo < 0) return 0xFF;
    out_path[i] = (uint8_t)((hi << 4) | lo);
  }
  return (uint8_t)(((sz - 1) << 6) | n);
}

// Find the hint in a tracker beacon text (JSON "rp" field or TRK1 11th field).
// Returns the encoded path length, or 0xFF when the text is no tracker beacon or carries no hint.
inline uint8_t trackerHintFind(const char* text, uint8_t* out_path, uint8_t max_bytes) {
  if (strncmp(text, "TRK1,", 5) == 0) {
    const char* p = text;
    for (int commas = 0; commas < 10; commas++) {
      p = strchr(p, ',');
      if (!p) return 0xFF;
      p++;
    }
    const char* end = strchr(p, ',');
    return trackerHintParse(p, end ? end : p + strlen(p), out_path, max_bytes);
  }
  if (strncmp(text, "{\"type\":\"tracker\"", 17) == 0) {
    const char* p = strstr(text, "\"rp\":\"");
    if (!p) return 0xFF;
    p += 6;
    const char* end = strchr(p, '"');
    if (!end) return 0xFF;
    return trackerHintParse(p, end, out_path, max_bytes);
  }
  return 0xFF;
}
