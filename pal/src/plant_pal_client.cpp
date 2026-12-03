#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>

#include "pal/pal.hpp"
#include "plant.pb.h"

namespace pal {
namespace {

using namespace signal_api;

poc::plant::Scalar ToProto(const SignalValue& v) {
  poc::plant::Scalar s;
  s.set_type(static_cast<int32_t>(v.type));
  s.set_b(v.b);
  s.set_i(v.i);
  s.set_d(v.d);
  s.set_s(v.s);
  return s;
}

SignalValue FromProto(const poc::plant::Scalar& s) {
  SignalValue v;
  v.type = static_cast<ValueType>(s.type());
  v.b = s.b();
  v.i = s.i();
  v.d = s.d();
  v.s = s.s();
  return v;
}

bool ReadExact(int fd, uint8_t* buf, size_t len) {
  size_t got = 0;
  while (got < len) {
    ssize_t n = ::recv(fd, buf + got, len - got, 0);
    if (n <= 0) return false;
    got += static_cast<size_t>(n);
  }
  return true;
}

}  // namespace

PlantPalClient::PlantPalClient(std::string zone, std::string host, int port)
    : zone_(zone), host_(host), port_(port) {}

PlantPalClient::~PlantPalClient() { Stop(); }

bool PlantPalClient::Start() {
  run_.store(true);
  io_thread_ = std::thread([this] { IoLoop(); });
  return true;
}

void PlantPalClient::Stop() {
  run_.store(false);
  if (fd_ >= 0) ::shutdown(fd_, SHUT_RDWR);
  if (io_thread_.joinable()) io_thread_.join();
  if (fd_ >= 0) ::close(fd_);
  fd_ = -1;
}

bool PlantPalClient::SendFrame(const std::string& bytes) {
  if (fd_ < 0) return false;
  uint32_t hdr = htonl(static_cast<uint32_t>(bytes.size()));
  std::lock_guard<std::mutex> lk(send_mu_);
  if (::send(fd_, &hdr, 4, MSG_NOSIGNAL) != 4) return false;
  size_t sent = 0;
  while (sent < bytes.size()) {
    ssize_t n = ::send(fd_, bytes.data() + sent, bytes.size() - sent, MSG_NOSIGNAL);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

bool PlantPalClient::Drive(const std::string& device_key, const SignalValue& v) {
  if (!link_up_.load()) return false;
  poc::plant::Frame f;
  auto* d = f.mutable_drive();
  d->set_zone(zone_);
  auto* e = d->add_entries();
  e->set_key(device_key);
  *e->mutable_value() = ToProto(v);
  std::string bytes;
  if (!f.SerializeToString(&bytes)) return false;
  return SendFrame(bytes);
}

bool PlantPalClient::Snapshot(std::map<std::string, SignalValue>& values, VehicleState& vehicle) {
  std::lock_guard<std::mutex> lk(state_mu_);
  values = values_;
  vehicle = vehicle_;
  return link_up_.load();
}

void PlantPalClient::IoLoop() {
  while (run_.load()) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) break;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port_));
    inet_pton(AF_INET, host_.c_str(), &addr.sin_addr);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
      ::close(fd);
      // Plant may not be up yet (or went down): retry. LinkUp stays false,
      // so the provider surfaces Availability=Unavailable meanwhile.
      for (int k = 0; k < 10 && run_.load(); ++k)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    fd_ = fd;
    link_up_.store(true);
    // Read frames until the connection drops.
    while (run_.load()) {
      uint8_t hdr[4];
      if (!ReadExact(fd, hdr, 4)) break;
      uint32_t len = ntohl(*reinterpret_cast<uint32_t*>(hdr));
      if (len > (1u << 20)) break;
      std::string bytes(len, '\0');
      if (len > 0 && !ReadExact(fd, reinterpret_cast<uint8_t*>(&bytes[0]), len)) break;
      poc::plant::Frame f;
      if (!f.ParseFromString(bytes) || !f.has_state()) continue;
      const auto& st = f.state();
      if (st.zone() != zone_) continue;
      std::lock_guard<std::mutex> lk(state_mu_);
      values_.clear();
      for (auto& e : st.values()) values_[e.key()] = FromProto(e.value());
      vehicle_.gear = st.vehicle().gear();
      vehicle_.epb_engaged = st.vehicle().epb_engaged();
      vehicle_.speed_kmh = st.vehicle().speed_kmh();
    }
    link_up_.store(false);
    if (fd_ == fd) fd_ = -1;
    ::close(fd);
  }
}

}  // namespace pal
