// L1 "mqtt": MQTT 5 through a broker (libmosquitto client). A link is a
// topic pair derived from the link's endpoint port, so the same node configs
// work unchanged:
//     yoriito/up/link/<port>/c2l   connect end -> listen end
//     yoriito/up/link/<port>/l2c   listen end  -> connect end
// Each end publishes on one and subscribes to the other. The broker is only
// a relay for the hop: uP-L2 addressing, routing and fan-out still happen in
// our Routers, exactly as with the other L1s (the broker's own topic fan-out
// is deliberately not used for signal distribution).
//
// The BYE frame is registered as the connection's Will, so the neighbour
// learns about an abrupt death from the broker.
//
// Environment:
//   POC_MQTT_BROKER  host:port of the broker (default 127.0.0.1:1883)
//   POC_MQTT_QOS     0 (default) or 1
#include <unistd.h>

#include <cstdlib>
#include <mutex>

#include <mosquitto.h>
#include <mqtt_protocol.h>

#include "l1_impl.hpp"

namespace transport_l1 {
namespace {

class MqttLink : public FramedLink {
 public:
  explicit MqttLink(const transport_port::LinkEndpoint& ep) : FramedLink(ep) {}
  ~MqttLink() override { Close(); }
  const char* L1Name() const override { return "mqtt"; }

 protected:
  bool PipeOpen() override;
  void PipeClose() override;
  bool PipeSend(const uint8_t* frame, size_t len) override;

 private:
  static void OnConnect(mosquitto*, void* self, int rc, int, const mosquitto_property*);
  static void OnDisconnect(mosquitto*, void* self, int, const mosquitto_property*);
  static void OnMessage(mosquitto*, void* self, const mosquitto_message* m,
                        const mosquitto_property*);

  mosquitto* mosq_ = nullptr;
  std::string tx_topic_, rx_topic_;
  int qos_ = 0;
};

void MqttLink::OnConnect(mosquitto* m, void* self, int rc, int, const mosquitto_property*) {
  auto* link = static_cast<MqttLink*>(self);
  if (rc == 0) mosquitto_subscribe_v5(m, nullptr, link->rx_topic_.c_str(), link->qos_, 0, nullptr);
}

void MqttLink::OnDisconnect(mosquitto*, void* self, int, const mosquitto_property*) {
  static_cast<MqttLink*>(self)->OnPipeDown();
}

void MqttLink::OnMessage(mosquitto*, void* self, const mosquitto_message* m,
                         const mosquitto_property*) {
  if (m->payloadlen > 0)
    static_cast<MqttLink*>(self)->OnPipeFrame(static_cast<const uint8_t*>(m->payload),
                                              static_cast<size_t>(m->payloadlen));
}

bool MqttLink::PipeOpen() {
  static std::once_flag once;
  std::call_once(once, [] { mosquitto_lib_init(); });

  const bool listening = !ep_.listen.empty();
  std::string unused_host;
  int link_port = 0;
  if (!ParseEndpoint(listening ? ep_.listen : ep_.connect, unused_host, link_port)) return false;
  const std::string base = "yoriito/up/link/" + std::to_string(link_port);
  tx_topic_ = base + (listening ? "/l2c" : "/c2l");
  rx_topic_ = base + (listening ? "/c2l" : "/l2c");

  std::string broker_host = "127.0.0.1";
  int broker_port = 1883;
  if (const char* b = std::getenv("POC_MQTT_BROKER")) {
    if (!ParseEndpoint(b, broker_host, broker_port)) return false;
  }
  if (const char* q = std::getenv("POC_MQTT_QOS")) qos_ = std::atoi(q) == 1 ? 1 : 0;

  const std::string id = "yoriito-" + std::to_string(link_port) + (listening ? "-l-" : "-c-") +
                         std::to_string(static_cast<long>(::getpid()));
  mosq_ = mosquitto_new(id.c_str(), true, this);
  if (!mosq_) return false;
  mosquitto_int_option(mosq_, MOSQ_OPT_PROTOCOL_VERSION, MQTT_PROTOCOL_V5);
  mosquitto_int_option(mosq_, MOSQ_OPT_TCP_NODELAY, 1);
  mosquitto_connect_v5_callback_set(mosq_, &MqttLink::OnConnect);
  mosquitto_disconnect_v5_callback_set(mosq_, &MqttLink::OnDisconnect);
  mosquitto_message_v5_callback_set(mosq_, &MqttLink::OnMessage);
  const std::vector<uint8_t> bye = ByeFrame();
  mosquitto_will_set_v5(mosq_, tx_topic_.c_str(), static_cast<int>(bye.size()), bye.data(), qos_,
                        false, nullptr);
  mosquitto_reconnect_delay_set(mosq_, 1, 2, false);
  // Start the network thread first, then connect asynchronously: the broker
  // may not be up yet, and the loop keeps retrying.
  if (mosquitto_loop_start(mosq_) != MOSQ_ERR_SUCCESS) return false;
  mosquitto_connect_async(mosq_, broker_host.c_str(), broker_port, 20);
  return true;
}

void MqttLink::PipeClose() {
  if (!mosq_) return;
  mosquitto_disconnect_v5(mosq_, 0, nullptr);
  mosquitto_loop_stop(mosq_, true);
  mosquitto_destroy(mosq_);
  mosq_ = nullptr;
}

bool MqttLink::PipeSend(const uint8_t* frame, size_t len) {
  if (!mosq_) return false;
  return mosquitto_publish_v5(mosq_, nullptr, tx_topic_.c_str(), static_cast<int>(len), frame,
                              qos_, false, nullptr) == MOSQ_ERR_SUCCESS;
}
}  // namespace

std::unique_ptr<transport_port::ILink> MakeMqttLink(const transport_port::LinkEndpoint& ep) {
  return std::unique_ptr<transport_port::ILink>(new MqttLink(ep));
}

}  // namespace transport_l1
