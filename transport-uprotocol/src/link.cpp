#include "transport_uprotocol/link.hpp"

#include <chrono>
#include <cstring>

#include <zenoh-pico.h>

namespace transport_uprotocol {
namespace {
// Frame kinds on the link (1-byte prefix before the codec payload).
constexpr uint8_t kFrameHello = 0x10;
constexpr uint8_t kFrameHelloAck = 0x11;
constexpr uint8_t kFrameData = 0x20;
constexpr const char* kKeyExpr = "up/link";

void SampleCallback(z_loaned_sample_t* sample, void* arg) {
  auto* self = static_cast<ZenohLink*>(arg);
  const z_loaned_bytes_t* payload = z_sample_payload(sample);
  const size_t len = z_bytes_len(payload);
  if (len == 0) return;
  std::vector<uint8_t> buf(len);
  z_bytes_reader_t reader = z_bytes_get_reader(payload);
  z_bytes_reader_read(&reader, buf.data(), len);
  self->OnSample(buf.data(), buf.size());
}
}  // namespace

ZenohLink::ZenohLink(const LinkConfig& cfg) : cfg_(cfg) {}

ZenohLink::~ZenohLink() { Close(); }

bool ZenohLink::Open() {
  // zenoh-pico's z_open fails when a connect endpoint's peer is not
  // listening yet. Nodes must be able to start in any order, so retry the
  // whole open (config + session + subscriber) until a deadline.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
  while (!stop_.load()) {
    z_owned_config_t config;
    z_config_default(&config);
    zp_config_insert(z_loan_mut(config), Z_CONFIG_MODE_KEY, Z_CONFIG_MODE_PEER);
    zp_config_insert(z_loan_mut(config), Z_CONFIG_MULTICAST_SCOUTING_KEY, "false");
    if (!cfg_.connect.empty())
      zp_config_insert(z_loan_mut(config), Z_CONFIG_CONNECT_KEY, cfg_.connect.c_str());
    if (!cfg_.listen.empty())
      zp_config_insert(z_loan_mut(config), Z_CONFIG_LISTEN_KEY, cfg_.listen.c_str());

    auto* session = new z_owned_session_t();
    if (z_open(session, z_move(config), nullptr) >= 0) {
      z_view_keyexpr_t ke;
      z_view_keyexpr_from_str(&ke, kKeyExpr);
      auto* sub = new z_owned_subscriber_t();
      z_owned_closure_sample_t callback;
      z_closure(&callback, SampleCallback, nullptr, this);
      if (z_declare_subscriber(z_loan(*session), sub, z_loan(ke), z_move(callback), nullptr) >= 0) {
        session_ = session;
        sub_ = sub;
        stop_.store(false);
        hello_thread_ = std::thread([this] { HelloLoop(); });
        return true;
      }
      delete sub;
      z_drop(z_move(*session));
    }
    delete session;
    if (std::chrono::steady_clock::now() > deadline) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
  }
  return false;
}

void ZenohLink::Close() {
  stop_.store(true);
  if (hello_thread_.joinable()) hello_thread_.join();
  if (sub_) {
    auto* s = static_cast<z_owned_subscriber_t*>(sub_);
    z_drop(z_move(*s));
    delete s;
    sub_ = nullptr;
  }
  if (session_) {
    auto* s = static_cast<z_owned_session_t*>(session_);
    z_drop(z_move(*s));
    delete s;
    session_ = nullptr;
  }
}

void ZenohLink::HelloLoop() {
  while (!stop_.load()) {
    if (!peer_seen_.load()) SendFrame(kFrameHello, nullptr, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
}

bool ZenohLink::SendFrame(uint8_t kind, const uint8_t* data, size_t len) {
  if (!session_ || z_session_is_closed(z_loan(*static_cast<z_owned_session_t*>(session_)))) return false;
  std::vector<uint8_t> frame;
  frame.reserve(len + 1);
  frame.push_back(kind);
  if (data && len) frame.insert(frame.end(), data, data + len);
  z_owned_bytes_t payload;
  z_bytes_copy_from_buf(&payload, frame.data(), frame.size());
  z_view_keyexpr_t ke;
  z_view_keyexpr_from_str(&ke, kKeyExpr);
  std::lock_guard<std::mutex> lk(put_mu_);
  return z_put(z_loan(*static_cast<z_owned_session_t*>(session_)), z_loan(ke), z_move(payload), nullptr) >= 0;
}

bool ZenohLink::SendRaw(const uint8_t* data, size_t len) {
  if (!peer_seen_.load()) {
    std::lock_guard<std::mutex> lk(queue_mu_);
    if (pending_.size() < 256) pending_.emplace_back(data, data + len);
    return true;  // queued; flushed on handshake
  }
  return SendFrame(kFrameData, data, len);
}

void ZenohLink::OnSample(const uint8_t* data, size_t len) {
  if (len < 1) return;
  const uint8_t kind = data[0];
  if (kind == kFrameHello) {
    SendFrame(kFrameHelloAck, nullptr, 0);
    if (!peer_seen_.exchange(true)) {
      // flush queued frames
      std::vector<std::vector<uint8_t>> flush;
      {
        std::lock_guard<std::mutex> lk(queue_mu_);
        flush.swap(pending_);
      }
      for (auto& f : flush) SendFrame(kFrameData, f.data(), f.size());
    }
    return;
  }
  if (kind == kFrameHelloAck) {
    if (!peer_seen_.exchange(true)) {
      std::vector<std::vector<uint8_t>> flush;
      {
        std::lock_guard<std::mutex> lk(queue_mu_);
        flush.swap(pending_);
      }
      for (auto& f : flush) SendFrame(kFrameData, f.data(), f.size());
    }
    return;
  }
  if (kind == kFrameData && handler_) handler_(data + 1, len - 1);
}

}  // namespace transport_uprotocol
