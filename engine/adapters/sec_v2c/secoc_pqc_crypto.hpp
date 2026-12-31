#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace anl::adapters::sec_v2c {

enum class CanAuthMode : uint8_t {
  kSecOc = 0,   // AUTOSAR SecOC (Freshness + 24〜64 bit Truncated AES-128-CMAC)
  kCanSec = 1,  // CAN XL L2 CANsec (32 B 拡張セキュリティヘッダ・認証タグ模擬)
};

struct SecOcConfig {
  std::array<uint8_t, 16> key{};
  uint16_t data_id = 0x1234;
  uint8_t freshness_trunc_bytes = 2;  // 1〜8 B
  uint8_t mac_trunc_bytes = 4;        // 3〜16 B（既定 32 bit）
  CanAuthMode mode = CanAuthMode::kSecOc;
};

struct SecOcAuthResult {
  bool ok = false;
  std::vector<uint8_t> secured_pdu;
  uint32_t auth_overhead_bytes = 0;
  double compute_us = 0.0;
  std::string error;
};

struct SecOcVerifyResult {
  bool authentic = false;
  bool replay_detected = false;
  bool mac_mismatch = false;
  uint64_t extracted_freshness = 0;
  std::vector<uint8_t> payload;
  double verify_us = 0.0;
  std::string error;
};

// OpenSSL 3.5.10 LTS による AUTOSAR SecOC (AES-128-CMAC) クリーンルーム実装（ARC-PROTO-003）。
class SecOcAuthenticator {
 public:
  [[nodiscard]] static SecOcAuthResult Authenticate(const SecOcConfig& cfg,
                                                    std::span<const uint8_t> payload,
                                                    uint64_t freshness_value);

  [[nodiscard]] static SecOcVerifyResult Verify(const SecOcConfig& cfg,
                                                std::span<const uint8_t> secured_pdu,
                                                uint64_t last_accepted_freshness);
};

enum class PqcSigAlgorithm : uint8_t {
  kEcdsaP256 = 0,  // 古典 ECDSA P-256 (DER ~70 B / Raw 64 B)
  kMlDsa44 = 1,    // NIST FIPS 204 ML-DSA-44 (2,420 B 署名)
};

struct PqcSigBenchmarkResult {
  bool ok = false;
  std::string algorithm_name;
  std::size_t public_key_bytes = 0;
  std::size_t signature_bytes = 0;
  uint32_t docan_classic_frames = 0;  // 7 B/frame 換算の ISO-TP 分割数
  uint32_t docan_fd_frames = 0;       // 62 B/frame 換算の ISO-TP FD 分割数
  double keygen_us = 0.0;
  double sign_us = 0.0;
  double verify_us = 0.0;
  bool verified = false;
  std::string error;
};

struct Tls13HandshakeResult {
  bool ok = false;
  bool hybrid_pqc = false;
  std::string negotiated_group;
  std::string cipher_name;
  uint64_t client_to_server_bytes = 0;
  uint64_t server_to_client_bytes = 0;
  double handshake_us = 0.0;
  bool app_data_matched = false;
  std::string error;
};

// ECDSA P-256 vs ML-DSA-44 の実鍵生成・署名・検証・DoCAN 分割フレーム数比較（NFR-009）。
[[nodiscard]] PqcSigBenchmarkResult RunPqcSignatureBenchmark(PqcSigAlgorithm alg,
                                                             std::span<const uint8_t> message);

// TLS 1.3 古典 (X25519) vs ハイブリッド PQC (X25519MLKEM768) 実ハンドシェイク比較（NFR-009）。
[[nodiscard]] Tls13HandshakeResult RunTls13PqcHandshake(bool use_hybrid_pqc);

}  // namespace anl::adapters::sec_v2c
