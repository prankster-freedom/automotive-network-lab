#include "transport/pcapng_writer.hpp"

#include <cstring>

namespace anl::transport {
namespace {

constexpr uint32_t kBlockTypeShb = 0x0A0D0D0AU;
constexpr uint32_t kBlockTypeIdb = 0x00000001U;
constexpr uint32_t kBlockTypeEpb = 0x00000006U;
constexpr uint32_t kByteOrderMagic = 0x1A2B3C4DU;
constexpr uint16_t kOptEndOfOpt = 0;
constexpr uint16_t kOptComment = 1;
constexpr uint16_t kOptIfTsResol = 9;
constexpr uint32_t kCanEffFlag = 0x80000000U;
constexpr uint32_t kCanRtrFlag = 0x40000000U;
constexpr uint32_t kCanFdBrs = 0x01U;
constexpr uint32_t kCanFdEsi = 0x02U;
constexpr uint32_t kCanFdFlag = 0x04U;
constexpr uint32_t kCanXlFlag = 0x80U;
constexpr uint32_t kCanXlSec = 0x01U;

template <typename T>
void AppendLe(std::vector<uint8_t>& buf, T value) {
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    buf.push_back(static_cast<uint8_t>((static_cast<uint64_t>(value) >> (i * 8U)) & 0xFFU));
  }
}

template <typename T>
void AppendBe(std::vector<uint8_t>& buf, T value) {
  for (std::size_t i = sizeof(T); i > 0; --i) {
    buf.push_back(static_cast<uint8_t>((static_cast<uint64_t>(value) >> ((i - 1U) * 8U)) & 0xFFU));
  }
}

template <typename T>
T ReadLe(const uint8_t* ptr) {
  uint64_t val = 0;
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    val |= static_cast<uint64_t>(ptr[i]) << (i * 8U);
  }
  return static_cast<T>(val);
}

template <typename T>
T ReadBe(const uint8_t* ptr) {
  uint64_t val = 0;
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    val = (val << 8U) | static_cast<uint64_t>(ptr[i]);
  }
  return static_cast<T>(val);
}

void AppendPadding4(std::vector<uint8_t>& buf) {
  while ((buf.size() % 4U) != 0) {
    buf.push_back(0);
  }
}

void WriteBlock(std::ofstream& file, uint32_t block_type, const std::vector<uint8_t>& body) {
  const uint32_t total_len = static_cast<uint32_t>(12U + body.size());
  std::vector<uint8_t> out;
  out.reserve(total_len);
  AppendLe<uint32_t>(out, block_type);
  AppendLe<uint32_t>(out, total_len);
  out.insert(out.end(), body.begin(), body.end());
  AppendLe<uint32_t>(out, total_len);
  file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

std::vector<uint8_t> EncodeSocketCanPayload(const CanFrame& frame) {
  std::vector<uint8_t> pkt;
  if (frame.format == CanFormat::kXl) {
    const uint32_t prio_and_vcid =
        (frame.can_id & 0x7FFU) | (static_cast<uint32_t>(frame.vcid) << 16U);
    AppendBe<uint32_t>(pkt, prio_and_vcid);
    uint8_t flags = static_cast<uint8_t>(kCanXlFlag);
    if (frame.sec) flags = static_cast<uint8_t>(flags | kCanXlSec);
    pkt.push_back(flags);
    pkt.push_back(frame.sdt);
    AppendBe<uint16_t>(pkt, frame.length);
    AppendBe<uint32_t>(pkt, frame.acceptance_field);
  } else {
    uint32_t id_field =
        frame.is_extended_id ? (frame.can_id & 0x1FFFFFFFU) | kCanEffFlag : (frame.can_id & 0x7FFU);
    if (frame.is_remote_request) id_field |= kCanRtrFlag;
    AppendBe<uint32_t>(pkt, id_field);
    pkt.push_back(static_cast<uint8_t>(frame.length));
    uint8_t fd_flags = 0;
    if (frame.format == CanFormat::kFd) {
      fd_flags = static_cast<uint8_t>(kCanFdFlag);
      if (frame.brs) fd_flags = static_cast<uint8_t>(fd_flags | kCanFdBrs);
      if (frame.esi) fd_flags = static_cast<uint8_t>(fd_flags | kCanFdEsi);
    }
    pkt.push_back(fd_flags);
    pkt.push_back(0);
    pkt.push_back(0);
  }
  const auto* raw = reinterpret_cast<const uint8_t*>(frame.data.data());
  pkt.insert(pkt.end(), raw, raw + frame.length);
  return pkt;
}

bool DecodeSocketCanPayload(const uint8_t* data, std::size_t len, CanFrame& frame) {
  if (len < 8) {
    return false;
  }
  const uint8_t byte4 = data[4];
  const uint8_t byte5 = data[5];
  if ((byte4 & kCanXlFlag) != 0 && len >= 12) {
    frame.format = CanFormat::kXl;
    const uint32_t prio_vcid = ReadBe<uint32_t>(data);
    frame.can_id = prio_vcid & 0x7FFU;
    frame.vcid = static_cast<uint8_t>((prio_vcid >> 16U) & 0xFFU);
    frame.sec = (byte4 & kCanXlSec) != 0;
    frame.sdt = byte5;
    frame.length = ReadBe<uint16_t>(data + 6);
    frame.acceptance_field = ReadBe<uint32_t>(data + 8);
    if (12U + frame.length > len || frame.length > kCanXlMaxPayload) return false;
    std::memcpy(frame.data.data(), data + 12, frame.length);
    return true;
  }
  const uint32_t id_field = ReadBe<uint32_t>(data);
  frame.is_extended_id = (id_field & kCanEffFlag) != 0;
  frame.is_remote_request = (id_field & kCanRtrFlag) != 0;
  frame.can_id = id_field & (frame.is_extended_id ? 0x1FFFFFFFU : 0x7FFU);
  frame.length = byte4;
  if ((byte5 & kCanFdFlag) != 0) {
    frame.format = CanFormat::kFd;
    frame.brs = (byte5 & kCanFdBrs) != 0;
    frame.esi = (byte5 & kCanFdEsi) != 0;
  } else {
    frame.format = CanFormat::kClassic;
  }
  if (8U + frame.length > len || frame.length > kCanFdMaxPayload) return false;
  std::memcpy(frame.data.data(), data + 8, frame.length);
  return true;
}

}  // namespace

PcapngCanWriter::~PcapngCanWriter() { Close(); }

bool PcapngCanWriter::Open(const std::string& path) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (file_.is_open()) {
    file_.close();
  }
  file_.open(path, std::ios::binary | std::ios::trunc);
  if (!file_.is_open()) {
    return false;
  }
  WriteSectionHeader();
  WriteInterfaceDescription();
  file_.flush();
  return file_.good();
}

void PcapngCanWriter::WriteSectionHeader() {
  std::vector<uint8_t> body;
  AppendLe<uint32_t>(body, kByteOrderMagic);
  AppendLe<uint16_t>(body, 1);
  AppendLe<uint16_t>(body, 0);
  AppendLe<uint64_t>(body, 0xFFFFFFFFFFFFFFFFULL);
  WriteBlock(file_, kBlockTypeShb, body);
}

void PcapngCanWriter::WriteInterfaceDescription() {
  std::vector<uint8_t> body;
  AppendLe<uint16_t>(body, kLinkTypeCanSocketCan);
  AppendLe<uint16_t>(body, 0);
  AppendLe<uint32_t>(body, 65535);
  // if_tsresol = 9（10^-9 秒 = ナノ秒分解能）
  AppendLe<uint16_t>(body, kOptIfTsResol);
  AppendLe<uint16_t>(body, 1);
  body.push_back(9);
  AppendPadding4(body);
  AppendLe<uint16_t>(body, kOptEndOfOpt);
  AppendLe<uint16_t>(body, 0);
  WriteBlock(file_, kBlockTypeIdb, body);
}

bool PcapngCanWriter::WriteFrame(const CanFrame& frame, uint64_t timestamp_ns,
                                 uint32_t interface_id) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!file_.is_open()) {
    return false;
  }
  const std::vector<uint8_t> pkt = EncodeSocketCanPayload(frame);
  std::vector<uint8_t> body;
  AppendLe<uint32_t>(body, interface_id);
  AppendLe<uint32_t>(body, static_cast<uint32_t>(timestamp_ns >> 32U));
  AppendLe<uint32_t>(body, static_cast<uint32_t>(timestamp_ns & 0xFFFFFFFFULL));
  AppendLe<uint32_t>(body, static_cast<uint32_t>(pkt.size()));
  AppendLe<uint32_t>(body, static_cast<uint32_t>(pkt.size()));
  body.insert(body.end(), pkt.begin(), pkt.end());
  AppendPadding4(body);

  if (frame.timestamps.trace_id != 0) {
    const std::string comment = "trace_id=" + std::to_string(frame.timestamps.trace_id);
    AppendLe<uint16_t>(body, kOptComment);
    AppendLe<uint16_t>(body, static_cast<uint16_t>(comment.size()));
    body.insert(body.end(), comment.begin(), comment.end());
    AppendPadding4(body);
    AppendLe<uint16_t>(body, kOptEndOfOpt);
    AppendLe<uint16_t>(body, 0);
  }
  WriteBlock(file_, kBlockTypeEpb, body);
  return file_.good();
}

void PcapngCanWriter::Close() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (file_.is_open()) {
    file_.flush();
    file_.close();
  }
}

bool ReadPcapngCanRecords(const std::string& path, std::vector<PcapngCanRecord>& out_records) {
  out_records.clear();
  std::ifstream file(path, std::ios::binary);
  if (!file.is_open()) return false;
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  bool saw_shb = false;
  bool saw_idb = false;
  std::size_t pos = 0;
  while (pos + 12 <= bytes.size()) {
    const uint32_t btype = ReadLe<uint32_t>(bytes.data() + pos);
    const uint32_t blen = ReadLe<uint32_t>(bytes.data() + pos + 4);
    if (blen < 12 || (blen % 4U) != 0 || pos + blen > bytes.size()) return false;
    if (ReadLe<uint32_t>(bytes.data() + pos + blen - 4) != blen) return false;
    const uint8_t* body = bytes.data() + pos + 8;
    const std::size_t body_len = blen - 12;
    if (btype == kBlockTypeShb && body_len >= 16 && ReadLe<uint32_t>(body) == kByteOrderMagic) {
      saw_shb = true;
    } else if (btype == kBlockTypeIdb && body_len >= 8 &&
               ReadLe<uint16_t>(body) == kLinkTypeCanSocketCan) {
      saw_idb = true;
    } else if (btype == kBlockTypeEpb && body_len >= 20) {
      PcapngCanRecord rec;
      rec.interface_id = ReadLe<uint32_t>(body);
      const uint64_t ts_hi = ReadLe<uint32_t>(body + 4);
      const uint64_t ts_lo = ReadLe<uint32_t>(body + 8);
      rec.timestamp_ns = (ts_hi << 32U) | ts_lo;
      const uint32_t cap_len = ReadLe<uint32_t>(body + 12);
      if (20U + cap_len > body_len || !DecodeSocketCanPayload(body + 20, cap_len, rec.frame)) {
        return false;
      }
      const std::size_t opt_start = 20U + ((cap_len + 3U) & ~3U);
      std::size_t opos = opt_start;
      while (opos + 4 <= body_len) {
        const uint16_t code = ReadLe<uint16_t>(body + opos);
        const uint16_t olen = ReadLe<uint16_t>(body + opos + 2);
        opos += 4;
        if (code == kOptEndOfOpt || opos + olen > body_len) break;
        if (code == kOptComment) {
          rec.comment.assign(reinterpret_cast<const char*>(body + opos), olen);
        }
        opos += (olen + 3U) & ~3U;
      }
      out_records.push_back(std::move(rec));
    }
    pos += blen;
  }
  return saw_shb && saw_idb;
}

}  // namespace anl::transport
