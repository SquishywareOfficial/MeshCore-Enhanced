#include <gtest/gtest.h>
#include <helpers/room_history/UsbUsers.h>
#include "FakeStorage.h"
#include <string>
using namespace room_history;
struct NameOutput : Stream { std::string text; size_t write(const uint8_t* b,size_t n)override{text.append((const char*)b,n);return n;} };
TEST(MemberNames, PersistUtf8AndDuplicateNamesWithoutTouchingManualAliases) {
  FakeStorage fs; uint8_t room[32]={1},a[32]={2},b[32]={3};
  HistoryAliases aliases(fs); ASSERT_EQ(Result::Ok,aliases.begin(room));ASSERT_EQ(Result::Ok,aliases.assign(a,"Creg"));
  {HistoryNames names(fs);ASSERT_EQ(Result::Ok,names.begin(room));
   EXPECT_EQ(Result::Ok,names.assign(a,"Bryn GBYBBY",10));EXPECT_EQ(Result::Ok,names.assign(b,"Bryn GBYBBY",20));
   EXPECT_EQ(2,names.count()); EXPECT_STREQ("Creg",aliases.name(a));}
  HistoryNames recovered(fs);ASSERT_EQ(Result::Ok,recovered.begin(room));EXPECT_STREQ("Bryn GBYBBY",recovered.name(a));
  EXPECT_EQ(Result::Ok,recovered.assign(a,"T\xc4\x81ne",30));
  EXPECT_FALSE(HistoryNames::validName(" bad"));EXPECT_FALSE(HistoryNames::validName("bad\n"));EXPECT_FALSE(HistoryNames::validName("\xff"));
  EXPECT_STREQ("Creg",aliases.name(a));
}
TEST(MemberNames, NewerUnchangedNamesAvoidWritesAndOldRenamesAreRejectedAfterRestart) {
  FakeStorage fs;uint8_t room[32]={1},a[32]={2};
  {HistoryNames n(fs);ASSERT_EQ(Result::Ok,n.begin(room));ASSERT_EQ(Result::Ok,n.assign(a,"Bryn",10));
   auto writes=fs.operations;EXPECT_EQ(Result::Ok,n.assign(a,"Bryn",20));EXPECT_EQ(writes,fs.operations);
   EXPECT_EQ(Result::Duplicate,n.assign(a,"Old",15));EXPECT_EQ(Result::Ok,n.assign(a,"GBYBBY",30));}
  HistoryNames n(fs);ASSERT_EQ(Result::Ok,n.begin(room));EXPECT_EQ(Result::Duplicate,n.assign(a,"Bryn",20));EXPECT_STREQ("GBYBBY",n.name(a));
}
TEST(MemberNames, FailedSnapshotRetainsLastGoodGenerationAndWrongRoomCannotAdoptIt) {
  FakeStorage fs;uint8_t room[32]={1},a[32]={2},other[32]={3};
  {HistoryNames n(fs);ASSERT_EQ(Result::Ok,n.begin(room));ASSERT_EQ(Result::Ok,n.assign(a,"Bryn",10));
   fs.failAt=fs.operations+1;fs.shortWrite=12;EXPECT_EQ(Result::Io,n.assign(a,"New",20));}
  fs.failAt=-1;HistoryNames n(fs);ASSERT_EQ(Result::Ok,n.begin(room));EXPECT_STREQ("Bryn",n.name(a));
  HistoryNames wrong(fs);EXPECT_EQ(Result::Recovery,wrong.begin(other));
}
TEST(MemberNames, AdvertBeforeLoginIsBoundedAndExpiresAcrossMillisRollover) {
  PendingNames p;uint8_t key[32]={2};p.observe(key,"GBYBBY",10,UINT32_MAX-100);
  ASSERT_NE(nullptr,p.find(key,50));EXPECT_STREQ("GBYBBY",p.find(key,50)->name);
  p.observe(key,"Old",9,60);EXPECT_STREQ("GBYBBY",p.find(key,70)->name);
  EXPECT_EQ(nullptr,p.find(key,30*60*1000));
  for(unsigned i=0;i<17;++i){uint8_t other[32]={};other[0]=uint8_t(i+10);p.observe(other,"Peer",1,100);}
  EXPECT_EQ(nullptr,p.find(key,110));
}
TEST(MemberNames, FullCacheOnlyReclaimsNamesForForgottenMembers) {
  FakeStorage fs;uint8_t room[32]={251},known[32]={2},fresh[32]={9,2};
  HistoryMembers members(fs);HistoryNames names(fs);ASSERT_EQ(Result::Ok,members.begin(room));ASSERT_EQ(Result::Ok,names.begin(room));
  Member* member=nullptr;ASSERT_EQ(Result::Ok,members.login(known,0,false,0,member));
  for(unsigned i=0;i<MemberCapacity;++i){uint8_t key[32]={};key[0]=uint8_t(i);ASSERT_EQ(Result::Ok,names.assign(key,"Peer",1));}
  EXPECT_EQ(Result::Full,names.assign(fresh,"New",2));
  ASSERT_EQ(Result::Ok,members.login(fresh,0,false,0,member));
  EXPECT_EQ(Result::Ok,names.assign(fresh,"New",2,&members));EXPECT_EQ(MemberCapacity,names.count());
  EXPECT_STREQ("Peer",names.name(known));EXPECT_STREQ("New",names.name(fresh));
}
TEST(MemberNames, UsbDirectoryHexEncodesNamesSeparatelyFromAliasesAndDoesNotAdvanceProgress) {
  FakeStorage fs;uint8_t room[32]={1},key[32]={2};HistoryMembers m(fs);HistoryAliases a(fs);HistoryNames n(fs);
  ASSERT_EQ(Result::Ok,m.begin(room));ASSERT_EQ(Result::Ok,a.begin(room));ASSERT_EQ(Result::Ok,n.begin(room));Member* member=nullptr;
  ASSERT_EQ(Result::Ok,m.login(key,5,false,0,member));ASSERT_EQ(Result::Ok,n.assign(key,"GBYBBY",1));
  auto delivered=member->delivered;UsbUsers usb(m,a,n);NameOutput out;ASSERT_TRUE(usb.handle("bot.users 0",out));
  EXPECT_NE(std::string::npos,out.text.find("\"name_hex\":\"474259424259\""));
  EXPECT_NE(std::string::npos,out.text.find("\"alias\":\"-\""));EXPECT_EQ(delivered,member->delivered);
  EXPECT_EQ(std::string::npos,out.text.find("GBYBBY"));out.text.clear();usb.handle("bot.users 0 extra",out);
  EXPECT_NE(std::string::npos,out.text.find("\"type\":\"error\""));EXPECT_FALSE(usb.handle("bot.usersx",out));
}
