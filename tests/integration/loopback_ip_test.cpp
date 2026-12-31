#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>

#include "core/clock_strategy.hpp"
#include "transport/fault_injection_queue.hpp"
#include "transport/ip_transport.hpp"

namespace {

using anl::core::TraceTimestamps;
using anl::core::VirtualClockStrategy;
using anl::transport::AcceptTcpConnection;
using anl::transport::CreateIpTransportEndpoint;
using anl::transport::EndpointAddress;
using anl::transport::FaultInjectionConfig;
using anl::transport::FaultInjectionQueue;
using anl::transport::IoVec;
using anl::transport::IpEndpointConfig;
using anl::transport::IpProtocol;
using anl::transport::ReceiveMetadata;
using anl::transport::TransportStatus;

TEST(LoopbackIpTest, UdpMultiLoopbackScatterGatherAndFaultDrop) {
  VirtualClockStrategy clk(1000);
  FaultInjectionConfig fcfg;
  fcfg.enabled = true;
  fcfg.loss_probability = 0.0;
  FaultInjectionQueue fq(fcfg);

  IpEndpointConfig rx_cfg{IpProtocol::kUdp, {"127.0.0.20", 0}};
  IpEndpointConfig tx_cfg{IpProtocol::kUdp, {"127.0.0.10", 0}};
  auto rx = CreateIpTransportEndpoint(rx_cfg, &clk, nullptr);
  auto tx = CreateIpTransportEndpoint(tx_cfg, &clk, &fq);
  ASSERT_NE(rx, nullptr);
  ASSERT_NE(tx, nullptr);

  const std::string p1 = "hello-";
  const std::string p2 = "anl-udp";
  const std::array<IoVec, 2> iovs = {{
      {reinterpret_cast<const std::byte*>(p1.data()), p1.size()},
      {reinterpret_cast<const std::byte*>(p2.data()), p2.size()},
  }};
  TraceTimestamps ts;
  ts.trace_id = 77;
  ASSERT_EQ(tx->SendGather(iovs, rx->LocalAddress(), &ts), TransportStatus::kOk);
  EXPECT_EQ(ts.payload_bytes, p1.size() + p2.size());
  EXPECT_GT(ts.wire_bytes, ts.payload_bytes);

  std::array<std::byte, 128> buf{};
  ReceiveMetadata meta;
  TransportStatus st = TransportStatus::kWouldBlock;
  for (int i = 0; i < 200; ++i) {
    st = rx->PollReceive(buf, meta);
    if (st == TransportStatus::kOk) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_EQ(st, TransportStatus::kOk);
  const std::string got(reinterpret_cast<const char*>(buf.data()), meta.bytes_received);
  EXPECT_EQ(got, "hello-anl-udp");
  EXPECT_EQ(meta.from.ip, "127.0.0.10");
  EXPECT_TRUE(meta.timestamps.IsMonotonic());

  // 動的ロス率 100% 切替
  fcfg.loss_probability = 1.0;
  fq.UpdateConfig(fcfg);
  EXPECT_EQ(tx->SendGather(iovs, rx->LocalAddress(), &ts), TransportStatus::kDroppedByFault);
  EXPECT_TRUE(ts.dropped);
}

TEST(LoopbackIpTest, TcpMultiLoopbackRoundTrip) {
  VirtualClockStrategy clk(500);
  IpEndpointConfig listen_cfg{IpProtocol::kTcp, {"127.0.0.21", 0}, {}, true};
  auto listener = CreateIpTransportEndpoint(listen_cfg, &clk, nullptr);
  ASSERT_NE(listener, nullptr);

  IpEndpointConfig client_cfg{IpProtocol::kTcp, {"127.0.0.11", 0}, listener->LocalAddress(), false};
  auto client = CreateIpTransportEndpoint(client_cfg, &clk, nullptr);
  ASSERT_NE(client, nullptr);

  std::unique_ptr<anl::transport::ITransportEndpoint> server;
  for (int i = 0; i < 200 && !server; ++i) {
    server = AcceptTcpConnection(*listener, &clk, nullptr);
    if (!server) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_NE(server, nullptr);

  const std::string msg = "tcp-frame-ok";
  const std::span<const std::byte> data(reinterpret_cast<const std::byte*>(msg.data()), msg.size());
  TraceTimestamps ts;
  ASSERT_EQ(client->Send(data, server->LocalAddress(), &ts), TransportStatus::kOk);

  std::array<std::byte, 128> buf{};
  ReceiveMetadata meta;
  TransportStatus st = TransportStatus::kWouldBlock;
  for (int i = 0; i < 200; ++i) {
    st = server->PollReceive(buf, meta);
    if (st == TransportStatus::kOk) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_EQ(st, TransportStatus::kOk);
  const std::string got(reinterpret_cast<const char*>(buf.data()), meta.bytes_received);
  EXPECT_EQ(got, msg);
  EXPECT_TRUE(meta.timestamps.IsMonotonic());
}

}  // namespace
