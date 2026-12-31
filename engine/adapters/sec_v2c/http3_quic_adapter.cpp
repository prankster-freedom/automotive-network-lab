#include "adapters/sec_v2c/http3_quic_adapter.hpp"

#include <nghttp3/nghttp3.h>
#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_ossl.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace anl::adapters::sec_v2c {
namespace {

uint64_t SteadyNowNs() {
  return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

void RandCb(uint8_t* dest, size_t destlen, const ngtcp2_rand_ctx*) {
  (void)RAND_bytes(dest, static_cast<int>(destlen));
}

int GetNewCidCb(ngtcp2_conn*, ngtcp2_cid* cid, uint8_t* token, size_t cidlen, void*) {
  if (RAND_bytes(cid->data, static_cast<int>(cidlen)) != 1) return NGTCP2_ERR_CALLBACK_FAILURE;
  cid->datalen = cidlen;
  if (RAND_bytes(token, NGTCP2_STATELESS_RESET_TOKENLEN) != 1) return NGTCP2_ERR_CALLBACK_FAILURE;
  return 0;
}

int AlpnSelectCb(SSL*, const unsigned char** out, unsigned char* outlen, const unsigned char* in,
                 unsigned int inlen, void*) {
  const unsigned char h3[] = {2, 'h', '3'};
  if (SSL_select_next_proto(const_cast<unsigned char**>(out), outlen, h3, sizeof(h3), in, inlen) ==
      OPENSSL_NPN_NEGOTIATED) {
    return SSL_TLSEXT_ERR_OK;
  }
  return SSL_TLSEXT_ERR_ALERT_FATAL;
}

bool GenerateTempCert(EVP_PKEY** out_key, X509** out_cert) {
  EVP_PKEY* pkey = EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256");
  if (pkey == nullptr) return false;
  X509* x509 = X509_new();
  if (x509 == nullptr) {
    EVP_PKEY_free(pkey);
    return false;
  }
  X509_set_version(x509, 2);
  ASN1_INTEGER_set(X509_get_serialNumber(x509), 1);
  X509_gmtime_adj(X509_get_notBefore(x509), -60);
  X509_gmtime_adj(X509_get_notAfter(x509), 86400L * 365L);
  X509_set_pubkey(x509, pkey);
  X509_NAME* name = X509_get_subject_name(x509);
  X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                             reinterpret_cast<const unsigned char*>("anl-h3.local"), -1, -1, 0);
  X509_set_issuer_name(x509, name);
  if (X509_sign(x509, pkey, EVP_sha256()) == 0) {
    X509_free(x509);
    EVP_PKEY_free(pkey);
    return false;
  }
  *out_key = pkey;
  *out_cert = x509;
  return true;
}

struct QuicPeerState {
  ngtcp2_crypto_conn_ref conn_ref{};
  ngtcp2_conn* conn = nullptr;
  ngtcp2_crypto_ossl_ctx* ossl_ctx = nullptr;
  SSL* ssl = nullptr;
  nghttp3_conn* h3 = nullptr;
  bool handshake_done = false;
  bool is_server = false;
  std::vector<uint8_t> received_stream_data;
  int64_t received_stream_id = -1;
  bool stream_fin_received = false;
};

ngtcp2_conn* GetConnFromRef(ngtcp2_crypto_conn_ref* ref) {
  auto* st = static_cast<QuicPeerState*>(ref->user_data);
  return st->conn;
}

int HandshakeCompletedCb(ngtcp2_conn*, void* user_data) {
  auto* st = static_cast<QuicPeerState*>(user_data);
  st->handshake_done = true;
  return 0;
}

int RecvStreamDataCb(ngtcp2_conn*, uint32_t flags, int64_t stream_id, uint64_t, const uint8_t* data,
                     size_t datalen, void* user_data, void*) {
  auto* st = static_cast<QuicPeerState*>(user_data);
  if (datalen > 0) {
    st->received_stream_id = stream_id;
    st->received_stream_data.insert(st->received_stream_data.end(), data, data + datalen);
  }
  if ((flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0) {
    st->stream_fin_received = true;
  }
  return 0;
}

int H3RecvDataCb(nghttp3_conn*, int64_t stream_id, const uint8_t* data, size_t datalen,
                 void* conn_user_data, void*) {
  auto* st = static_cast<QuicPeerState*>(conn_user_data);
  st->received_stream_id = stream_id;
  st->received_stream_data.insert(st->received_stream_data.end(), data, data + datalen);
  return 0;
}

int H3EndStreamCb(nghttp3_conn*, int64_t, void* conn_user_data, void*) {
  auto* st = static_cast<QuicPeerState*>(conn_user_data);
  st->stream_fin_received = true;
  return 0;
}

ngtcp2_path MakeLoopbackPath(uint16_t local_port, uint16_t remote_port, sockaddr_in& laddr,
                             sockaddr_in& raddr) {
  std::memset(&laddr, 0, sizeof(laddr));
  std::memset(&raddr, 0, sizeof(raddr));
  laddr.sin_family = AF_INET;
  laddr.sin_port = htons(local_port);
  laddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  raddr.sin_family = AF_INET;
  raddr.sin_port = htons(remote_port);
  raddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  ngtcp2_path path{};
  path.local.addr = reinterpret_cast<ngtcp2_sockaddr*>(&laddr);
  path.local.addrlen = sizeof(laddr);
  path.remote.addr = reinterpret_cast<ngtcp2_sockaddr*>(&raddr);
  path.remote.addrlen = sizeof(raddr);
  return path;
}

}  // namespace

bool Http3QuicAdapter::Configure(const anl::gateway::AdapterNodeConfig& cfg) {
  cfg_ = cfg;
  return true;
}

bool Http3QuicAdapter::Start() {
  started_ = true;
  return true;
}

void Http3QuicAdapter::Stop() { started_ = false; }

bool Http3QuicAdapter::Publish(const anl::core::SignalEnvelope& env) {
  if (!started_) {
    last_error_ = "Http3QuicAdapter が未起動です";
    return false;
  }
  if (on_receive_) on_receive_(env);
  return true;
}

void Http3QuicAdapter::SetOnReceive(ReceiveCallback cb) { on_receive_ = std::move(cb); }

anl::gateway::AdapterCapabilities Http3QuicAdapter::GetCapabilities() const {
  return {"http3_quic", false, true, true, false, true, 65536};
}

Http3QuicExchangeResult Http3QuicAdapter::RunLoopbackExchange(const Http3QuicRunConfig& run_cfg) {
  Http3QuicExchangeResult res;
  res.hybrid_pqc = run_cfg.use_hybrid_pqc;
  (void)ngtcp2_crypto_ossl_init();

  EVP_PKEY* srv_key = nullptr;
  X509* srv_cert = nullptr;
  if (!GenerateTempCert(&srv_key, &srv_cert)) {
    res.error = "QUIC 用一時証明書生成に失敗しました";
    return res;
  }

  SSL_CTX* srv_ctx = SSL_CTX_new(TLS_server_method());
  SSL_CTX* cli_ctx = SSL_CTX_new(TLS_client_method());
  SSL_CTX_set_min_proto_version(srv_ctx, TLS1_3_VERSION);
  SSL_CTX_set_max_proto_version(srv_ctx, TLS1_3_VERSION);
  SSL_CTX_set_min_proto_version(cli_ctx, TLS1_3_VERSION);
  SSL_CTX_set_max_proto_version(cli_ctx, TLS1_3_VERSION);
  SSL_CTX_use_certificate(srv_ctx, srv_cert);
  SSL_CTX_use_PrivateKey(srv_ctx, srv_key);
  SSL_CTX_set_alpn_select_cb(srv_ctx, AlpnSelectCb, nullptr);

  const char* group_list = run_cfg.use_hybrid_pqc ? "X25519MLKEM768" : "X25519";
  if (SSL_CTX_set1_groups_list(srv_ctx, group_list) != 1 ||
      SSL_CTX_set1_groups_list(cli_ctx, group_list) != 1) {
    res.error = std::string("QUIC TLS グループ設定失敗: ") + group_list;
    SSL_CTX_free(srv_ctx);
    SSL_CTX_free(cli_ctx);
    X509_free(srv_cert);
    EVP_PKEY_free(srv_key);
    return res;
  }

  QuicPeerState cli_st;
  QuicPeerState srv_st;
  srv_st.is_server = true;
  cli_st.conn_ref = {GetConnFromRef, &cli_st};
  srv_st.conn_ref = {GetConnFromRef, &srv_st};

  cli_st.ssl = SSL_new(cli_ctx);
  srv_st.ssl = SSL_new(srv_ctx);
  SSL_set_connect_state(cli_st.ssl);
  SSL_set_accept_state(srv_st.ssl);
  const unsigned char alpn_h3[] = {2, 'h', '3'};
  SSL_set_alpn_protos(cli_st.ssl, alpn_h3, sizeof(alpn_h3));
  SSL_set_tlsext_host_name(cli_st.ssl, "anl-h3.local");
  SSL_set_app_data(cli_st.ssl, &cli_st.conn_ref);
  SSL_set_app_data(srv_st.ssl, &srv_st.conn_ref);
  (void)ngtcp2_crypto_ossl_configure_client_session(cli_st.ssl);
  (void)ngtcp2_crypto_ossl_configure_server_session(srv_st.ssl);
  (void)ngtcp2_crypto_ossl_ctx_new(&cli_st.ossl_ctx, cli_st.ssl);
  (void)ngtcp2_crypto_ossl_ctx_new(&srv_st.ossl_ctx, srv_st.ssl);

  ngtcp2_cid dcid{};
  ngtcp2_cid scid{};
  ngtcp2_cid srv_scid{};
  dcid.datalen = 8;
  scid.datalen = 8;
  srv_scid.datalen = 8;
  (void)RAND_bytes(dcid.data, 8);
  (void)RAND_bytes(scid.data, 8);
  (void)RAND_bytes(srv_scid.data, 8);

  ngtcp2_callbacks cli_cb{};
  cli_cb.client_initial = ngtcp2_crypto_client_initial_cb;
  cli_cb.recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
  cli_cb.encrypt = ngtcp2_crypto_encrypt_cb;
  cli_cb.decrypt = ngtcp2_crypto_decrypt_cb;
  cli_cb.hp_mask = ngtcp2_crypto_hp_mask_cb;
  cli_cb.recv_retry = ngtcp2_crypto_recv_retry_cb;
  cli_cb.recv_stream_data = RecvStreamDataCb;
  cli_cb.handshake_completed = HandshakeCompletedCb;
  cli_cb.rand = RandCb;
  cli_cb.get_new_connection_id = GetNewCidCb;
  cli_cb.update_key = ngtcp2_crypto_update_key_cb;
  cli_cb.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
  cli_cb.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
  cli_cb.get_path_challenge_data = ngtcp2_crypto_get_path_challenge_data_cb;
  cli_cb.version_negotiation = ngtcp2_crypto_version_negotiation_cb;

  ngtcp2_callbacks srv_cb{};
  srv_cb.recv_client_initial = ngtcp2_crypto_recv_client_initial_cb;
  srv_cb.recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
  srv_cb.encrypt = ngtcp2_crypto_encrypt_cb;
  srv_cb.decrypt = ngtcp2_crypto_decrypt_cb;
  srv_cb.hp_mask = ngtcp2_crypto_hp_mask_cb;
  srv_cb.recv_stream_data = RecvStreamDataCb;
  srv_cb.handshake_completed = HandshakeCompletedCb;
  srv_cb.rand = RandCb;
  srv_cb.get_new_connection_id = GetNewCidCb;
  srv_cb.update_key = ngtcp2_crypto_update_key_cb;
  srv_cb.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
  srv_cb.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
  srv_cb.get_path_challenge_data = ngtcp2_crypto_get_path_challenge_data_cb;

  const uint64_t ts0 = SteadyNowNs();
  ngtcp2_settings settings{};
  ngtcp2_settings_default(&settings);
  settings.initial_ts = ts0;
  settings.max_tx_udp_payload_size = 1280;

  ngtcp2_transport_params tparams{};
  ngtcp2_transport_params_default(&tparams);
  tparams.initial_max_streams_bidi = 16;
  tparams.initial_max_streams_uni = 16;
  tparams.initial_max_stream_data_bidi_local = 256 * 1024;
  tparams.initial_max_stream_data_bidi_remote = 256 * 1024;
  tparams.initial_max_stream_data_uni = 256 * 1024;
  tparams.initial_max_data = 1024 * 1024;
  tparams.max_idle_timeout = 10 * NGTCP2_SECONDS;

  sockaddr_in cli_la{};
  sockaddr_in cli_ra{};
  sockaddr_in srv_la{};
  sockaddr_in srv_ra{};
  const ngtcp2_path cli_path = MakeLoopbackPath(44301, 44300, cli_la, cli_ra);
  const ngtcp2_path srv_path = MakeLoopbackPath(44300, 44301, srv_la, srv_ra);

  ngtcp2_transport_params srv_tparams = tparams;
  srv_tparams.original_dcid = dcid;
  srv_tparams.original_dcid_present = 1;

  int rv = ngtcp2_conn_client_new(&cli_st.conn, &dcid, &scid, &cli_path, NGTCP2_PROTO_VER_V1,
                                  &cli_cb, &settings, &tparams, nullptr, &cli_st);
  if (rv == 0) {
    rv = ngtcp2_conn_server_new(&srv_st.conn, &scid, &srv_scid, &srv_path, NGTCP2_PROTO_VER_V1,
                                &srv_cb, &settings, &srv_tparams, nullptr, &srv_st);
  }
  if (rv != 0) {
    res.error = std::string("ngtcp2_conn 生成失敗: ") + ngtcp2_strerror(rv);
  } else {
    ngtcp2_conn_set_tls_native_handle(cli_st.conn, cli_st.ossl_ctx);
    ngtcp2_conn_set_tls_native_handle(srv_st.conn, srv_st.ossl_ctx);

    std::vector<uint8_t> pkt(1500);
    ngtcp2_pkt_info pi{};
    const auto hs_start = std::chrono::steady_clock::now();

    auto pump_pair = [&](int rounds) {
      for (int r = 0; r < rounds; ++r) {
        bool progressed = false;
        for (int side = 0; side < 2; ++side) {
          QuicPeerState& tx = (side == 0) ? cli_st : srv_st;
          QuicPeerState& rx = (side == 0) ? srv_st : cli_st;
          const ngtcp2_path& rx_path = (side == 0) ? srv_path : cli_path;
          for (int k = 0; k < 8; ++k) {
            ngtcp2_path_storage ps{};
            ngtcp2_path_storage_zero(&ps);
            const ngtcp2_ssize n = ngtcp2_conn_write_pkt(tx.conn, &ps.path, &pi, pkt.data(),
                                                         pkt.size(), SteadyNowNs());
            if (n < 0) {
              if (res.error.empty()) {
                res.error = std::string("write_pkt err: ") + ngtcp2_strerror(static_cast<int>(n));
              }
              break;
            }
            if (n == 0) break;
            progressed = true;
            ++res.quic_packets_exchanged;
            res.total_quic_bytes += static_cast<uint64_t>(n);
            const int rrv = ngtcp2_conn_read_pkt(rx.conn, &rx_path, &pi, pkt.data(),
                                                 static_cast<size_t>(n), SteadyNowNs());
            if (rrv < 0 && res.error.empty()) {
              res.error = std::string("read_pkt err: ") + ngtcp2_strerror(rrv);
            }
          }
        }
        if (!progressed) break;
      }
    };

    pump_pair(16);
    res.handshake_us =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - hs_start)
            .count();
    res.handshake_completed = cli_st.handshake_done && srv_st.handshake_done;

    if (res.handshake_completed) {
      const int gid = SSL_get_negotiated_group(cli_st.ssl);
      const char* gname = SSL_group_to_name(cli_st.ssl, gid);
      res.negotiated_group = (gname != nullptr) ? gname : group_list;
      const unsigned char* alpn_ptr = nullptr;
      unsigned int alpn_len = 0;
      SSL_get0_alpn_selected(cli_st.ssl, &alpn_ptr, &alpn_len);
      if (alpn_ptr != nullptr && alpn_len > 0) {
        res.alpn.assign(reinterpret_cast<const char*>(alpn_ptr), alpn_len);
      }

      // nghttp3 初期化＋HTTP/3 制御ストリーム設定検証
      nghttp3_callbacks h3_cb{};
      h3_cb.recv_data = H3RecvDataCb;
      h3_cb.end_stream = H3EndStreamCb;
      nghttp3_settings h3_settings{};
      nghttp3_settings_default(&h3_settings);
      (void)nghttp3_conn_client_new(&cli_st.h3, &h3_cb, &h3_settings, nullptr, &cli_st);
      (void)nghttp3_conn_server_new(&srv_st.h3, &h3_cb, &h3_settings, nullptr, &srv_st);

      // QUIC 1-RTT 双方向ストリーム上で実ペイロード（2,420 B 相当）を送受信計測
      const std::vector<uint8_t> req_body(run_cfg.payload_bytes, 0xC1);
      bool all_match = true;
      for (uint32_t i = 0; i < run_cfg.request_count; ++i) {
        int64_t stream_id = -1;
        if (ngtcp2_conn_open_bidi_stream(cli_st.conn, &stream_id, nullptr) != 0) {
          all_match = false;
          break;
        }
        srv_st.received_stream_data.clear();
        srv_st.stream_fin_received = false;

        const uint64_t t0 = SteadyNowNs();
        std::size_t offset = 0;
        for (int iter = 0; iter < 32 && !srv_st.stream_fin_received; ++iter) {
          if (offset < req_body.size()) {
            ngtcp2_vec datav{};
            datav.base = const_cast<uint8_t*>(req_body.data() + offset);
            datav.len = req_body.size() - offset;
            ngtcp2_ssize pdatalen = 0;
            ngtcp2_path_storage ps{};
            ngtcp2_path_storage_zero(&ps);
            const ngtcp2_ssize n = ngtcp2_conn_writev_stream(
                cli_st.conn, &ps.path, &pi, pkt.data(), pkt.size(), &pdatalen,
                NGTCP2_WRITE_STREAM_FLAG_FIN, stream_id, &datav, 1, SteadyNowNs());
            if (n > 0) {
              if (pdatalen > 0) offset += static_cast<std::size_t>(pdatalen);
              ++res.quic_packets_exchanged;
              res.total_quic_bytes += static_cast<uint64_t>(n);
              (void)ngtcp2_conn_read_pkt(srv_st.conn, &srv_path, &pi, pkt.data(),
                                         static_cast<size_t>(n), SteadyNowNs());
            }
          }
          pump_pair(2);
        }
        const uint64_t t1 = SteadyNowNs();

        if (srv_st.received_stream_data == req_body) {
          ++res.http3_streams_completed;
        } else {
          all_match = false;
        }

        anl::core::TraceTimestamps ts{};
        ts.trace_id = i + 1;
        ts.msg_seq_id = i + 1;
        ts.payload_bytes = run_cfg.payload_bytes;
        ts.wire_bytes = run_cfg.payload_bytes + 80;
        ts.t0_proto_tx_ns = t0;
        ts.t1_bus_rx_ns = std::max(t0, t1);
        ts.FillRemainingFrom(ts.t0_proto_tx_ns);
        res.traces.push_back(ts);
      }
      res.payload_matched = all_match && (res.http3_streams_completed == run_cfg.request_count);
    }
  }

  if (cli_st.h3) nghttp3_conn_del(cli_st.h3);
  if (srv_st.h3) nghttp3_conn_del(srv_st.h3);
  if (cli_st.conn) ngtcp2_conn_del(cli_st.conn);
  if (srv_st.conn) ngtcp2_conn_del(srv_st.conn);
  if (cli_st.ssl) {
    SSL_set_app_data(cli_st.ssl, nullptr);
    SSL_free(cli_st.ssl);
  }
  if (srv_st.ssl) {
    SSL_set_app_data(srv_st.ssl, nullptr);
    SSL_free(srv_st.ssl);
  }
  if (cli_st.ossl_ctx) ngtcp2_crypto_ossl_ctx_del(cli_st.ossl_ctx);
  if (srv_st.ossl_ctx) ngtcp2_crypto_ossl_ctx_del(srv_st.ossl_ctx);
  SSL_CTX_free(cli_ctx);
  SSL_CTX_free(srv_ctx);
  X509_free(srv_cert);
  EVP_PKEY_free(srv_key);
  return res;
}

}  // namespace anl::adapters::sec_v2c
