#include "transport_l1/factory.hpp"

#include "l1_impl.hpp"

namespace transport_l1 {

std::unique_ptr<transport_port::ILink> MakeLink(const std::string& l1,
                                                const transport_port::LinkEndpoint& ep) {
#ifdef POC_L1_ZENOH
  if (l1 == "zenoh") return MakeZenohLink(ep);
#endif
  if (l1 == "tcp") return MakeTcpLink(ep);
#ifdef POC_L1_MQTT
  if (l1 == "mqtt") return MakeMqttLink(ep);
#endif
  return nullptr;
}

const char* AvailableL1s() {
  return ""
#ifdef POC_L1_ZENOH
         "zenoh "
#endif
         "tcp"
#ifdef POC_L1_MQTT
         " mqtt"
#endif
      ;
}

}  // namespace transport_l1
