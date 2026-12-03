#include "transport_port/wire.hpp"

#include <chrono>

namespace transport_port {

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

}  // namespace transport_port
