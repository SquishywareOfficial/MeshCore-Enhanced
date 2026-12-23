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

#include <helpers/TraceJob.h>

namespace {
using trace_job::Action;
using trace_job::State;

struct TraceJobTest : testing::Test {
  trace_job::Job job;
  char reply[160]{};
  uint8_t self[2] = {0x11, 0x11};
  Action action = Action::None;
  void SetUp() override { job.begin(0x12345678); }
  void command(const char* cmd, uint32_t now = 100) {
    ASSERT_TRUE(job.command(cmd, reply, now, self, action));
  }
  void prepare() {
    command("trace.prepare 12345678 00000001 1 1 5000");
    command("trace.route 12345678 00000001 0 222233332222");
    command("trace.start 12345678 00000001");
    ASSERT_EQ(Action::Start, action);
    job.queued(100, 0x11223344, 0x55667788);
  }
  mesh::Packet packet(unsigned pos) {
    mesh::Packet p;
    p.header = ROUTE_TYPE_DIRECT | (PAYLOAD_TYPE_TRACE << PH_TYPE_SHIFT);
    p.payload_len = 15;
    p.path_len = pos;
    uint32_t tag = job.tag(), auth = job.auth();
    memcpy(p.payload, &tag, 4);
    memcpy(p.payload + 4, &auth, 4);
    p.payload[8] = trace_job::Flags;
    memcpy(p.payload + 9, job.route(), 6);
    memset(p.path, 0xfc, pos);
    p._snr = -16;
    return p;
  }
};

TEST_F(TraceJobTest, RetryAndIndependentLegs) {
  prepare();
  command("trace.start 12345678 00000001");
  EXPECT_EQ(Action::None, action);
  EXPECT_EQ(State::Queued, job.state());
  command("trace.prepare 12345678 00000002 0 0 5000");
  EXPECT_STREQ(reply, "ERR trace busy");
  auto p = packet(0);
  job.tx(p, true, 150);
  EXPECT_EQ(State::Sent, job.state());
  p = packet(3);
  p.payload[4] ^= 1;
  job.receive(p, 300);
  EXPECT_EQ(State::Sent, job.state());
  p = packet(2);
  job.receive(p, 300);
  EXPECT_EQ(State::Sent, job.state());
  p = packet(3);
  job.receive(p, 400);
  EXPECT_EQ(State::Returned, job.state());
  command("trace.result 12345678 00000001 0", 450);
  EXPECT_STREQ(reply, "TRACE2 result 12345678 00000001 returned 0 4 50 250 fcfcfcf0");
  command("trace.prepare 12345678 00000002 0 0 5000", 500);
  EXPECT_EQ(State::Prepared, job.state());
  command("trace.start 12345678 00000001", 500);
  EXPECT_STREQ(reply, "ERR trace stale");
  command("trace.prepare 99999999 00000003 0 0 5000", 500);
  EXPECT_STREQ(reply, "ERR trace boot");
}

TEST_F(TraceJobTest, RejectsSourceLoopsAndConflictingUpload) {
  command("trace.prepare 12345678 00000001 1 1 5000");
  command("trace.route 12345678 00000001 0 2222");
  command("trace.route 12345678 00000001 0 3333");
  EXPECT_STREQ(reply, "ERR trace request conflict");
  command("trace.start 12345678 00000001");
  EXPECT_EQ(Action::None, action);
  command("trace.route 12345678 00000001 1 22221111");
  command("trace.start 12345678 00000001");
  EXPECT_STREQ(reply, "ERR trace invalid/incomplete route");
  command("trace.cancel 12345678 00000001");
  ASSERT_EQ(Action::Cancel, action);
  job.cancel();
  command("trace.prepare 12345678 00000002 0 1 5000");
  command("trace.route 12345678 00000002 0 22222222");
  command("trace.start 12345678 00000002");
  EXPECT_STREQ(reply, "ERR trace invalid/incomplete route");
}

TEST_F(TraceJobTest, CancellationAndLateReturn) {
  prepare();
  auto p = packet(0);
  job.tx(p, true, 150);
  command("trace.cancel 12345678 00000001", 180);
  ASSERT_EQ(Action::Cancel, action);
  job.cancel();
  command("trace.prepare 12345678 00000002 0 0 5000", 190);
  EXPECT_STREQ(reply, "ERR trace busy");
  p = packet(3);
  job.receive(p, 250);
  EXPECT_EQ(State::Cancelled, job.state());
  command("trace.result 12345678 00000001 0", 260);
  EXPECT_NE(std::string::npos, std::string(reply).find("cancelled 0 4 50 100"));
}

TEST_F(TraceJobTest, DeadlineAndQueueRemoval) {
  prepare();
  job.tick(5100);
  ASSERT_TRUE(job.stopPending());
  command("trace.prepare 12345678 00000002 0 0 5000", 5101);
  EXPECT_STREQ(reply, "ERR trace busy");
  job.removed();
  command("trace.prepare 12345678 00000002 0 0 5000", 5102);
  EXPECT_EQ(State::Prepared, job.state());
  job.tick(125102);
  EXPECT_EQ(State::Expired, job.state());
}

TEST_F(TraceJobTest, TimeoutRetainsLateEvidenceAndFailureIsTerminal) {
  prepare();
  auto p = packet(0);
  job.tx(p, true, 150);
  job.tick(5100);
  EXPECT_EQ(State::Timeout, job.state());
  p = packet(3);
  job.receive(p, 5200);
  command("trace.result 12345678 00000001 0", 5201);
  EXPECT_NE(std::string::npos, std::string(reply).find("timeout 0 4 50 5050"));
  command("trace.prepare 12345678 00000002 0 0 5000", 5300);
  command("trace.route 12345678 00000002 0 2222", 5300);
  command("trace.start 12345678 00000002", 5300);
  job.refused();
  command("trace.start 12345678 00000002", 5301);
  EXPECT_EQ(Action::None, action);
  EXPECT_EQ(State::Refused, job.state());
}

TEST_F(TraceJobTest, BatchPacingBudgetAndRetry) {
  command("trace.prepare 12345678 00000001 1 1 5000");
  command("trace.route 12345678 00000001 0 222233332222");
  command("trace.batch 12345678 00000001 2 6000 30000 500 2000 3500");
  command("trace.start 12345678 00000001");
  ASSERT_EQ(Action::Start, action);
  job.beginBatch(100);
  command("trace.start 12345678 00000001", 101);
  EXPECT_EQ(Action::None, action);
  ASSERT_TRUE(job.batchDue(100));
  ASSERT_TRUE(job.admit(200, 4100));
  job.queued(100, 1, 2);
  auto p = packet(0);
  job.tx(p, true, 200);
  p = packet(3);
  job.receive(p, 400);
  EXPECT_FALSE(job.batchDue(401));
  EXPECT_FALSE(job.batchDue(6199));
  EXPECT_TRUE(job.batchDue(6200));
  ASSERT_TRUE(job.admit(200, 4100));
  job.queued(6200, 3, 4);
  p = packet(0);
  job.tx(p, true, 6300);
  p = packet(3);
  job.receive(p, 6500);
  EXPECT_FALSE(job.batchDue(6501));
  command("trace.batch.status 12345678 00000001", 6502);
  EXPECT_NE(std::string::npos, std::string(reply).find("stopped 2/2"));
  EXPECT_NE(std::string::npos, std::string(reply).find("400/500 1600/2000 complete"));
  command("trace.batch.result 12345678 00000001 0 0", 6502);
  EXPECT_STREQ(reply, "TRACE3 result 12345678 00000001 0 returned 00000001 00000002 0 4 1 100 200 fcfcfcf0");
  command("trace.start 12345678 00000001", 6503);
  EXPECT_EQ(Action::None, action);
}

TEST_F(TraceJobTest, BatchBatteryAndDeadlineStopWithoutProbe) {
  command("trace.prepare 12345678 00000001 0 0 5000");
  command("trace.route 12345678 00000001 0 2222");
  command("trace.batch 12345678 00000001 3 5000 20000 500 1000 3500");
  command("trace.start 12345678 00000001");
  job.beginBatch(100);
  ASSERT_TRUE(job.batchDue(100));
  EXPECT_FALSE(job.admit(200, 3400));
  EXPECT_FALSE(job.batchDue(101));
  command("trace.batch.status 12345678 00000001", 102);
  EXPECT_NE(std::string::npos, std::string(reply).find("stopped 0/3"));
  EXPECT_NE(std::string::npos, std::string(reply).find("battery"));
  command("trace.prepare 12345678 00000002 0 0 5000", 103);
  command("trace.route 12345678 00000002 0 2222", 103);
  command("trace.batch 12345678 00000002 3 5000 20000 500 1000 3500", 103);
  command("trace.start 12345678 00000002", 103);
  job.beginBatch(103);
  EXPECT_FALSE(job.batchDue(15104));
  command("trace.batch.status", 15105);
  EXPECT_NE(std::string::npos, std::string(reply).find("deadline"));
}

TEST_F(TraceJobTest, BatchLateResultAndCancellation) {
  command("trace.prepare 12345678 00000001 1 1 5000");
  command("trace.route 12345678 00000001 0 222233332222");
  command("trace.batch 12345678 00000001 3 5000 30000 600 2400 3500");
  job.beginBatch(100);
  ASSERT_TRUE(job.batchDue(100));
  ASSERT_TRUE(job.admit(200, 4000));
  job.queued(100, 1, 2);
  auto p = packet(0);
  job.tx(p, true, 200);
  auto late = packet(3);
  EXPECT_FALSE(job.batchDue(5100));
  ASSERT_TRUE(job.batchDue(5200));
  ASSERT_TRUE(job.admit(200, 4000));
  job.queued(5200, 3, 4);
  job.receive(late, 5300);
  command("trace.batch.result 12345678 00000001 0 0", 5301);
  EXPECT_NE(std::string::npos, std::string(reply).find("timeout 00000001 00000002 0 4 1 100 5100"));
  EXPECT_EQ(State::Queued, job.state());
  job.stopBatch("cancelled");
  ASSERT_TRUE(job.stopPending());
  job.removed();
  EXPECT_FALSE(job.batchDue(5302));
  command("trace.batch.status 12345678 00000001", 5303);
  EXPECT_NE(std::string::npos, std::string(reply).find("stopped 2/3"));
  EXPECT_NE(std::string::npos, std::string(reply).find("cancelled"));
}

TEST_F(TraceJobTest, BatchExhaustedBudgetAndRefusal) {
  command("trace.prepare 12345678 00000001 0 0 5000");
  command("trace.route 12345678 00000001 0 2222");
  command("trace.batch 12345678 00000001 2 5000 30000 100 200 3500");
  job.beginBatch(100);
  ASSERT_TRUE(job.batchDue(100));
  EXPECT_FALSE(job.admit(101, 4000));
  EXPECT_FALSE(job.batchDue(101));
  command("trace.batch.status", 102);
  EXPECT_NE(std::string::npos, std::string(reply).find("0/2"));
  EXPECT_NE(std::string::npos, std::string(reply).find("budget"));
  command("trace.prepare 12345678 00000002 0 0 5000", 103);
  command("trace.route 12345678 00000002 0 2222", 103);
  command("trace.batch 12345678 00000002 2 5000 30000 1000 2000 3500", 103);
  job.beginBatch(103);
  ASSERT_TRUE(job.batchDue(103));
  ASSERT_TRUE(job.admit(100, 0)); // unavailable battery measurement
  job.refused();
  EXPECT_FALSE(job.batchDue(104));
  command("trace.batch.status", 105);
  EXPECT_NE(std::string::npos, std::string(reply).find("1/2"));
  EXPECT_NE(std::string::npos, std::string(reply).find("refused"));
  trace_job::Job rebooted;
  rebooted.begin(0x87654321);
  EXPECT_FALSE(rebooted.batchDue(106));
  ASSERT_TRUE(rebooted.command("trace.start 12345678 00000002", reply, 106, self, action));
  EXPECT_STREQ(reply, "ERR trace boot");
}

TEST_F(TraceJobTest, BatchBoundsAndConcurrentAdminCommands) {
  command("trace.prepare 12345678 00000001 0 0 5000");
  command("trace.route 12345678 00000001 0 2222");
  command("trace.batch 12345678 00000001 33 5000 30000 1000 2000 3500");
  EXPECT_STREQ(reply, "ERR trace batch limits");
  command("trace.batch 12345678 00000001 2 5000 30000 1000 2000 3500");
  job.beginBatch(100);
  command("trace.batch 12345678 00000001 3 5000 30000 1000 2000 3500");
  EXPECT_STREQ(reply, "ERR trace request conflict");
  command("trace.prepare 12345678 00000002 0 0 5000");
  EXPECT_STREQ(reply, "ERR trace busy");
  command("trace.cancel 12345678 00000002");
  EXPECT_STREQ(reply, "ERR trace stale");
  command("trace.start 12345678 00000001");
  EXPECT_EQ(Action::None, action);
  command("trace.cancel 12345678 00000001");
  ASSERT_EQ(Action::Cancel, action);
  job.stopBatch("cancelled");
  EXPECT_FALSE(job.batchDue(101));
  command("trace.batch.status", 102);
  EXPECT_NE(std::string::npos, std::string(reply).find("0/2"));
  EXPECT_NE(std::string::npos, std::string(reply).find("cancelled"));
}
}


int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
