#pragma once
#include "HistoryNames.h"
#include "HistoryAliases.h"
#include <Stream.h>
namespace room_history {
class UsbUsers {
  HistoryMembers& members; HistoryAliases& aliases; HistoryNames& names;
  static void hex(const uint8_t* bytes,size_t n,char* out) {
    const char* digits="0123456789abcdef";
    for(size_t i=0;i<n;++i){out[2*i]=digits[bytes[i]>>4];out[2*i+1]=digits[bytes[i]&15];} out[2*n]=0;
  }
public:
  UsbUsers(HistoryMembers& m,HistoryAliases& a,HistoryNames& n):members(m),aliases(a),names(n){}
  bool handle(const char* command,Stream& output) {
    if(strcmp(command,"bot.users") && strncmp(command,"bot.users ",10)) return false;
    char line[384]; uint64_t page=0;
    if(members.state()!=State::Ready || (strlen(command)>9 && !parseUnsigned(command+10,MemberCapacity,page)) || page>members.count()) {
      snprintf(line,sizeof(line),"@bot {\"type\":\"error\",\"error\":\"invalid user page or member storage unavailable\"}\n");
    } else {
      char full[65]={},encoded[65]={}; const char* alias="-";
      if(page<members.count()) {
        const auto& member=members.at(uint16_t(page));hex(member.key,32,full);alias=aliases.name(member.key);
        const char* name=names.name(member.key);if(strcmp(name,"-"))hex((const uint8_t*)name,strlen(name),encoded);
      }
      snprintf(line,sizeof(line),"@bot {\"type\":\"users\",\"key\":\"%s\",\"alias\":\"%s\",\"name_hex\":\"%s\",\"page\":%u,\"total\":%u,\"revision\":\"%llu-%llu-%llu\"}\n",full,alias,encoded,unsigned(page),unsigned(members.count()),
        (unsigned long long)members.revision(),(unsigned long long)aliases.revisionValue(),(unsigned long long)names.revisionValue());
    }
    output.write((const uint8_t*)line,strlen(line));return true;
  }
};

// A device may advertise before its first room login. Keep only a small,
// short-lived RAM candidate cache; unknown devices never cause flash writes.
class PendingNames {
  struct Candidate { LearnedName value; uint32_t seen=0; bool used=false; } entries[16];
  unsigned next=0;
public:
  void observe(const uint8_t* key,const char* name,uint32_t stamp,uint32_t now) {
    if(!HistoryNames::validName(name))return;
    unsigned index=16;
    for(unsigned i=0;i<16;++i)if(entries[i].used && !memcmp(entries[i].value.key,key,32)){index=i;break;}
    if(index==16){index=next;next=(next+1)%16;}
    else if(stamp<=entries[index].value.timestamp)return;
    auto& entry=entries[index];entry=Candidate{};entry.used=true;entry.seen=now;
    memcpy(entry.value.key,key,32);strcpy(entry.value.name,name);entry.value.timestamp=stamp;
  }
  const LearnedName* find(const uint8_t* key,uint32_t now) const {
    for(const auto& entry:entries)if(entry.used && uint32_t(now-entry.seen)<30*60*1000 && !memcmp(entry.value.key,key,32))return &entry.value;
    return nullptr;
  }
};
}
