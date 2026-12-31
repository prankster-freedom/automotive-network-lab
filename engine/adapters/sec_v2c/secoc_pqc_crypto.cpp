#include "adapters/sec_v2c/secoc_pqc_crypto.hpp"

#include <openssl/bio.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/params.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>

namespace anl::adapters::sec_v2c {
namespace {

using SteadyClock = std::chrono::steady_clock;

double ElapsedUs(SteadyClock::time_point start) {
  return std::chrono::duration<double, std::micro>(SteadyClock::now() - start).count();
}

std::string LastOpenSslError() {
  const unsigned long err = ERR_get_error();
  if (err == 0) return "unknown openssl error";
  char buf[256] = {};
  ERR_error_string_n(err, buf, sizeof(buf));
  return std::string(buf);
}

bool ComputeAes128Cmac(const std::array<uint8_t, 16>& key, std::span<const uint8_t> input,
                       std::array<uint8_t, 16>& out_mac, std::string& out_err) {
  EVP_MAC* mac = EVP_MAC_fetch(nullptr, "CMAC", nullptr);
  if (mac == nullptr) {
    out_err = "EVP_MAC_fetch(CMAC) 失敗: " + LastOpenSslError();
    return false;
  }
  EVP_MAC_CTX* ctx = EVP_MAC_CTX_new(mac);
  EVP_MAC_free(mac);
  if (ctx == nullptr) {
    out_err = "EVP_MAC_CTX_new 失敗";
    return false;
  }
  char cipher_name[] = "AES-128-CBC";
  OSSL_PARAM params[2];
  params[0] = OSSL_PARAM_construct_utf8_string(OSSL_MAC_PARAM_CIPHER, cipher_name, 0);
  params[1] = OSSL_PARAM_construct_end();

  std::size_t out_len = 0;
  bool ok = (EVP_MAC_init(ctx, key.data(), key.size(), params) == 1) &&
            (EVP_MAC_update(ctx, input.data(), input.size()) == 1) &&
            (EVP_MAC_final(ctx, out_mac.data(), &out_len, out_mac.size()) == 1) && (out_len == 16);
  if (!ok) {
    out_err = "AES-128-CMAC 計算失敗: " + LastOpenSslError();
  }
  EVP_MAC_CTX_free(ctx);
  return ok;
}

std::vector<uint8_t> BuildSecOcMacInput(uint16_t data_id, std::span<const uint8_t> payload,
                                        uint64_t freshness) {
  std::vector<uint8_t> buf;
  buf.reserve(2 + payload.size() + 8);
  buf.push_back(static_cast<uint8_t>((data_id >> 8) & 0xFF));
  buf.push_back(static_cast<uint8_t>(data_id & 0xFF));
  buf.insert(buf.end(), payload.begin(), payload.end());
  for (int i = 7; i >= 0; --i) {
    buf.push_back(static_cast<uint8_t>((freshness >> (i * 8)) & 0xFF));
  }
  return buf;
}

uint32_t ComputeIsoTpFrames(std::size_t payload_bytes, std::size_t max_frame_data) {
  if (payload_bytes <= max_frame_data - 1) return 1;
  const std::size_t first_chunk = max_frame_data - 2;
  const std::size_t rem = (payload_bytes > first_chunk) ? (payload_bytes - first_chunk) : 0;
  const std::size_t cf_chunk = max_frame_data - 1;
  return static_cast<uint32_t>(1 + (rem + cf_chunk - 1) / cf_chunk);
}

bool GenerateSelfSignedCert(EVP_PKEY** out_key, X509** out_cert, std::string& out_err) {
  EVP_PKEY* pkey = EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256");
  if (pkey == nullptr) {
    out_err = "TLS 証明書鍵生成失敗: " + LastOpenSslError();
    return false;
  }
  X509* x509 = X509_new();
  if (x509 == nullptr) {
    EVP_PKEY_free(pkey);
    out_err = "X509_new 失敗";
    return false;
  }
  X509_set_version(x509, 2);
  ASN1_INTEGER_set(X509_get_serialNumber(x509), 1);
  X509_gmtime_adj(X509_get_notBefore(x509), -60);
  X509_gmtime_adj(X509_get_notAfter(x509), 86400L * 365L);
  X509_set_pubkey(x509, pkey);
  X509_NAME* name = X509_get_subject_name(x509);
  X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                             reinterpret_cast<const unsigned char*>("anl.local"), -1, -1, 0);
  X509_set_issuer_name(x509, name);
  if (X509_sign(x509, pkey, EVP_sha256()) == 0) {
    X509_free(x509);
    EVP_PKEY_free(pkey);
    out_err = "X509_sign 失敗: " + LastOpenSslError();
    return false;
  }
  *out_key = pkey;
  *out_cert = x509;
  return true;
}

}  // namespace

SecOcAuthResult SecOcAuthenticator::Authenticate(const SecOcConfig& cfg,
                                                 std::span<const uint8_t> payload,
                                                 uint64_t freshness_value) {
  SecOcAuthResult res;
  const auto t0 = SteadyClock::now();
  const uint8_t fv_len = std::clamp<uint8_t>(cfg.freshness_trunc_bytes, 1, 8);
  const uint8_t mac_len =
      (cfg.mode == CanAuthMode::kCanSec) ? 16 : std::clamp<uint8_t>(cfg.mac_trunc_bytes, 3, 16);

  const auto mac_in = BuildSecOcMacInput(cfg.data_id, payload, freshness_value);
  std::array<uint8_t, 16> full_mac{};
  if (!ComputeAes128Cmac(cfg.key, mac_in, full_mac, res.error)) {
    return res;
  }

  const uint32_t cansec_hdr = (cfg.mode == CanAuthMode::kCanSec) ? 16U : 0U;
  res.auth_overhead_bytes = cansec_hdr + fv_len + mac_len;
  res.secured_pdu.reserve(cansec_hdr + payload.size() + fv_len + mac_len);

  if (cansec_hdr > 0) {
    // CANsec L2 拡張ヘッダ（16 B: プロトコル識別・SC・SCI 模擬）
    res.secured_pdu.push_back(0xC5);
    res.secured_pdu.push_back(0x01);
    res.secured_pdu.push_back(static_cast<uint8_t>((cfg.data_id >> 8) & 0xFF));
    res.secured_pdu.push_back(static_cast<uint8_t>(cfg.data_id & 0xFF));
    for (int i = 0; i < 12; ++i) {
      res.secured_pdu.push_back(0x00);
    }
  }
  res.secured_pdu.insert(res.secured_pdu.end(), payload.begin(), payload.end());
  for (int i = fv_len - 1; i >= 0; --i) {
    res.secured_pdu.push_back(static_cast<uint8_t>((freshness_value >> (i * 8)) & 0xFF));
  }
  res.secured_pdu.insert(res.secured_pdu.end(), full_mac.begin(), full_mac.begin() + mac_len);
  res.compute_us = ElapsedUs(t0);
  res.ok = true;
  return res;
}

SecOcVerifyResult SecOcAuthenticator::Verify(const SecOcConfig& cfg,
                                             std::span<const uint8_t> secured_pdu,
                                             uint64_t last_accepted_freshness) {
  SecOcVerifyResult res;
  const auto t0 = SteadyClock::now();
  const uint8_t fv_len = std::clamp<uint8_t>(cfg.freshness_trunc_bytes, 1, 8);
  const uint8_t mac_len =
      (cfg.mode == CanAuthMode::kCanSec) ? 16 : std::clamp<uint8_t>(cfg.mac_trunc_bytes, 3, 16);
  const std::size_t cansec_hdr = (cfg.mode == CanAuthMode::kCanSec) ? 16U : 0U;

  if (secured_pdu.size() <= cansec_hdr + fv_len + mac_len) {
    res.error = "Secured PDU 長が不足しています";
    return res;
  }

  const std::size_t payload_len = secured_pdu.size() - cansec_hdr - fv_len - mac_len;
  const auto payload_span = secured_pdu.subspan(cansec_hdr, payload_len);
  const auto fv_span = secured_pdu.subspan(cansec_hdr + payload_len, fv_len);
  const auto mac_span = secured_pdu.subspan(cansec_hdr + payload_len + fv_len, mac_len);

  uint64_t fv = 0;
  for (uint8_t b : fv_span) {
    fv = (fv << 8) | b;
  }
  res.extracted_freshness = fv;

  if (fv <= last_accepted_freshness) {
    res.replay_detected = true;
    res.verify_us = ElapsedUs(t0);
    res.error = "Freshness Value 逆行/リプレイ検出";
    return res;
  }

  const auto mac_in = BuildSecOcMacInput(cfg.data_id, payload_span, fv);
  std::array<uint8_t, 16> expected_mac{};
  if (!ComputeAes128Cmac(cfg.key, mac_in, expected_mac, res.error)) {
    return res;
  }
  if (CRYPTO_memcmp(expected_mac.data(), mac_span.data(), mac_len) != 0) {
    res.mac_mismatch = true;
    res.verify_us = ElapsedUs(t0);
    res.error = "SecOC CMAC 不一致（改ざん検出）";
    return res;
  }

  res.payload.assign(payload_span.begin(), payload_span.end());
  res.authentic = true;
  res.verify_us = ElapsedUs(t0);
  return res;
}

PqcSigBenchmarkResult RunPqcSignatureBenchmark(PqcSigAlgorithm alg,
                                               std::span<const uint8_t> message) {
  PqcSigBenchmarkResult res;
  res.algorithm_name = (alg == PqcSigAlgorithm::kMlDsa44) ? "ML-DSA-44" : "ECDSA-P256";

  const auto t_kg = SteadyClock::now();
  EVP_PKEY* pkey = (alg == PqcSigAlgorithm::kMlDsa44)
                       ? EVP_PKEY_Q_keygen(nullptr, nullptr, "ML-DSA-44")
                       : EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256");
  res.keygen_us = ElapsedUs(t_kg);
  if (pkey == nullptr) {
    res.error = "鍵生成失敗 (" + res.algorithm_name + "): " + LastOpenSslError();
    return res;
  }

  std::size_t pub_len = 0;
  if (EVP_PKEY_get_raw_public_key(pkey, nullptr, &pub_len) == 1) {
    res.public_key_bytes = pub_len;
  } else {
    const int der_len = i2d_PUBKEY(pkey, nullptr);
    res.public_key_bytes = (der_len > 0) ? static_cast<std::size_t>(der_len) : 0;
  }

  EVP_MD_CTX* sctx = EVP_MD_CTX_new();
  const char* md_name = (alg == PqcSigAlgorithm::kMlDsa44) ? nullptr : "SHA256";
  const auto t_sign = SteadyClock::now();
  std::size_t sig_len = 0;
  bool sign_ok =
      (sctx != nullptr) &&
      (EVP_DigestSignInit_ex(sctx, nullptr, md_name, nullptr, nullptr, pkey, nullptr) == 1) &&
      (EVP_DigestSign(sctx, nullptr, &sig_len, message.data(), message.size()) == 1);
  std::vector<uint8_t> sig(sig_len);
  if (sign_ok) {
    sign_ok = (EVP_DigestSign(sctx, sig.data(), &sig_len, message.data(), message.size()) == 1);
    sig.resize(sig_len);
  }
  res.sign_us = ElapsedUs(t_sign);
  EVP_MD_CTX_free(sctx);
  if (!sign_ok) {
    EVP_PKEY_free(pkey);
    res.error = "署名失敗 (" + res.algorithm_name + "): " + LastOpenSslError();
    return res;
  }

  EVP_MD_CTX* vctx = EVP_MD_CTX_new();
  const auto t_ver = SteadyClock::now();
  const bool ver_ok =
      (vctx != nullptr) &&
      (EVP_DigestVerifyInit_ex(vctx, nullptr, md_name, nullptr, nullptr, pkey, nullptr) == 1) &&
      (EVP_DigestVerify(vctx, sig.data(), sig.size(), message.data(), message.size()) == 1);
  res.verify_us = ElapsedUs(t_ver);
  EVP_MD_CTX_free(vctx);
  EVP_PKEY_free(pkey);

  res.signature_bytes = sig.size();
  res.docan_classic_frames = ComputeIsoTpFrames(sig.size(), 8);
  res.docan_fd_frames = ComputeIsoTpFrames(sig.size(), 64);
  res.verified = ver_ok;
  res.ok = ver_ok;
  return res;
}

Tls13HandshakeResult RunTls13PqcHandshake(bool use_hybrid_pqc) {
  Tls13HandshakeResult res;
  res.hybrid_pqc = use_hybrid_pqc;

  EVP_PKEY* srv_key = nullptr;
  X509* srv_cert = nullptr;
  if (!GenerateSelfSignedCert(&srv_key, &srv_cert, res.error)) {
    return res;
  }

  SSL_CTX* srv_ctx = SSL_CTX_new(TLS_server_method());
  SSL_CTX* cli_ctx = SSL_CTX_new(TLS_client_method());
  if (srv_ctx == nullptr || cli_ctx == nullptr) {
    if (srv_ctx) SSL_CTX_free(srv_ctx);
    if (cli_ctx) SSL_CTX_free(cli_ctx);
    X509_free(srv_cert);
    EVP_PKEY_free(srv_key);
    res.error = "SSL_CTX 生成失敗";
    return res;
  }

  SSL_CTX_set_min_proto_version(srv_ctx, TLS1_3_VERSION);
  SSL_CTX_set_max_proto_version(srv_ctx, TLS1_3_VERSION);
  SSL_CTX_set_min_proto_version(cli_ctx, TLS1_3_VERSION);
  SSL_CTX_set_max_proto_version(cli_ctx, TLS1_3_VERSION);
  SSL_CTX_use_certificate(srv_ctx, srv_cert);
  SSL_CTX_use_PrivateKey(srv_ctx, srv_key);

  const char* group_list = use_hybrid_pqc ? "X25519MLKEM768" : "X25519";
  if (SSL_CTX_set1_groups_list(srv_ctx, group_list) != 1 ||
      SSL_CTX_set1_groups_list(cli_ctx, group_list) != 1) {
    res.error = std::string("TLS グループ設定失敗: ") + group_list + " / " + LastOpenSslError();
    SSL_CTX_free(srv_ctx);
    SSL_CTX_free(cli_ctx);
    X509_free(srv_cert);
    EVP_PKEY_free(srv_key);
    return res;
  }

  SSL* srv = SSL_new(srv_ctx);
  SSL* cli = SSL_new(cli_ctx);
  BIO* cli_bio = nullptr;
  BIO* srv_bio = nullptr;
  BIO_new_bio_pair(&cli_bio, 65536, &srv_bio, 65536);
  SSL_set_bio(cli, cli_bio, cli_bio);
  SSL_set_bio(srv, srv_bio, srv_bio);
  SSL_set_connect_state(cli);
  SSL_set_accept_state(srv);

  const auto t0 = SteadyClock::now();
  bool cli_done = false;
  bool srv_done = false;
  for (int step = 0; step < 64 && (!cli_done || !srv_done); ++step) {
    if (!cli_done) {
      const int rc = SSL_do_handshake(cli);
      if (rc == 1) {
        cli_done = true;
      } else {
        const int err = SSL_get_error(cli, rc);
        if (err != SSL_ERROR_WANT_READ && err != SSL_ERROR_WANT_WRITE) {
          res.error = "Client TLS ハンドシェイク失敗: " + LastOpenSslError();
          break;
        }
      }
    }
    if (!srv_done) {
      const int rc = SSL_do_handshake(srv);
      if (rc == 1) {
        srv_done = true;
      } else {
        const int err = SSL_get_error(srv, rc);
        if (err != SSL_ERROR_WANT_READ && err != SSL_ERROR_WANT_WRITE) {
          res.error = "Server TLS ハンドシェイク失敗: " + LastOpenSslError();
          break;
        }
      }
    }
  }
  res.handshake_us = ElapsedUs(t0);

  if (cli_done && srv_done) {
    res.client_to_server_bytes = BIO_number_written(cli_bio);
    res.server_to_client_bytes = BIO_number_written(srv_bio);
    const char* cipher = SSL_get_cipher_name(cli);
    if (cipher != nullptr) res.cipher_name = cipher;
    const int gid = SSL_get_negotiated_group(cli);
    const char* gname = SSL_group_to_name(cli, gid);
    res.negotiated_group = (gname != nullptr) ? gname : group_list;

    const char msg[] = "ANL_TLS13_PQC_VERIFY_OK";
    char rx[64] = {};
    const int w = SSL_write(cli, msg, static_cast<int>(sizeof(msg) - 1));
    const int r = SSL_read(srv, rx, sizeof(rx));
    res.app_data_matched =
        (w > 0 && r == w && std::memcmp(msg, rx, static_cast<std::size_t>(w)) == 0);
    res.ok = res.app_data_matched;
  }

  SSL_free(cli);
  SSL_free(srv);
  SSL_CTX_free(srv_ctx);
  SSL_CTX_free(cli_ctx);
  X509_free(srv_cert);
  EVP_PKEY_free(srv_key);
  return res;
}

}  // namespace anl::adapters::sec_v2c
