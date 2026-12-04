// Shared link behaviour for every L1: a 1-byte frame kind in front of each
// message plus a tiny HELLO / HELLO_ACK / BYE handshake, so that
//  - nodes can start in any order (HELLO is repeated until answered),
//  - messages sent before the neighbour is up are queued briefly,
//  - a neighbour that went away is noticed (BYE, or the L1 reporting it).
// A concrete L1 only supplies the byte pipe: PipeOpen / PipeClose /
// PipeSend, and calls OnPipeFrame / OnPipeDown from its receive side.
#pragma once

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include "transport_port/link.hpp"

namespace transport_l1 {

class FramedLink : public transport_port::ILink {
 public:
  explicit FramedLink(const transport_port::LinkEndpoint& ep) : ep_(ep) {}
  FramedLink(const FramedLink&) = delete;
  FramedLink& operator=(const FramedLink&) = delete;

  bool Open() final;
  void Close() final;
  bool SendRaw(const uint8_t* data, size_t len) final;
  bool PeerSeen() const final { return peer_seen_.load(); }
  const std::string& Name() const final { return ep_.name; }
  void SetRawHandler(RawHandler h) final { handler_ = h; }

 protected:
  // --- supplied by the concrete L1 ---
  virtual bool PipeOpen() = 0;
  virtual void PipeClose() = 0;
  // Send one frame as one unit. Must be thread-safe. False if not sent.
  virtual bool PipeSend(const uint8_t* frame, size_t len) = 0;

  // --- called by the concrete L1 ---
  void OnPipeFrame(const uint8_t* frame, size_t len);  // one received frame
  void OnPipeDown();                                   // the neighbour is gone
  bool Stopping() const { return stop_.load(); }
  // The frame a dying process should leave behind (MQTT uses it as its Will).
  static std::vector<uint8_t> ByeFrame();

  const transport_port::LinkEndpoint ep_;

 private:
  void HelloLoop();
  bool SendFrame(uint8_t kind, const uint8_t* data, size_t len);
  void MarkPeerSeen();

  RawHandler handler_;
  std::atomic<bool> peer_seen_{false};
  std::atomic<bool> ever_seen_{false};
  std::atomic<bool> stop_{false};
  bool open_ = false;
  std::thread hello_thread_;
  std::mutex queue_mu_;
  std::vector<std::vector<uint8_t>> pending_;
};

// "tcp/127.0.0.1:9501" -> host "127.0.0.1", port 9501. False if malformed.
bool ParseEndpoint(const std::string& endpoint, std::string& host, int& port);

}  // namespace transport_l1
