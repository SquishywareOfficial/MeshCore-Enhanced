#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <Packet.h>
#include <Utils.h>

namespace trace_monitor {
enum Event : uint8_t { Heard = 1, Selected = 2, ForwardQueued = 4, TxComplete = 8, TxFailed = 16 };

struct Trace {
  uint32_t tag;
  uint8_t hash[8];
  uint8_t width, position, hops;
};

inline bool decode(const mesh::Packet& packet, Trace& trace) {
  if (!packet.isRouteDirect() || packet.getPayloadType() != PAYLOAD_TYPE_TRACE ||
      packet.payload_len <= 9 || packet.payload_len > MAX_PACKET_PAYLOAD) return false;
  unsigned mode = packet.payload[8] & 3;
  unsigned width = 1u << mode, bytes = packet.payload_len - 9;
  if (bytes % width || bytes / width >= MAX_PATH_SIZE || packet.path_len > bytes / width) return false;
  trace.tag = uint32_t(packet.payload[0]) | uint32_t(packet.payload[1]) << 8 |
      uint32_t(packet.payload[2]) << 16 | uint32_t(packet.payload[3]) << 24;
  mesh::Utils::sha256(trace.hash, sizeof(trace.hash), packet.payload, packet.payload_len);
  trace.width = width;
  trace.position = packet.path_len;
  trace.hops = bytes / width;
  return true;
}

template<size_t Capacity>
class Monitor {
  struct Entry {
    Trace trace;
    uint32_t sequence, tick;
    int16_t rssi;
    int8_t snr;
    uint8_t event;
  };
  Entry records[Capacity] = {};
  uint32_t boot = 0, next = 1, dropped = 0, since = 0, ended = 0;
  size_t count = 0, head = 0;
  bool enabled = false;

  static bool parseHex8(const char* s, uint32_t& value) {
    if (strlen(s) != 8) return false;
    value = 0;
    for (unsigned i = 0; i < 8; i++) {
      char c = s[i];
      unsigned digit = c >= '0' && c <= '9' ? c - '0' :
          c >= 'a' && c <= 'f' ? c - 'a' + 10 :
          c >= 'A' && c <= 'F' ? c - 'A' + 10 : 16;
      if (digit == 16) return false;
      value = (value << 4) | digit;
    }
    return true;
  }

public:
  void begin(uint32_t id) { boot = id; }
  bool active() const { return enabled; }
  void add(const Trace& trace, uint32_t tick, int8_t snr, int16_t rssi, uint8_t event) {
    if (!enabled) return;
    if (!next) { count = head = dropped = 0; next = 1; since = tick; }
    records[head] = Entry{trace, next++, tick, rssi, snr, event};
    head = (head + 1) % Capacity;
    if (count < Capacity) ++count;
    else ++dropped;
  }

  bool command(const char* text, char* reply, uint32_t now) {
    if (strcmp(text, "trace.capabilities") == 0) {
      snprintf(reply, 160, "TRACE1 passive=1 capacity=%u boot=%08lx clock=monotonic", unsigned(Capacity), (unsigned long)boot);
    } else if (strcmp(text, "trace.monitor on") == 0 || strcmp(text, "trace.monitor off") == 0) {
      bool state = strcmp(text, "trace.monitor on") == 0;
      if (state != enabled) {
        enabled = state;
        if (enabled) {
          since = now; ended = 0;
          // A fresh capture interval cannot imply continuous listening through a pause.
          count = head = dropped = 0;
        } else {
          ended = now;
        }
      }
      snprintf(reply, 160, "OK monitor=%u", enabled ? 1u : 0u);
    } else if (strcmp(text, "trace.clear") == 0) {
      count = head = dropped = 0; since = now; ended = enabled ? 0 : now;
      snprintf(reply, 160, "OK");
    } else if (strcmp(text, "trace.monitor") == 0) {
      snprintf(reply, 160, "TRACE1 boot=%08lx on=%u since=%lu ended=%lu now=%lu oldest=%08lx next=%08lx dropped=%lu",
          (unsigned long)boot, unsigned(enabled), (unsigned long)since, (unsigned long)ended, (unsigned long)now,
          (unsigned long)(next - count), (unsigned long)next, (unsigned long)dropped);
    } else if (strncmp(text, "trace.find ", 11) == 0) {
      // Exact hexadecimal tag and continuation sequence. One record per reply.
      uint32_t tag, cursor = 0;
      char first[9] = {};
      const char* p = text + 11;
      size_t len = strlen(p);
      if ((len != 8 && len != 17) || (len == 17 && p[8] != ' ')) {
        snprintf(reply, 160, "ERR tag/cursor"); return true;
      }
      memcpy(first, p, 8);
      if (!parseHex8(first, tag) || (len == 17 && !parseHex8(p+9, cursor))) {
        snprintf(reply, 160, "ERR tag/cursor"); return true;
      }
      const uint32_t oldest = next - count;
      if (cursor && uint32_t(cursor - oldest) >= count && cursor != next) {
        snprintf(reply, 160, "TRACE1 expired boot=%08lx oldest=%08lx", (unsigned long)boot, (unsigned long)oldest);
        return true;
      }
      for (size_t i = 0; i < count; ++i) {
        const Entry& e = records[(head + Capacity - count + i) % Capacity];
        if (e.trace.tag != tag || (cursor && uint32_t(e.sequence - oldest) < uint32_t(cursor - oldest))) continue;
        char hash[17];
        for (unsigned j = 0; j < 8; ++j) snprintf(hash + j*2, 3, "%02x", unsigned(e.trace.hash[j]));
        snprintf(reply, 160, "TRACE1 %08lx %08lx %08lx %lu %s %u %u %u %u %d %d",
          (unsigned long)boot, (unsigned long)e.sequence, (unsigned long)(e.sequence+1),
          (unsigned long)e.tick, hash, unsigned(e.trace.width), unsigned(e.trace.position),
          unsigned(e.trace.hops), unsigned(e.event), int(e.snr), int(e.rssi));
        return true;
      }
      snprintf(reply, 160, "TRACE1 end boot=%08lx next=%08lx", (unsigned long)boot, (unsigned long)next);
    } else if (strncmp(text, "trace.", 6) == 0) {
      snprintf(reply, 160, "ERR unsupported trace command");
    } else return false;
    return true;
  }
};
} // namespace trace_monitor
