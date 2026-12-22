#include <gtest/gtest.h>
#include <helpers/TraceMonitor.h>
#include <string>

using namespace trace_monitor;

TEST(TraceMonitor, ValidatesFramesAndStableFingerprint) {
  mesh::Packet p;
  p.header = ROUTE_TYPE_DIRECT | (PAYLOAD_TYPE_TRACE << PH_TYPE_SHIFT);
  p.payload_len = 13;
  p.path_len = 0;
  memset(p.payload, 0, p.payload_len);
  p.payload[0] = 0x78;
  p.payload[1] = 0x56;
  p.payload[2] = 0x34;
  p.payload[3] = 0x12;
  p.payload[8] = 1;
  Trace a{}, b{};
  ASSERT_TRUE(decode(p, a));
  EXPECT_EQ(a.tag, 0x12345678u);
  EXPECT_EQ(a.width, 2);
  EXPECT_EQ(a.hops, 2);
  p.path_len = 2;
  ASSERT_TRUE(decode(p, b));
  EXPECT_EQ(b.position, 2);
  EXPECT_EQ(0, memcmp(a.hash, b.hash, 8));
  p.path_len = 3;
  EXPECT_FALSE(decode(p, b));
  p.path_len = 0;
  p.payload_len = 12;
  EXPECT_FALSE(decode(p, b));
  p.payload_len = 8;
  EXPECT_FALSE(decode(p, b));
  p.payload_len = 13;
  p.payload[8] = 3;
  EXPECT_FALSE(decode(p, b));
}

TEST(TraceMonitor, DisabledPaginationOverflowAndCoverage) {
  Monitor<2> monitor;
  monitor.begin(123);
  Trace t{};
  t.tag = 0x12345678;
  t.width = 2; t.hops = 3;
  char reply[160];
  monitor.add(t, 1, -8, -110, Heard);
  monitor.command("trace.find 12345678", reply, 2);
  EXPECT_NE(std::string(reply).find("end"), std::string::npos);
  EXPECT_TRUE(monitor.command("trace.monitor on", reply, 3));
  monitor.add(t, 4, -8, -110, Heard | Selected);
  monitor.add(t, 5, -8, -110, Heard | Selected | ForwardQueued);
  monitor.add(t, 6, 0, 0, TxComplete);
  monitor.command("trace.find 12345678 00000001", reply, 7);
  EXPECT_NE(std::string(reply).find("expired"), std::string::npos);
  monitor.command("trace.find 12345678", reply, 7);
  EXPECT_NE(std::string(reply).find("00000002 00000003"), std::string::npos);
  monitor.command("trace.find 12345678 00000003", reply, 7);
  EXPECT_NE(std::string(reply).find("00000003 00000004"), std::string::npos);
  monitor.command("trace.find 12345678 00000004", reply, 7);
  EXPECT_NE(std::string(reply).find("end"), std::string::npos);
  monitor.command("trace.monitor", reply, 7);
  EXPECT_NE(std::string(reply).find("dropped=1"), std::string::npos);
  monitor.command("trace.monitor off", reply, 8);
  monitor.command("trace.find 12345678", reply, 8);
  EXPECT_NE(std::string(reply).find("00000002 00000003"), std::string::npos);
  monitor.command("trace.monitor on", reply, 9);
  monitor.command("trace.find 12345678", reply, 10);
  EXPECT_NE(std::string(reply).find("end"), std::string::npos);
  EXPECT_TRUE(monitor.command("trace.find 123", reply, 11));
  EXPECT_EQ(0, strncmp(reply, "ERR", 3));
  EXPECT_FALSE(monitor.command("get name", reply, 11));
  ASSERT_TRUE(monitor.command("trace.clear", reply, 12));
  ASSERT_TRUE(monitor.command("trace.monitor", reply, 13));
  EXPECT_NE(std::string(reply).find("since=12 ended=0"), std::string::npos);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
