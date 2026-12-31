#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "core/clock_strategy.hpp"
#include "transport/pcapng_writer.hpp"
#include "transport/virtual_can_broker.hpp"

namespace {

using anl::core::VirtualClockStrategy;
using anl::transport::CanFormat;
using anl::transport::CanFrame;
using anl::transport::PcapngCanRecord;
using anl::transport::PcapngCanWriter;
using anl::transport::ReadPcapngCanRecords;
using anl::transport::VirtualCanBroker;

TEST(VcanPcapngTest, WritesAndRoundTripsClassicFdXlFramesWithTraceId) {
  const std::filesystem::path out_dir =
      std::filesystem::path(ANL_SOURCE_DIR) / "work" / "test" / "vcan_pcapng";
  std::filesystem::create_directories(out_dir);
  const std::string pcap_path = (out_dir / "capture.pcapng").string();

  PcapngCanWriter writer;
  ASSERT_TRUE(writer.Open(pcap_path));

  VirtualClockStrategy clk(1000);
  VirtualCanBroker broker(clk);
  broker.RegisterNode(1);
  broker.RegisterNode(2);
  broker.AttachPcapngWriter(&writer);

  CanFrame classic;
  classic.format = CanFormat::kClassic;
  classic.can_id = 0x120;
  classic.length = 4;
  classic.timestamps.trace_id = 101;
  const uint8_t cbytes[4] = {0xDE, 0xAD, 0xBE, 0xEF};
  std::memcpy(classic.data.data(), cbytes, sizeof(cbytes));

  CanFrame fd;
  fd.format = CanFormat::kFd;
  fd.can_id = 0x200;
  fd.brs = true;
  fd.length = 12;
  fd.timestamps.trace_id = 102;
  for (uint16_t i = 0; i < 12; ++i) fd.data[i] = static_cast<std::byte>(i);

  CanFrame xl;
  xl.format = CanFormat::kXl;
  xl.can_id = 0x040;
  xl.sdt = 0x05;
  xl.vcid = 0x02;
  xl.sec = true;
  xl.acceptance_field = 0x01020304U;
  xl.length = 128;
  xl.timestamps.trace_id = 103;
  for (uint16_t i = 0; i < 128; ++i) xl.data[i] = static_cast<std::byte>(i & 0xFF);

  ASSERT_TRUE(broker.Transmit(1, classic));
  ASSERT_TRUE(broker.Transmit(1, fd));
  ASSERT_TRUE(broker.Transmit(1, xl));
  EXPECT_EQ(broker.FlushArbitrated(), 3U);
  writer.Close();

  std::vector<PcapngCanRecord> recs;
  ASSERT_TRUE(ReadPcapngCanRecords(pcap_path, recs));
  ASSERT_EQ(recs.size(), 3U);
  // ID 昇順で格納されていること: 0x040 (XL) -> 0x120 (Classic) -> 0x200 (FD)
  EXPECT_EQ(recs[0].frame.format, CanFormat::kXl);
  EXPECT_EQ(recs[0].frame.length, 128U);
  EXPECT_EQ(recs[0].frame.sdt, 0x05U);
  EXPECT_EQ(recs[0].comment, "trace_id=103");
  EXPECT_EQ(recs[1].frame.format, CanFormat::kClassic);
  EXPECT_EQ(recs[1].frame.can_id, 0x120U);
  EXPECT_EQ(recs[1].comment, "trace_id=101");
  EXPECT_EQ(recs[2].frame.format, CanFormat::kFd);
  EXPECT_TRUE(recs[2].frame.brs);
  EXPECT_EQ(recs[2].comment, "trace_id=102");
}

}  // namespace
