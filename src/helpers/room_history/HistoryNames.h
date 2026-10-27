#pragma once
#include "HistoryStorage.h"
#include "HistoryCodec.h"
#include "HistoryMembers.h"
#include <ctype.h>
namespace room_history {
struct LearnedName { uint8_t key[32] = {}; char name[32] = {}; uint32_t timestamp = 0; };
static_assert(sizeof(LearnedName)==68,"Learned name disk record");
constexpr size_t LearnedNameBudget = 2 * (HeaderBytes + MemberCapacity * sizeof(LearnedName));
// Independent, room-bound, alternating checked snapshots of signed phone names.
// Names are never an authorization source. Public-key commands work even if
// this optional table requires recovery.
class HistoryNames {
  Storage& storage;
  uint8_t room[32] = {};
  LearnedName* entries = nullptr;
  uint16_t used = 0;
  uint64_t revision = 0;
  State state_ = State::Unopened;
  Result validSnapshot(const char*, uint64_t&, uint16_t&);
public:
  explicit HistoryNames(Storage& s) : storage(s) {}
  ~HistoryNames() { storage.release(entries); }
  HistoryNames(const HistoryNames&) = delete;
  HistoryNames& operator=(const HistoryNames&) = delete;
  Result begin(const uint8_t key[32]);
  Result assign(const uint8_t key[32], const char* name, uint32_t timestamp, HistoryMembers* members=nullptr);
  const char* name(const uint8_t key[32]) const;
  State state() const { return state_; }
  uint64_t revisionValue() const { return revision; }
  uint16_t count() const { return state_ == State::Ready ? used : 0; }
  const LearnedName& at(uint16_t i) const { return entries[i]; }
  static bool validName(const char*);
};
}
