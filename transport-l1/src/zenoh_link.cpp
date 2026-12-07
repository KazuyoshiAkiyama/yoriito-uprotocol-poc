// L1 "zenoh": one dedicated zenoh-pico peer session per link, a single key
// expression, uP-L2 frames as payloads. zenoh-pico is used purely as a byte
// pipe: no zenoh routing, discovery or key-space design is relied upon.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <zenoh-pico.h>

#include "l1_impl.hpp"

namespace transport_l1 {
namespace {
constexpr const char* kKeyExpr = "up/link";
constexpr size_t kMaxQueued = 1024;
constexpr int kStallMs = 2000;
// How long the sender thread keeps polling for the next frame after its queue
// ran empty, before it blocks on the condition variable. Waking a blocked
// thread costs several microseconds per frame; a request/response exchange
// whose round trip fits in this window never pays that.
constexpr int kSpinUs = 200;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

inline void CpuRelax() {
#if defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  __asm__ __volatile__("yield");
#endif
}

// Everything the sender thread touches lives here, shared with the link, so
// that a sender stuck inside zenoh-pico can be abandoned safely (see below).
struct Tx {
  std::mutex mu;
  std::condition_variable cv;        // sender: work available / stop
  std::condition_variable space_cv;  // callers: room in the queue again
  std::deque<std::vector<uint8_t>> queue;
  std::atomic<size_t> queued{0};  // == queue.size(), readable without the lock
  bool stop = false;
  std::atomic<int64_t> put_started_ms{0};  // != 0 while inside z_put
  std::atomic<bool> stalled{false};
  z_owned_session_t session;
  z_owned_subscriber_t sub;
  bool have_sub = false;
};

void SpinForWork(const Tx& tx) {
  if (tx.queued.load(std::memory_order_acquire) != 0) return;
  const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(kSpinUs);
  do {
    for (int k = 0; k < 16; ++k) {
      if (tx.queued.load(std::memory_order_acquire) != 0) return;
      CpuRelax();
    }
    std::this_thread::yield();
  } while (std::chrono::steady_clock::now() < until);
}

// zenoh-pico sends are done on a dedicated thread per link, never on the
// caller's thread. Reason: with zenoh-pico 1.10 in peer mode, z_put() on a
// session whose neighbour process has just died was observed to block
// forever on the session's internal peer mutex (stack: z_put -> _z_write ->
// _z_send_n_msg -> _z_mutex_rec_lock, no thread holding it). Called inline,
// that froze the Router thread forwarding into the dead link — and with it
// every message arriving on the link it was forwarding from — and made the
// process hang on exit. With the queue, a stuck z_put only loses that one
// link: SendRaw() starts returning false, the stall is logged once, and
// Close() abandons the stuck session instead of joining it. A full queue
// blocks the caller (back-pressure), bounded by the same stall detection.
// POC_ZENOH_INLINE_SEND=1 restores inline sends (used for benchmarking the
// cost of the hand-off).
void SenderLoop(std::shared_ptr<Tx> tx) {
  z_view_keyexpr_t ke;
  z_view_keyexpr_from_str(&ke, kKeyExpr);
  for (;;) {
    std::vector<uint8_t> frame;
    SpinForWork(*tx);
    {
      std::unique_lock<std::mutex> lk(tx->mu);
      tx->cv.wait(lk, [&] { return tx->stop || !tx->queue.empty(); });
      if (tx->queue.empty()) return;  // stop requested and drained
      frame.swap(tx->queue.front());
      tx->queue.pop_front();
      tx->queued.store(tx->queue.size(), std::memory_order_release);
      if (tx->queue.size() == kMaxQueued / 2) tx->space_cv.notify_all();
    }
    z_owned_bytes_t payload;
    z_bytes_copy_from_buf(&payload, frame.data(), frame.size());
    tx->put_started_ms.store(NowMs());
    z_put(z_loan(tx->session), z_loan(ke), z_move(payload), nullptr);
    tx->put_started_ms.store(0);
  }
}

class ZenohLink : public FramedLink {
 public:
  explicit ZenohLink(const transport_port::LinkEndpoint& ep) : FramedLink(ep) {
    const char* e = std::getenv("POC_ZENOH_INLINE_SEND");
    inline_send_ = e && e[0] == '1';
  }
  ~ZenohLink() override { Close(); }
  const char* L1Name() const override { return "zenoh"; }

  void OnSample(const uint8_t* data, size_t len) { OnPipeFrame(data, len); }

 protected:
  bool PipeOpen() override;
  void PipeClose() override;
  bool PipeSend(const uint8_t* frame, size_t len) override;

 private:
  bool SenderStuck() const {
    const int64_t t = tx_->put_started_ms.load();
    return t != 0 && NowMs() - t > kStallMs;
  }

  std::shared_ptr<Tx> tx_;
  std::thread sender_;
  bool inline_send_ = false;
  std::mutex put_mu_;  // inline mode only
};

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

bool ZenohLink::PipeOpen() {
  // zenoh-pico's z_open fails when a connect endpoint's peer is not
  // listening yet. Nodes must be able to start in any order, so retry the
  // whole open (config + session + subscriber) until a deadline.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
  while (!Stopping()) {
    z_owned_config_t config;
    z_config_default(&config);
    zp_config_insert(z_loan_mut(config), Z_CONFIG_MODE_KEY, Z_CONFIG_MODE_PEER);
    zp_config_insert(z_loan_mut(config), Z_CONFIG_MULTICAST_SCOUTING_KEY, "false");
    if (!ep_.connect.empty())
      zp_config_insert(z_loan_mut(config), Z_CONFIG_CONNECT_KEY, ep_.connect.c_str());
    if (!ep_.listen.empty())
      zp_config_insert(z_loan_mut(config), Z_CONFIG_LISTEN_KEY, ep_.listen.c_str());

    auto tx = std::make_shared<Tx>();
    if (z_open(&tx->session, z_move(config), nullptr) >= 0) {
      z_view_keyexpr_t ke;
      z_view_keyexpr_from_str(&ke, kKeyExpr);
      z_owned_closure_sample_t callback;
      z_closure(&callback, SampleCallback, nullptr, this);
      if (z_declare_subscriber(z_loan(tx->session), &tx->sub, z_loan(ke), z_move(callback),
                               nullptr) >= 0) {
        tx->have_sub = true;
        tx_ = tx;
        if (!inline_send_) sender_ = std::thread(SenderLoop, tx_);
        return true;
      }
      z_drop(z_move(tx->session));
    }
    if (std::chrono::steady_clock::now() > deadline) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
  }
  return false;
}

void ZenohLink::PipeClose() {
  if (!tx_) return;
  if (!inline_send_) {
    {
      std::lock_guard<std::mutex> lk(tx_->mu);
      tx_->stop = true;
    }
    tx_->cv.notify_all();
    // Give the sender a moment to flush (the BYE frame is in the queue).
    const int64_t until = NowMs() + 500;
    while (NowMs() < until) {
      {
        std::lock_guard<std::mutex> lk(tx_->mu);
        if (tx_->queue.empty() && tx_->put_started_ms.load() == 0) break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (tx_->put_started_ms.load() != 0) {
      // Stuck inside zenoh-pico: tearing the session down would block too.
      // Abandon it; the shared Tx keeps the thread's state alive.
      std::fprintf(stderr, "zenoh link %s: sender stuck in z_put, abandoning the session\n",
                   ep_.name.c_str());
      sender_.detach();
      tx_.reset();
      return;
    }
    if (sender_.joinable()) sender_.join();
  }
  if (tx_->have_sub) z_drop(z_move(tx_->sub));
  z_drop(z_move(tx_->session));
  tx_.reset();
}

bool ZenohLink::PipeSend(const uint8_t* frame, size_t len) {
  if (!tx_ || z_session_is_closed(z_loan(tx_->session))) return false;
  if (inline_send_) {
    z_owned_bytes_t payload;
    z_bytes_copy_from_buf(&payload, frame, len);
    z_view_keyexpr_t ke;
    z_view_keyexpr_from_str(&ke, kKeyExpr);
    std::lock_guard<std::mutex> lk(put_mu_);
    return z_put(z_loan(tx_->session), z_loan(ke), z_move(payload), nullptr) >= 0;
  }
  if (SenderStuck()) {
    if (!tx_->stalled.exchange(true))
      std::fprintf(stderr,
                   "zenoh link %s: z_put has not returned for %d ms; treating the link as down\n",
                   ep_.name.c_str(), kStallMs);
    OnPipeDown();
    return false;
  }
  {
    // Queue full = the sender is slower than the caller: apply back-pressure
    // (as an inline z_put would) rather than dropping, but never for longer
    // than it takes to recognise a stuck sender.
    std::unique_lock<std::mutex> lk(tx_->mu);
    while (tx_->queue.size() >= kMaxQueued) {
      if (tx_->stop || SenderStuck()) return false;
      tx_->space_cv.wait_for(lk, std::chrono::milliseconds(20));
    }
    tx_->queue.emplace_back(frame, frame + len);
    tx_->queued.store(tx_->queue.size(), std::memory_order_release);
  }
  tx_->cv.notify_one();
  return true;
}
}  // namespace

std::unique_ptr<transport_port::ILink> MakeZenohLink(const transport_port::LinkEndpoint& ep) {
  return std::unique_ptr<transport_port::ILink>(new ZenohLink(ep));
}

}  // namespace transport_l1
