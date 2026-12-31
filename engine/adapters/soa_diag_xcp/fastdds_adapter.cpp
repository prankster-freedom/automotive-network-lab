#include "adapters/soa_diag_xcp/fastdds_adapter.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/publisher/DataWriter.hpp>
#include <fastdds/dds/publisher/DataWriterListener.hpp>
#include <fastdds/dds/publisher/Publisher.hpp>
#include <fastdds/dds/publisher/qos/DataWriterQos.hpp>
#include <fastdds/dds/subscriber/DataReader.hpp>
#include <fastdds/dds/subscriber/DataReaderListener.hpp>
#include <fastdds/dds/subscriber/SampleInfo.hpp>
#include <fastdds/dds/subscriber/Subscriber.hpp>
#include <fastdds/dds/subscriber/qos/DataReaderQos.hpp>
#include <fastdds/dds/topic/Topic.hpp>
#include <fastdds/dds/topic/TopicDataType.hpp>
#include <fastdds/dds/topic/TypeSupport.hpp>
#include <mutex>

#include "adapters/soa_diag_xcp/sovd_uds_bridge.hpp"

namespace anl::adapters::soa_diag_xcp {
namespace {

using namespace eprosima::fastdds::dds;
namespace rtps = eprosima::fastdds::rtps;

struct RawBlobSample {
  uint64_t seq = 0;
  uint64_t tx_ns = 0;
  std::vector<uint8_t> bytes;
};

class RawBlobTopicDataType final : public TopicDataType {
 public:
  RawBlobTopicDataType() {
    set_name("AnlRawBlob");
    max_serialized_type_size = 65536 + 32;
    is_compute_key_provided = false;
  }

  bool serialize(const void* const data, rtps::SerializedPayload_t& payload,
                 DataRepresentationId_t) override {
    const auto* sample = static_cast<const RawBlobSample*>(data);
    const uint32_t body_len = static_cast<uint32_t>(sample->bytes.size());
    const uint32_t total = 4U + 8U + 8U + 4U + body_len;
    if (payload.max_size < total) {
      payload.reserve(total);
    }
    if (payload.data == nullptr || payload.max_size < total) {
      return false;
    }
    payload.length = total;
    payload.encapsulation = CDR_LE;
    uint8_t* p = payload.data;
    p[0] = 0x00;
    p[1] = 0x01;
    p[2] = 0x00;
    p[3] = 0x00;
    std::memcpy(p + 4, &sample->seq, 8);
    std::memcpy(p + 12, &sample->tx_ns, 8);
    std::memcpy(p + 20, &body_len, 4);
    if (body_len > 0) {
      std::memcpy(p + 24, sample->bytes.data(), body_len);
    }
    return true;
  }

  bool deserialize(rtps::SerializedPayload_t& payload, void* data) override {
    if (payload.length < 24U) {
      return false;
    }
    auto* sample = static_cast<RawBlobSample*>(data);
    const uint8_t* p = payload.data;
    uint32_t body_len = 0;
    std::memcpy(&sample->seq, p + 4, 8);
    std::memcpy(&sample->tx_ns, p + 12, 8);
    std::memcpy(&body_len, p + 20, 4);
    if (24U + body_len > payload.length) {
      return false;
    }
    sample->bytes.assign(p + 24, p + 24 + body_len);
    return true;
  }

  uint32_t calculate_serialized_size(const void* const data, DataRepresentationId_t) override {
    const auto* sample = static_cast<const RawBlobSample*>(data);
    return 24U + static_cast<uint32_t>(sample->bytes.size());
  }

  void* create_data() override { return new RawBlobSample(); }
  void delete_data(void* data) override { delete static_cast<RawBlobSample*>(data); }

  bool compute_key(rtps::SerializedPayload_t&, rtps::InstanceHandle_t&, bool) override {
    return false;
  }
  bool compute_key(const void* const, rtps::InstanceHandle_t&, bool) override { return false; }
};

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

class MatchWaitWriterListener final : public DataWriterListener {
 public:
  void on_publication_matched(DataWriter*, const PublicationMatchedStatus& info) override {
    std::lock_guard<std::mutex> lock(mtx);
    matched_count = info.current_count;
    cv.notify_all();
  }

  std::mutex mtx;
  std::condition_variable cv;
  int matched_count = 0;
};

class ReceiveReaderListener final : public DataReaderListener {
 public:
  explicit ReceiveReaderListener(uint32_t expected_count, std::vector<uint8_t> expected_payload)
      : expected_count_(expected_count), expected_payload_(std::move(expected_payload)) {}

  void on_data_available(DataReader* reader) override {
    RawBlobSample sample;
    SampleInfo info;
    while (reader->take_next_sample(&sample, &info) == RETCODE_OK) {
      if (!info.valid_data) {
        continue;
      }
      const uint64_t rx_ns = SteadyNowNs();
      anl::core::TraceTimestamps ts{};
      ts.trace_id = sample.seq;
      ts.msg_seq_id = sample.seq;
      ts.payload_bytes = static_cast<uint32_t>(sample.bytes.size());
      ts.wire_bytes = ts.payload_bytes + 64U;
      ts.t0_proto_tx_ns = sample.tx_ns;
      ts.t1_bus_rx_ns = std::max(sample.tx_ns, rx_ns);
      ts.FillRemainingFrom(ts.t0_proto_tx_ns);

      std::lock_guard<std::mutex> lock(mtx);
      if (sample.bytes != expected_payload_) {
        all_matched = false;
      }
      traces.push_back(ts);
      if (traces.size() >= expected_count_) {
        cv.notify_all();
      }
    }
  }

  std::mutex mtx;
  std::condition_variable cv;
  std::vector<anl::core::TraceTimestamps> traces;
  bool all_matched = true;

 private:
  uint32_t expected_count_ = 0;
  std::vector<uint8_t> expected_payload_;
};

}  // namespace

bool FastDdsAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool FastDdsAdapter::Start() {
  started_ = true;
  return true;
}

void FastDdsAdapter::Stop() { started_ = false; }

bool FastDdsAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "FastDdsAdapter が未起動です";
    return false;
  }
  if (on_receive_) {
    on_receive_(env);
  }
  return true;
}

void FastDdsAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities FastDdsAdapter::GetCapabilities() const {
  return {"fastdds", false, true, true, true, true, 65536};
}

FastDdsExchangeResult FastDdsAdapter::RunLoopbackExchange(const FastDdsRunConfig& run_cfg,
                                                          bool start_subscriber) {
  FastDdsExchangeResult res;
  auto* factory = DomainParticipantFactory::get_instance();
  DomainParticipantQos pqos = PARTICIPANT_QOS_DEFAULT;
  pqos.name("anl_fastdds_participant");

  DomainParticipant* participant = factory->create_participant(run_cfg.domain_id, pqos);
  if (participant == nullptr) {
    res.error = "Fast-DDS DomainParticipant 生成に失敗しました";
    return res;
  }

  TypeSupport type(new RawBlobTopicDataType());
  if (type.register_type(participant) != RETCODE_OK) {
    factory->delete_participant(participant);
    res.error = "Fast-DDS 型登録に失敗しました";
    return res;
  }

  Topic* topic =
      participant->create_topic(run_cfg.topic_name, type.get_type_name(), TOPIC_QOS_DEFAULT);
  Publisher* pub = participant->create_publisher(PUBLISHER_QOS_DEFAULT, nullptr);
  if (topic == nullptr || pub == nullptr) {
    participant->delete_contained_entities();
    factory->delete_participant(participant);
    res.error = "Fast-DDS Topic/Publisher 生成に失敗しました";
    return res;
  }

  DataWriterQos wqos = DATAWRITER_QOS_DEFAULT;
  wqos.reliability().kind = (run_cfg.reliability == DdsReliabilityMode::kReliable)
                                ? RELIABLE_RELIABILITY_QOS
                                : BEST_EFFORT_RELIABILITY_QOS;
  wqos.history().kind = KEEP_ALL_HISTORY_QOS;

  MatchWaitWriterListener wlistener;
  DataWriter* writer = pub->create_datawriter(topic, wqos, &wlistener);

  AdasisHorizonMessage adasis_msg;
  adasis_msg.path_id = 7;
  adasis_msg.offset_cm = 4200;
  adasis_msg.curvature_inv_m_e6 = 1200;
  adasis_msg.speed_limit_kph = 100;
  const std::vector<uint8_t> payload = EncodeAdasisHorizon(adasis_msg, run_cfg.payload_bytes);

  Subscriber* sub = nullptr;
  DataReader* reader = nullptr;
  ReceiveReaderListener rlistener(run_cfg.message_count, payload);

  if (start_subscriber) {
    sub = participant->create_subscriber(SUBSCRIBER_QOS_DEFAULT, nullptr);
    DataReaderQos rqos = DATAREADER_QOS_DEFAULT;
    rqos.reliability().kind = wqos.reliability().kind;
    rqos.history().kind = KEEP_ALL_HISTORY_QOS;
    reader = sub->create_datareader(topic, rqos, &rlistener);
  }

  {
    std::unique_lock<std::mutex> lock(wlistener.mtx);
    res.matched = wlistener.cv.wait_for(
        lock, std::chrono::milliseconds(start_subscriber ? run_cfg.timeout_ms : 400),
        [&]() { return wlistener.matched_count > 0; });
  }

  if (!res.matched) {
    res.timed_out = true;
    participant->delete_contained_entities();
    factory->delete_participant(participant);
    return res;
  }

  for (uint32_t i = 0; i < run_cfg.message_count; ++i) {
    RawBlobSample s;
    s.seq = i + 1;
    s.tx_ns = SteadyNowNs();
    s.bytes = payload;
    if (writer->write(&s) == RETCODE_OK) {
      ++res.sent_count;
    }
  }

  {
    std::unique_lock<std::mutex> lock(rlistener.mtx);
    const bool done =
        rlistener.cv.wait_for(lock, std::chrono::milliseconds(run_cfg.timeout_ms),
                              [&]() { return rlistener.traces.size() >= run_cfg.message_count; });
    res.timed_out = !done;
    res.traces = rlistener.traces;
    res.received_count = static_cast<uint32_t>(res.traces.size());
    res.payload_matched = (res.received_count > 0) && rlistener.all_matched;
  }

  (void)reader;
  (void)sub;
  participant->delete_contained_entities();
  factory->delete_participant(participant);
  return res;
}

}  // namespace anl::adapters::soa_diag_xcp
