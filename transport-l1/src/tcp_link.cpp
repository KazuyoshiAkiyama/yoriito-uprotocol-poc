// L1 "tcp": one plain TCP connection per link, no middleware at all.
// Frames are length-prefixed (u32 big-endian + bytes). The "listen" end
// accepts one neighbour at a time (a new connection replaces the old one,
// e.g. an application that was restarted); the "connect" end keeps
// reconnecting. TCP_NODELAY is set: uP-L2 messages are small and latency
// matters more than segment coalescing.
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <thread>

#include "l1_impl.hpp"

namespace transport_l1 {
namespace {
constexpr uint32_t kMaxFrame = 16u * 1024u * 1024u;

class TcpLink : public FramedLink {
 public:
  explicit TcpLink(const transport_port::LinkEndpoint& ep) : FramedLink(ep) {}
  ~TcpLink() override { Close(); }
  const char* L1Name() const override { return "tcp"; }

 protected:
  bool PipeOpen() override;
  void PipeClose() override;
  bool PipeSend(const uint8_t* frame, size_t len) override;

 private:
  void IoLoop();
  int AcceptOne();
  int ConnectOnce();
  void ReadLoop(int fd);
  static bool ReadExact(int fd, uint8_t* buf, size_t len);

  bool listening_ = false;
  std::string host_;
  int port_ = 0;
  int listen_fd_ = -1;
  std::mutex fd_mu_;   // guards fd_ (and serializes writers)
  int fd_ = -1;
  std::thread io_thread_;
};

bool TcpLink::PipeOpen() {
  listening_ = !ep_.listen.empty();
  if (!ParseEndpoint(listening_ ? ep_.listen : ep_.connect, host_, port_)) return false;
  if (listening_) {
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) return false;
    int opt = 1;
    ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port_));
    if (::inet_pton(AF_INET, host_.c_str(), &addr.sin_addr) != 1) addr.sin_addr.s_addr = INADDR_ANY;
    // The port may still be held by a predecessor that is shutting down.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
      if (Stopping() || std::chrono::steady_clock::now() > deadline) {
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    if (::listen(listen_fd_, 4) != 0) {
      ::close(listen_fd_);
      listen_fd_ = -1;
      return false;
    }
  }
  io_thread_ = std::thread([this] { IoLoop(); });
  return true;
}

void TcpLink::PipeClose() {
  {
    std::lock_guard<std::mutex> lk(fd_mu_);
    if (fd_ >= 0) ::shutdown(fd_, SHUT_RDWR);  // unblocks the reader
  }
  if (io_thread_.joinable()) io_thread_.join();
  if (listen_fd_ >= 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
}

int TcpLink::AcceptOne() {
  pollfd p{listen_fd_, POLLIN, 0};
  if (::poll(&p, 1, 100) <= 0) return -1;
  return ::accept(listen_fd_, nullptr, nullptr);
}

int TcpLink::ConnectOnce() {
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (::getaddrinfo(host_.c_str(), std::to_string(port_).c_str(), &hints, &res) != 0 || !res)
    return -1;
  int fd = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
  if (fd >= 0 && ::connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
    ::close(fd);
    fd = -1;
  }
  ::freeaddrinfo(res);
  return fd;
}

void TcpLink::IoLoop() {
  while (!Stopping()) {
    int fd = listening_ ? AcceptOne() : ConnectOnce();
    if (fd < 0) {
      if (!listening_) std::this_thread::sleep_for(std::chrono::milliseconds(50));
      continue;
    }
    int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    {
      std::lock_guard<std::mutex> lk(fd_mu_);
      fd_ = fd;
    }
    ReadLoop(fd);
    {
      std::lock_guard<std::mutex> lk(fd_mu_);
      ::close(fd_);
      fd_ = -1;
    }
    OnPipeDown();
  }
}

bool TcpLink::ReadExact(int fd, uint8_t* buf, size_t len) {
  size_t got = 0;
  while (got < len) {
    const ssize_t n = ::recv(fd, buf + got, len - got, 0);
    if (n <= 0) return false;
    got += static_cast<size_t>(n);
  }
  return true;
}

void TcpLink::ReadLoop(int fd) {
  std::vector<uint8_t> buf;
  while (!Stopping()) {
    uint8_t hdr[4];
    if (!ReadExact(fd, hdr, 4)) return;
    const uint32_t len = (uint32_t(hdr[0]) << 24) | (uint32_t(hdr[1]) << 16) |
                         (uint32_t(hdr[2]) << 8) | uint32_t(hdr[3]);
    if (len == 0 || len > kMaxFrame) return;
    buf.resize(len);
    if (!ReadExact(fd, buf.data(), len)) return;
    OnPipeFrame(buf.data(), len);
  }
}

bool TcpLink::PipeSend(const uint8_t* frame, size_t len) {
  if (len == 0 || len > kMaxFrame) return false;
  uint8_t hdr[4] = {uint8_t(len >> 24), uint8_t(len >> 16), uint8_t(len >> 8), uint8_t(len)};
  std::lock_guard<std::mutex> lk(fd_mu_);
  if (fd_ < 0) return false;
  iovec iov[2] = {{hdr, 4}, {const_cast<uint8_t*>(frame), len}};
  msghdr msg{};
  msg.msg_iov = iov;
  msg.msg_iovlen = 2;
  size_t total = 4 + len, sent = 0;
  while (sent < total) {
    const ssize_t n = ::sendmsg(fd_, &msg, MSG_NOSIGNAL);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
    // Advance the iovec past what was written (partial writes are rare).
    size_t adv = static_cast<size_t>(n);
    while (adv > 0 && msg.msg_iovlen > 0) {
      if (adv >= msg.msg_iov[0].iov_len) {
        adv -= msg.msg_iov[0].iov_len;
        ++msg.msg_iov;
        --msg.msg_iovlen;
      } else {
        msg.msg_iov[0].iov_base = static_cast<uint8_t*>(msg.msg_iov[0].iov_base) + adv;
        msg.msg_iov[0].iov_len -= adv;
        adv = 0;
      }
    }
  }
  return true;
}
}  // namespace

std::unique_ptr<transport_port::ILink> MakeTcpLink(const transport_port::LinkEndpoint& ep) {
  return std::unique_ptr<transport_port::ILink>(new TcpLink(ep));
}

}  // namespace transport_l1
