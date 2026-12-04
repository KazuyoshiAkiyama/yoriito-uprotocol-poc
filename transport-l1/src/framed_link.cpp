#include "framed_link.hpp"

#include <chrono>
#include <cstdlib>

namespace transport_l1 {
namespace {
constexpr uint8_t kFrameHello = 0x10;
constexpr uint8_t kFrameHelloAck = 0x11;
constexpr uint8_t kFrameBye = 0x12;
constexpr uint8_t kFrameData = 0x20;
constexpr size_t kMaxPending = 256;
}  // namespace

std::vector<uint8_t> FramedLink::ByeFrame() { return std::vector<uint8_t>(1, kFrameBye); }

bool FramedLink::Open() {
  stop_.store(false);
  if (!PipeOpen()) return false;
  open_ = true;
  hello_thread_ = std::thread([this] { HelloLoop(); });
  return true;
}

void FramedLink::Close() {
  if (!open_) {
    stop_.store(true);
    return;
  }
  open_ = false;
  stop_.store(true);
  if (hello_thread_.joinable()) hello_thread_.join();
  SendFrame(kFrameBye, nullptr, 0);  // best effort: lets the neighbour notice at once
  PipeClose();
  peer_seen_.store(false);
}

void FramedLink::HelloLoop() {
  while (!stop_.load()) {
    if (!peer_seen_.load()) SendFrame(kFrameHello, nullptr, 0);
    // 200 ms period, but wake up quickly on Close().
    for (int k = 0; k < 20 && !stop_.load(); ++k)
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

bool FramedLink::SendFrame(uint8_t kind, const uint8_t* data, size_t len) {
  std::vector<uint8_t> frame;
  frame.reserve(len + 1);
  frame.push_back(kind);
  if (data && len) frame.insert(frame.end(), data, data + len);
  return PipeSend(frame.data(), frame.size());
}

bool FramedLink::SendRaw(const uint8_t* data, size_t len) {
  if (!peer_seen_.load()) {
    // Before the first handshake: queue briefly (start-up ordering). After a
    // neighbour has gone away: drop — whoever attaches next must not be fed
    // messages that were meant for its predecessor.
    if (ever_seen_.load()) return false;
    std::lock_guard<std::mutex> lk(queue_mu_);
    if (pending_.size() >= kMaxPending) return false;
    pending_.emplace_back(data, data + len);
    return true;
  }
  return SendFrame(kFrameData, data, len);
}

void FramedLink::MarkPeerSeen() {
  ever_seen_.store(true);
  if (peer_seen_.exchange(true)) return;
  std::vector<std::vector<uint8_t>> flush;
  {
    std::lock_guard<std::mutex> lk(queue_mu_);
    flush.swap(pending_);
  }
  for (auto& f : flush) SendFrame(kFrameData, f.data(), f.size());
}

void FramedLink::OnPipeFrame(const uint8_t* frame, size_t len) {
  if (len < 1) return;
  switch (frame[0]) {
    case kFrameHello:
      SendFrame(kFrameHelloAck, nullptr, 0);
      MarkPeerSeen();
      break;
    case kFrameHelloAck:
      MarkPeerSeen();
      break;
    case kFrameBye:
      OnPipeDown();
      break;
    case kFrameData:
      if (handler_) handler_(frame + 1, len - 1);
      break;
    default:
      break;
  }
}

void FramedLink::OnPipeDown() { peer_seen_.store(false); }

bool ParseEndpoint(const std::string& endpoint, std::string& host, int& port) {
  std::string rest = endpoint;
  const size_t slash = rest.find('/');
  if (slash != std::string::npos) rest = rest.substr(slash + 1);
  const size_t colon = rest.rfind(':');
  if (colon == std::string::npos || colon + 1 >= rest.size()) return false;
  host = rest.substr(0, colon);
  port = std::atoi(rest.c_str() + colon + 1);
  return port > 0 && port < 65536;
}

}  // namespace transport_l1
