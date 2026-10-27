#include "HistoryNames.h"
#include <helpers/UTF8Helpers.h>
namespace room_history {
bool HistoryNames::validName(const char* name) {
  size_t n = name ? strlen(name) : 0;
  if (!n || n > 31 || !strcmp(name,"-") || name[0]==' ' || name[n-1]==' ') return false;
  if (mesh::validUtf8PrefixLength(name,n)!=n) return false;
  for(size_t i=0;i<n;++i) if((unsigned char)name[i]<32 || (unsigned char)name[i]==127) return false;
  return true;
}
Result HistoryNames::validSnapshot(const char* path, uint64_t& rev, uint16_t& count) {
  size_t size; uint8_t h[HeaderBytes];
  if (!storage.size(path, size)) return Result::Io;
  if (size < HeaderBytes) return Result::NotFound; // interrupted staging
  if (!storage.read(path, 0, h, sizeof(h))) return Result::Io;
  if (get32(h + 60) != crc32(h,60)) return Result::NotFound;
  if (memcmp(h,"RHN1",4) || get16(h+4)!=1 || memcmp(h+8,room,32) || get64(h+52)) return Result::Recovery;
  count = get16(h + 6); rev = get64(h + 40);
  if (!rev || count > MemberCapacity) return Result::Recovery;
  size_t expected = HeaderBytes + count * sizeof(LearnedName);
  if (size < expected) return Result::NotFound;
  if (size != expected) return Result::Recovery;
  LearnedName* body = count ? static_cast<LearnedName*>(storage.allocate(count * sizeof(LearnedName))) : nullptr;
  if (count && (!body || !storage.memoryHealthy())) { storage.release(body); return Result::Full; }
  if (count && !storage.read(path,HeaderBytes,body,count*sizeof(LearnedName))) { storage.release(body); return Result::Io; }
  uint32_t digest = 0; bool valid = true;
  for (uint16_t i = 0; valid && i < count; ++i) {
    const LearnedName& a = body[i];
    if (!memchr(a.name, 0, sizeof(a.name)) || !validName(a.name)) { valid = false; break; }
    for (uint16_t j = 0; j < i; ++j) if (!memcmp(a.key, body[j].key, 32)) { valid = false; break; }
    uint8_t pair[8]; put32(pair, digest); put32(pair + 4, crc32(&a, sizeof(a))); digest = crc32(pair, sizeof(pair));
  }
  storage.release(body);
  if (!valid) return Result::Recovery;
  return digest == get32(h+48) ? Result::Ok : Result::NotFound;
}
Result HistoryNames::begin(const uint8_t* key) {
  memcpy(room, key, 32); used = 0; revision = 0; state_ = State::Unopened;
  if (!entries) entries = static_cast<LearnedName*>(storage.allocate(MemberCapacity * sizeof(LearnedName)));
  if (!entries || !storage.memoryHealthy()) { storage.release(entries); entries=nullptr; state_ = State::Recovery; return Result::Full; }
  FileInfo files[2]; size_t count;
  if (!storage.list("/rhn_", files, 2, count)) { state_ = State::Recovery; return Result::Recovery; }
  const char* selected = nullptr;
  for (size_t i = 0; i < count; ++i) {
    if (strcmp(files[i].name, "/rhn_a") && strcmp(files[i].name, "/rhn_b")) { state_ = State::Recovery; return Result::Recovery; }
    uint64_t rev; uint16_t n;
    Result result = validSnapshot(files[i].name,rev,n);
    if (result == Result::NotFound) continue;
    if (result != Result::Ok) { state_ = State::Recovery; return result; }
    if (selected && rev == revision) {
      if (n != used) { state_ = State::Recovery; return Result::Recovery; }
      uint8_t a[256], b[256]; size_t bytes = HeaderBytes + n * sizeof(LearnedName);
      for (size_t offset = 0; offset < bytes; offset += sizeof(a)) {
        size_t length = bytes - offset; if (length > sizeof(a)) length = sizeof(a);
        if (!storage.read(selected, offset, a, length) || !storage.read(files[i].name, offset, b, length) || memcmp(a,b,length)) {
          state_ = State::Recovery; return Result::Recovery;
        }
      }
    }
    if (rev > revision) { selected = files[i].name; revision = rev; used = n; }
  }
  if (count && !selected) { state_ = State::Recovery; return Result::Recovery; }
  if (selected && used && !storage.read(selected, HeaderBytes, entries, used * sizeof(LearnedName))) { state_ = State::Recovery; return Result::Io; }
  state_ = State::Ready; return Result::Ok;
}
const char* HistoryNames::name(const uint8_t* key) const {
  if (state_ == State::Ready) for (uint16_t i = 0; i < used; ++i) if (!memcmp(entries[i].key, key, 32)) return entries[i].name;
  return "-";
}
Result HistoryNames::assign(const uint8_t* key, const char* name, uint32_t timestamp, HistoryMembers* members) {
  if (state_ != State::Ready) return Result::Recovery;
  if (!validName(name)) return Result::Invalid;
  uint16_t index = used;
  for (uint16_t i = 0; i < used; ++i) {
    if (!memcmp(entries[i].key, key, 32)) index = i;

  }
  if(index<used) {
    if(timestamp<=entries[index].timestamp) return Result::Duplicate;
    if(!strcmp(entries[index].name,name)) { entries[index].timestamp=timestamp; return Result::Ok; }
  }
  if(index==used && used==MemberCapacity && members) {
    // Reclaim only names belonging to explicitly forgotten members. Never evict
    // another current member's name just because the table is full.
    for(uint16_t i=0;i<used;++i)if(!members->find(entries[i].key)){index=i;break;}
  }
  if (revision == UINT64_MAX || (index == used && used == MemberCapacity)) return Result::Full;
  uint16_t nextCount = uint16_t(used + (index == used));
  size_t bytes = HeaderBytes + nextCount * sizeof(LearnedName);
  if (!headroom(storage, bytes) || !storage.memoryHealthy()) return Result::Full;
  uint8_t* buffer = static_cast<uint8_t*>(storage.allocate(bytes));
  if (!buffer || !storage.memoryHealthy()) { storage.release(buffer); return Result::Full; }
  memset(buffer, 0, bytes); uint16_t dst = 0;
  for (uint16_t i = 0; i < used; ++i) memcpy(buffer + HeaderBytes + dst++ * sizeof(LearnedName), entries + i, sizeof(LearnedName));
  {
    LearnedName updated; memcpy(updated.key, key, 32); strcpy(updated.name, name); updated.timestamp=timestamp;
    memcpy(buffer + HeaderBytes + index * sizeof(LearnedName), &updated, sizeof(updated));
  }
  memcpy(buffer, "RHN1", 4); put16(buffer + 4, 1); put16(buffer + 6, nextCount);
  memcpy(buffer + 8, room, 32); put64(buffer + 40, revision + 1);
  uint32_t digest = 0;
  for (uint16_t i = 0; i < nextCount; ++i) {
    uint8_t pair[8]; put32(pair, digest); put32(pair + 4, crc32(buffer + HeaderBytes + i * sizeof(LearnedName), sizeof(LearnedName))); digest = crc32(pair, sizeof(pair));
  }
  put32(buffer + 48, digest); put32(buffer + 60, crc32(buffer, 60));
  const char* path = ((revision + 1) & 1) ? "/rhn_a" : "/rhn_b";
  bool ok = storage.write(path, buffer, bytes, false);
  uint8_t check[256];
  for (size_t off = 0; ok && off < bytes; off += sizeof(check)) {
    size_t n = bytes - off; if (n > sizeof(check)) n = sizeof(check);
    ok = storage.read(path, off, check, n) && !memcmp(check, buffer + off, n);
  }
  if (ok) { if (nextCount) memcpy(entries, buffer + HeaderBytes, nextCount * sizeof(LearnedName)); used = nextCount; ++revision; }
  else state_ = State::Recovery;
  storage.release(buffer); return ok ? Result::Ok : Result::Io;
}
}
