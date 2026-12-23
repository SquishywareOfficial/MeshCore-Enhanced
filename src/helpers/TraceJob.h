#pragma once

#include <Packet.h>
#include <Utils.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace trace_job {
constexpr unsigned MaxHops = MAX_PATH_SIZE - 1;
constexpr uint32_t UploadMs = 120000;
constexpr uint32_t MaxTimeoutMs = 120000;
constexpr uint32_t MinTimeoutMs = 5000;
constexpr uint8_t Flags = 1; // two-byte hashes

enum class State : uint8_t { Idle, Prepared, Queued, Sent, Returned, Timeout, Cancelled, TxFailed, Refused, Expired };
enum class Action : uint8_t { None, Start, Cancel };

inline const char* stateName(State s) {
  switch (s) {
    case State::Idle: return "idle";
    case State::Prepared: return "prepared";
    case State::Queued: return "queued";
    case State::Sent: return "sent";
    case State::Returned: return "returned";
    case State::Timeout: return "timeout";
    case State::Cancelled: return "cancelled";
    case State::TxFailed: return "tx_failed";
    case State::Refused: return "refused";
    case State::Expired: return "expired";
  }
  return "unknown";
}

inline bool parseNumber(const char* s, unsigned base, uint32_t& value) {
  value = 0;
  if (!*s || (base == 16 && strlen(s) != 8)) return false;
  for (; *s; ++s) {
    unsigned digit = *s >= '0' && *s <= '9' ? *s - '0' :
        *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 :
        *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : 16;
    if (digit >= base || value > (UINT32_MAX - digit) / base) return false;
    value = value * base + digit;
  }
  return true;
}

class Job {
  uint32_t boot_ = 0, id_ = 0, prepared_at_ = 0, started_ = 0, timeout_ = 0;
  uint32_t tag_ = 0, auth_ = 0, sent_at_ = 0, returned_at_ = 0;
  uint8_t out_ = 0, home_ = 0, loaded_ = 0;
  uint8_t route_[MaxHops * 2] = {};
  uint8_t snrs_[MaxHops + 1] = {};
  State state_ = State::Idle;
  bool pending_ = false, sent_ = false, returned_ = false;

  bool inFlight(uint32_t now) const {
    return pending_ || (sent_ && !returned_ && now - started_ < timeout_);
  }
  bool validRoute(const uint8_t* self) const {
    if (loaded_ != hops()) return false;
    for (unsigned i = 0; i < hops(); ++i) {
      if (!memcmp(route_ + 2*i, self, 2)) return false;
      // The turnaround belongs to both legs. Repeaters may appear on both legs.
      unsigned first = i <= out_ ? 0 : out_;
      for (unsigned j = first; j < i; ++j)
        if (!memcmp(route_ + 2*i, route_ + 2*j, 2)) return false;
    }
    return true;
  }

public:
  void begin(uint32_t boot) { boot_ = boot; }
  unsigned hops() const { return unsigned(out_) + 1 + home_; }
  const uint8_t* route() const { return route_; }
  bool pending() const { return pending_; }
  bool stopPending() const { return pending_ && (state_ == State::Timeout || state_ == State::Cancelled); }
  State state() const { return state_; }
  uint32_t tag() const { return tag_; }
  uint32_t auth() const { return auth_; }

  void status(char* reply) const {
    snprintf(reply, 160, "TRACE2 %08lx %08lx %s tag=%08lx auth=%08lx out=%u home=%u loaded=%u sent=%u result=%u",
        (unsigned long)boot_, (unsigned long)id_, stateName(state_),
        (unsigned long)tag_, (unsigned long)auth_, unsigned(out_), unsigned(home_),
        unsigned(loaded_), unsigned(sent_), unsigned(returned_));
  }
  void tick(uint32_t now) {
    if (state_ == State::Prepared && now - prepared_at_ >= UploadMs) state_ = State::Expired;
    if ((state_ == State::Queued || state_ == State::Sent) && now - started_ >= timeout_) state_ = State::Timeout;
  }
  bool matches(const mesh::Packet& p) const {
    if (!id_ || p.getRouteType() != ROUTE_TYPE_DIRECT || p.getPayloadType() != PAYLOAD_TYPE_TRACE ||
        p.payload_len != 9 + 2*hops() || p.payload[8] != Flags) return false;
    uint32_t tag, auth;
    memcpy(&tag, p.payload, 4);
    memcpy(&auth, p.payload + 4, 4);
    return tag == tag_ && auth == auth_ && !memcmp(p.payload + 9, route_, 2*hops());
  }
  void queued(uint32_t now, uint32_t tag, uint32_t auth) {
    started_ = now; tag_ = tag; auth_ = auth;
    pending_ = true; state_ = State::Queued;
  }
  void refused() { state_ = State::Refused; pending_ = false; }
  void removed() { pending_ = false; }
  void cancel() { state_ = State::Cancelled; }
  void tx(const mesh::Packet& p, bool success, uint32_t now) {
    if (!pending_ || p.path_len != 0 || !matches(p)) return;
    tick(now);
    pending_ = false;
    if (success) {
      sent_ = true; sent_at_ = now;
      if (state_ == State::Queued) state_ = State::Sent;
    } else if (state_ == State::Queued) state_ = State::TxFailed;
  }
  void receive(const mesh::Packet& p, uint32_t now) {
    if (!sent_ || returned_ || p.path_len != hops() || !matches(p)) return;
    tick(now);
    memcpy(snrs_, p.path, hops());
    snrs_[hops()] = uint8_t(p._snr);
    returned_at_ = now; returned_ = true;
    if (state_ == State::Sent) state_ = State::Returned;
  }

  // All commands use the current boot ID and an increasing request ID, so a
  // delayed duplicate cannot start an old job after result replacement.
  bool command(const char* text, char* reply, uint32_t now, const uint8_t* self, Action& action) {
    action = Action::None;
    char buf[160];
    if (strlen(text) >= sizeof(buf)) return false;
    strcpy(buf, text);
    char* args[7] = {};
    unsigned n = 0;
    char* p = buf;
    while (*p && n < 7) {
      args[n++] = p;
      while (*p && *p != ' ') ++p;
      if (*p) *p++ = 0;
      while (*p == ' ') ++p;
    }
    if (!n) return false;
    const char* cmd = args[0];
    bool prepare = !strcmp(cmd, "trace.prepare"), upload = !strcmp(cmd, "trace.route");
    bool start = !strcmp(cmd, "trace.start"), cancel_cmd = !strcmp(cmd, "trace.cancel");
    bool status_cmd = !strcmp(cmd, "trace.status"), result = !strcmp(cmd, "trace.result");
    if (!(prepare || upload || start || cancel_cmd || status_cmd || result)) return false;
    tick(now);
    if (status_cmd && n == 1) { status(reply); return true; }
    uint32_t boot, id;
    if (*p || n < 3 || !parseNumber(args[1], 16, boot) || !parseNumber(args[2], 16, id) || !id) {
      strcpy(reply, "ERR trace arguments"); return true;
    }
    if (boot != boot_) { strcpy(reply, "ERR trace boot"); return true; }
    if (prepare) {
      uint32_t out, home, duration;
      if (n != 6 || !parseNumber(args[3], 10, out) || !parseNumber(args[4], 10, home) ||
          !parseNumber(args[5], 10, duration) || out >= MaxHops || home >= MaxHops ||
          out + home + 1 > MaxHops || duration < MinTimeoutMs || duration > MaxTimeoutMs ||
          9 + 2*(out + home + 1) > MAX_PACKET_PAYLOAD ||
          2 + 9 + 3*(out + home + 1) > MAX_TRANS_UNIT) {
        strcpy(reply, "ERR trace limits"); return true;
      }
      if (id == id_) {
        if (out != out_ || home != home_ || duration != timeout_) strcpy(reply, "ERR trace request conflict");
        else status(reply);
        return true;
      }
      if (id < id_) { strcpy(reply, "ERR trace stale"); return true; }
      if (state_ == State::Prepared || inFlight(now)) { strcpy(reply, "ERR trace busy"); return true; }
      id_ = id; prepared_at_ = now; timeout_ = duration;
      out_ = out; home_ = home; loaded_ = 0;
      state_ = State::Prepared;
      tag_ = auth_ = started_ = sent_at_ = returned_at_ = 0;
      pending_ = sent_ = returned_ = false;
      status(reply); return true;
    }
    if (id != id_) { strcpy(reply, "ERR trace stale"); return true; }
    if (upload) {
      uint32_t offset;
      if (n != 5 || !parseNumber(args[3], 10, offset) || offset > loaded_ ||
          !strlen(args[4]) || strlen(args[4]) % 4 || offset + strlen(args[4])/4 > hops()) {
        strcpy(reply, "ERR trace route"); return true;
      }
      unsigned count = strlen(args[4])/4;
      uint8_t decoded[MaxHops * 2];
      for (unsigned i = 0; i < count*2; ++i) {
        char hex[9] = "00000000";
        hex[6] = args[4][i*2]; hex[7] = args[4][i*2+1];
        uint32_t value;
        if (!parseNumber(hex, 16, value)) { strcpy(reply, "ERR trace hex"); return true; }
        decoded[i] = value;
      }
      unsigned overlap = loaded_ - offset;
      if (overlap > count) overlap = count;
      if (memcmp(route_ + offset*2, decoded, overlap*2)) {
        strcpy(reply, "ERR trace request conflict"); return true;
      }
      if (offset + count > loaded_) {
        if (state_ != State::Prepared) { strcpy(reply, "ERR trace state"); return true; }
        memcpy(route_ + offset*2, decoded, count*2);
        loaded_ = offset + count;
      }
      status(reply); return true;
    }
    if (result) {
      uint32_t offset;
      if (n != 4 || !parseNumber(args[3], 10, offset) || offset > hops()) {
        strcpy(reply, "ERR trace offset"); return true;
      }
      if (!returned_) { status(reply); return true; }
      unsigned next = offset + 24;
      if (next > hops()+1) next = hops()+1;
      char hex[49];
      for (unsigned i = offset; i < next; ++i) snprintf(hex + (i-offset)*2, 3, "%02x", unsigned(snrs_[i]));
      snprintf(reply, 160, "TRACE2 result %08lx %08lx %s %u %u %lu %lu %s",
          (unsigned long)boot_, (unsigned long)id_, stateName(state_), unsigned(offset), next,
          (unsigned long)(sent_at_ - started_), (unsigned long)(returned_at_ - sent_at_), hex);
      return true;
    }
    if (n != 3) { strcpy(reply, "ERR trace arguments"); return true; }
    if (start && state_ == State::Prepared) {
      if (!validRoute(self)) strcpy(reply, "ERR trace invalid/incomplete route");
      else action = Action::Start;
    } else if (cancel_cmd && (state_ == State::Prepared || state_ == State::Queued || state_ == State::Sent)) {
      action = Action::Cancel;
    } else status(reply);
    return true;
  }
};
} // namespace trace_job
