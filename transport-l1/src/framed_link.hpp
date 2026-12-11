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
  virtual bool PipeOpen() = 0;
  virtual void PipeClose() = 0;
  virtual bool PipeSend(const uint8_t* frame, size_t len) = 0;

  void OnPipeFrame(const uint8_t* frame, size_t len);
  void OnPipeDown();
  bool Stopping() const { return stop_.load(); }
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

bool ParseEndpoint(const std::string& endpoint, std::string& host, int& port);

}
