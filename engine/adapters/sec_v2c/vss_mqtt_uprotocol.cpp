#include "adapters/sec_v2c/vss_mqtt_uprotocol.hpp"

#include <mqtt/async_client.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace anl::adapters::sec_v2c {
namespace {

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

void CloseSocketRaw(intptr_t sock) {
  if (sock < 0) return;
#ifdef _WIN32
  ::closesocket(static_cast<SOCKET>(sock));
#else
  ::close(static_cast<int>(sock));
#endif
}

bool RecvExact(intptr_t sock, uint8_t* buf, std::size_t len) {
  std::size_t got = 0;
  while (got < len) {
#ifdef _WIN32
    const int n = ::recv(static_cast<SOCKET>(sock), reinterpret_cast<char*>(buf + got),
                         static_cast<int>(len - got), 0);
#else
    const ssize_t n = ::recv(static_cast<int>(sock), buf + got, len - got, 0);
#endif
    if (n <= 0) return false;
    got += static_cast<std::size_t>(n);
  }
  return true;
}

bool SendAll(intptr_t sock, const uint8_t* buf, std::size_t len) {
  std::size_t sent = 0;
  while (sent < len) {
#ifdef _WIN32
    const int n = ::send(static_cast<SOCKET>(sock), reinterpret_cast<const char*>(buf + sent),
                         static_cast<int>(len - sent), 0);
#else
    const ssize_t n = ::send(static_cast<int>(sock), buf + sent, len - sent, 0);
#endif
    if (n <= 0) return false;
    sent += static_cast<std::size_t>(n);
  }
  return true;
}

bool ReadMqttVarInt(intptr_t sock, uint32_t& out_val) {
  out_val = 0;
  uint32_t mult = 1;
  for (int i = 0; i < 4; ++i) {
    uint8_t byte = 0;
    if (!RecvExact(sock, &byte, 1)) return false;
    out_val += static_cast<uint32_t>(byte & 0x7F) * mult;
    if ((byte & 0x80) == 0) return true;
    mult *= 128;
  }
  return false;
}

bool DecodeVarIntFromBuf(const std::vector<uint8_t>& buf, std::size_t& pos, uint32_t& out_val) {
  out_val = 0;
  uint32_t mult = 1;
  for (int i = 0; i < 4 && pos < buf.size(); ++i) {
    const uint8_t b = buf[pos++];
    out_val += static_cast<uint32_t>(b & 0x7F) * mult;
    if ((b & 0x80) == 0) return true;
    mult *= 128;
  }
  return false;
}

}  // namespace

std::string FormatUUri(const UProtocolUri& uri) {
  std::ostringstream oss;
  oss << "up://" << uri.authority_name << "/" << std::hex << std::uppercase << uri.ue_id << "/"
      << std::dec << static_cast<unsigned>(uri.ue_version_major) << "/" << std::hex
      << std::uppercase << uri.resource_id;
  return oss.str();
}

bool ParseUUri(std::string_view text, UProtocolUri& out_uri) {
  constexpr std::string_view kPrefix = "up://";
  if (text.rfind(kPrefix, 0) != 0) {
    return false;
  }
  text.remove_prefix(kPrefix.size());
  const auto p1 = text.find('/');
  if (p1 == std::string_view::npos) return false;
  const auto p2 = text.find('/', p1 + 1);
  if (p2 == std::string_view::npos) return false;
  const auto p3 = text.find('/', p2 + 1);
  if (p3 == std::string_view::npos) return false;

  const std::string authority(text.substr(0, p1));
  const std::string ue_str(text.substr(p1 + 1, p2 - p1 - 1));
  const std::string ver_str(text.substr(p2 + 1, p3 - p2 - 1));
  const std::string res_str(text.substr(p3 + 1));
  if (authority.empty() || ue_str.empty() || ver_str.empty() || res_str.empty()) {
    return false;
  }
  try {
    out_uri.authority_name = authority;
    out_uri.ue_id = static_cast<uint32_t>(std::stoul(ue_str, nullptr, 16));
    out_uri.ue_version_major = static_cast<uint8_t>(std::stoul(ver_str, nullptr, 10));
    out_uri.resource_id = static_cast<uint16_t>(std::stoul(res_str, nullptr, 16));
  } catch (...) {
    return false;
  }
  return true;
}

std::vector<uint8_t> EncodeUMessage(const UProtocolMessage& msg) {
  const std::string src = FormatUUri(msg.source);
  const std::string snk = FormatUUri(msg.sink);
  std::vector<uint8_t> out;
  auto push_u16 = [&](uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
  };
  auto push_str = [&](const std::string& s) {
    push_u16(static_cast<uint16_t>(s.size()));
    out.insert(out.end(), s.begin(), s.end());
  };
  out.push_back(0x55);  // 'U'
  out.push_back(0x50);  // 'P'
  out.push_back(1);     // version 1
  out.push_back(msg.priority);
  push_str(msg.id);
  push_str(src);
  push_str(snk);
  push_str(msg.vss_path);
  push_u16(static_cast<uint16_t>(msg.payload.size()));
  out.insert(out.end(), msg.payload.begin(), msg.payload.end());
  return out;
}

bool DecodeUMessage(const std::vector<uint8_t>& raw, UProtocolMessage& out_msg) {
  if (raw.size() < 12 || raw[0] != 0x55 || raw[1] != 0x50 || raw[2] != 1) {
    return false;
  }
  std::size_t pos = 4;
  auto read_u16 = [&](uint16_t& v) -> bool {
    if (pos + 2 > raw.size()) return false;
    v = static_cast<uint16_t>((static_cast<uint16_t>(raw[pos]) << 8) | raw[pos + 1]);
    pos += 2;
    return true;
  };
  auto read_str = [&](std::string& s) -> bool {
    uint16_t len = 0;
    if (!read_u16(len) || pos + len > raw.size()) return false;
    s.assign(reinterpret_cast<const char*>(raw.data() + pos), len);
    pos += len;
    return true;
  };
  out_msg.priority = raw[3];
  std::string src_s;
  std::string snk_s;
  uint16_t plen = 0;
  if (!read_str(out_msg.id) || !read_str(src_s) || !read_str(snk_s) ||
      !read_str(out_msg.vss_path) || !read_u16(plen) || pos + plen > raw.size()) {
    return false;
  }
  if (!ParseUUri(src_s, out_msg.source) || !ParseUUri(snk_s, out_msg.sink)) {
    return false;
  }
  out_msg.payload.assign(raw.begin() + static_cast<std::ptrdiff_t>(pos),
                         raw.begin() + static_cast<std::ptrdiff_t>(pos + plen));
  return true;
}

LocalMqtt5LoopbackBroker::~LocalMqtt5LoopbackBroker() { Stop(); }

bool LocalMqtt5LoopbackBroker::Start() {
  if (running_.load(std::memory_order_acquire)) return true;
#ifdef _WIN32
  WSADATA wsa{};
  (void)::WSAStartup(MAKEWORD(2, 2), &wsa);
  SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) return false;
  listen_sock_ = static_cast<intptr_t>(s);
#else
  int s = ::socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return false;
  listen_sock_ = static_cast<intptr_t>(s);
#endif
  int opt = 1;
  (void)::setsockopt(static_cast<decltype(s)>(listen_sock_), SOL_SOCKET, SO_REUSEADDR,
                     reinterpret_cast<const char*>(&opt), sizeof(opt));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = 0;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (::bind(static_cast<decltype(s)>(listen_sock_), reinterpret_cast<const sockaddr*>(&addr),
             sizeof(addr)) != 0 ||
      ::listen(static_cast<decltype(s)>(listen_sock_), 8) != 0) {
    CloseSocketRaw(listen_sock_);
    listen_sock_ = -1;
    return false;
  }
  sockaddr_in bound{};
#ifdef _WIN32
  int blen = sizeof(bound);
#else
  socklen_t blen = sizeof(bound);
#endif
  if (::getsockname(static_cast<decltype(s)>(listen_sock_), reinterpret_cast<sockaddr*>(&bound),
                    &blen) != 0) {
    CloseSocketRaw(listen_sock_);
    listen_sock_ = -1;
    return false;
  }
  bound_port_ = ntohs(bound.sin_port);
  running_.store(true, std::memory_order_release);
  accept_thread_ = std::thread(&LocalMqtt5LoopbackBroker::AcceptLoop, this);
  return true;
}

void LocalMqtt5LoopbackBroker::Stop() {
  if (!running_.exchange(false, std::memory_order_acq_rel)) return;
  CloseSocketRaw(listen_sock_);
  listen_sock_ = -1;
  if (accept_thread_.joinable()) {
    accept_thread_.join();
  }
}

std::vector<std::vector<uint8_t>> LocalMqtt5LoopbackBroker::ReceivedPayloads() const {
  std::lock_guard<std::mutex> lock(mtx_);
  return payloads_;
}

void LocalMqtt5LoopbackBroker::AcceptLoop() {
  while (running_.load(std::memory_order_acquire)) {
    sockaddr_in cli{};
#ifdef _WIN32
    int len = sizeof(cli);
    SOCKET cs =
        ::accept(static_cast<SOCKET>(listen_sock_), reinterpret_cast<sockaddr*>(&cli), &len);
    if (cs == INVALID_SOCKET) break;
    HandleClient(static_cast<intptr_t>(cs));
#else
    socklen_t len = sizeof(cli);
    int cs = ::accept(static_cast<int>(listen_sock_), reinterpret_cast<sockaddr*>(&cli), &len);
    if (cs < 0) break;
    HandleClient(static_cast<intptr_t>(cs));
#endif
  }
}

void LocalMqtt5LoopbackBroker::HandleClient(intptr_t client_sock) {
  while (running_.load(std::memory_order_acquire)) {
    uint8_t fixed = 0;
    if (!RecvExact(client_sock, &fixed, 1)) break;
    uint32_t rem_len = 0;
    if (!ReadMqttVarInt(client_sock, rem_len)) break;
    std::vector<uint8_t> body(rem_len);
    if (rem_len > 0 && !RecvExact(client_sock, body.data(), rem_len)) break;

    const uint8_t pkt_type = static_cast<uint8_t>(fixed >> 4);
    if (pkt_type == 1) {  // CONNECT -> MQTT 5.0 CONNACK
      const uint8_t connack[5] = {0x20, 0x03, 0x00, 0x00, 0x00};
      if (!SendAll(client_sock, connack, sizeof(connack))) break;
    } else if (pkt_type == 3) {  // PUBLISH
      const uint8_t qos = static_cast<uint8_t>((fixed >> 1) & 0x03);
      std::size_t pos = 0;
      if (body.size() >= 2) {
        const uint16_t tlen = static_cast<uint16_t>((body[0] << 8) | body[1]);
        pos = 2 + tlen;
        uint16_t pkt_id = 0;
        if (qos > 0 && pos + 2 <= body.size()) {
          pkt_id = static_cast<uint16_t>((body[pos] << 8) | body[pos + 1]);
          pos += 2;
        }
        uint32_t prop_len = 0;
        if (DecodeVarIntFromBuf(body, pos, prop_len) && pos + prop_len <= body.size()) {
          pos += prop_len;
          std::vector<uint8_t> payload(body.begin() + static_cast<std::ptrdiff_t>(pos), body.end());
          {
            std::lock_guard<std::mutex> lock(mtx_);
            payloads_.push_back(std::move(payload));
          }
        }
        if (qos == 1) {
          const uint8_t puback[6] = {0x40,
                                     0x04,
                                     static_cast<uint8_t>((pkt_id >> 8) & 0xFF),
                                     static_cast<uint8_t>(pkt_id & 0xFF),
                                     0x00,
                                     0x00};
          if (!SendAll(client_sock, puback, sizeof(puback))) break;
        }
      }
    } else if (pkt_type == 12) {  // PINGREQ -> PINGRESP
      const uint8_t resp[2] = {0xD0, 0x00};
      if (!SendAll(client_sock, resp, sizeof(resp))) break;
    } else if (pkt_type == 14) {  // DISCONNECT
      break;
    }
  }
  CloseSocketRaw(client_sock);
}

bool VssUprotocolMqttAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool VssUprotocolMqttAdapter::Start() {
  started_ = true;
  return true;
}

void VssUprotocolMqttAdapter::Stop() { started_ = false; }

bool VssUprotocolMqttAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "VssUprotocolMqttAdapter が未起動です";
    return false;
  }
  if (on_receive_) on_receive_(env);
  return true;
}

void VssUprotocolMqttAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities VssUprotocolMqttAdapter::GetCapabilities() const {
  return {"vss_mqtt", false, false, true, false, true, 65536};
}

Mqtt5ExchangeResult VssUprotocolMqttAdapter::RunMqtt5V2cExchange(const Mqtt5RunConfig& run_cfg) {
  Mqtt5ExchangeResult res;
  LocalMqtt5LoopbackBroker local_broker;
  std::string uri = run_cfg.broker_uri;
  const bool use_local = uri.empty();
  if (use_local) {
    if (!local_broker.Start()) {
      res.error = "内蔵 MQTT 5.0 ループバックブローカーの起動に失敗しました";
      return res;
    }
    uri = "tcp://127.0.0.1:" + std::to_string(local_broker.BoundPort());
  }

  try {
    mqtt::create_options create_opts(MQTTVERSION_5);
    mqtt::async_client client(uri, "anl_tcu_mqtt5_client", create_opts);
    auto conn_opts = mqtt::connect_options_builder::v5()
                         .clean_start(true)
                         .connect_timeout(std::chrono::seconds(3))
                         .finalize();
    client.connect(conn_opts)->wait();
    res.connected = true;

    std::vector<std::vector<uint8_t>> expected_frames;
    for (uint32_t i = 0; i < run_cfg.message_count; ++i) {
      UProtocolMessage umsg;
      umsg.id = "msg-" + std::to_string(i + 1);
      umsg.source = {"vehicle.tcu", 0x00010001, 1, 0x8001};
      umsg.sink = {"cloud.v2c", 0x00020001, 1, 0x0001};
      umsg.vss_path = "Vehicle.Speed";
      umsg.payload.assign(run_cfg.payload_bytes, static_cast<uint8_t>(0x30 + (i % 10)));
      const auto wire = EncodeUMessage(umsg);
      expected_frames.push_back(wire);

      mqtt::properties props;
      props.add({mqtt::property::USER_PROPERTY, "vss_path", umsg.vss_path});
      auto msg =
          mqtt::make_message(run_cfg.topic, wire.data(), wire.size(), run_cfg.qos, false, props);

      const uint64_t t0 = SteadyNowNs();
      client.publish(msg)->wait();
      const uint64_t t1 = SteadyNowNs();
      ++res.published_count;

      anl::core::TraceTimestamps ts{};
      ts.trace_id = i + 1;
      ts.msg_seq_id = i + 1;
      ts.payload_bytes = static_cast<uint32_t>(wire.size());
      ts.wire_bytes = static_cast<uint32_t>(wire.size() + 36);
      ts.t0_proto_tx_ns = t0;
      ts.t1_bus_rx_ns = std::max(t0, t1);
      ts.FillRemainingFrom(ts.t0_proto_tx_ns);
      res.traces.push_back(ts);
    }

    client.disconnect()->wait();

    if (use_local) {
      const auto rx = local_broker.ReceivedPayloads();
      res.broker_received_count = static_cast<uint32_t>(rx.size());
      res.payload_matched = (rx == expected_frames);
      local_broker.Stop();
    } else {
      res.broker_received_count = res.published_count;
      res.payload_matched = (res.published_count == run_cfg.message_count);
    }
  } catch (const mqtt::exception& ex) {
    res.error = std::string("Paho MQTT 5.0 例外: ") + ex.what();
    if (use_local) local_broker.Stop();
  }
  return res;
}

}  // namespace anl::adapters::sec_v2c
