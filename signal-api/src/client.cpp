#include "signal_api/client.hpp"

namespace signal_api {
namespace tp = transport_port;

bool SignalClient::Rpc(const std::string& path, tp::Method method,
                       const SignalValue* value, tp::WireMessage& resp, int timeout_ms) {
  const SignalDef* def = FindSignal(path);
  if (!def) return false;
  const uint64_t corr = next_corr_.fetch_add(1);
  tp::WireMessage req;
  req.type = tp::MsgType::RpcRequest;
  req.method = method;
  req.source = transport_->NodeName();
  req.sink = def->owner_node;
  req.correlation_id = corr;
  req.signal_path = path;
  if (value) {
    req.has_value = true;
    req.value = *value;
  }
  {
    std::lock_guard<std::mutex> lk(mu_);
    response_ready_[corr] = false;
  }
  if (!transport_->Send(req)) return false;
  std::unique_lock<std::mutex> lk(mu_);
  bool ok = cv_.wait_for(lk, std::chrono::milliseconds(timeout_ms),
                         [&] { return response_ready_[corr]; });
  if (!ok) {
    response_ready_.erase(corr);
    return false;
  }
  resp = responses_[corr];
  responses_.erase(corr);
  response_ready_.erase(corr);
  return true;
}

static SignalUpdate ToUpdate(const tp::WireMessage& m) {
  SignalUpdate u;
  u.path = m.signal_path;
  u.has_value = m.has_value;
  u.value = m.value;
  u.has_target = m.has_target;
  u.target = m.target;
  u.availability = m.availability;
  u.quality = m.quality;
  u.sequence = m.sequence;
  u.timestamp_ms = m.timestamp_ms;
  return u;
}

bool SignalClient::GetCurrent(const std::string& path, SignalUpdate& out, int timeout_ms) {
  tp::WireMessage resp;
  if (!Rpc(path, tp::Method::GetCurrent, nullptr, resp, timeout_ms)) return false;
  out = ToUpdate(resp);
  return resp.result_code == ResultCode::Accepted || resp.has_value;
}

bool SignalClient::GetTarget(const std::string& path, SignalUpdate& out, int timeout_ms) {
  tp::WireMessage resp;
  if (!Rpc(path, tp::Method::GetTarget, nullptr, resp, timeout_ms)) return false;
  out = ToUpdate(resp);
  return resp.result_code == ResultCode::Accepted;
}

SetTargetResult SignalClient::SetTarget(const std::string& path, const SignalValue& value,
                                        int timeout_ms) {
  SetTargetResult r;
  tp::WireMessage resp;
  if (!Rpc(path, tp::Method::SetTarget, &value, resp, timeout_ms)) {
    r.code = ResultCode::Timeout;
    r.reason = "no response from owner";
    return r;
  }
  r.accepted = resp.accepted;
  r.code = resp.result_code;
  r.reason = resp.reason;
  r.owner_sequence = resp.sequence;
  return r;
}

uint64_t SignalClient::SubscribeCurrent(const std::string& path, UpdateCallback cb,
                                        int timeout_ms) {
  tp::WireMessage resp;
  if (!Rpc(path, tp::Method::SubscribeCurrent, nullptr, resp, timeout_ms)) return 0;
  if (!resp.accepted) return 0;
  const uint64_t handle = next_sub_.fetch_add(1);
  {
    std::lock_guard<std::mutex> lk(mu_);
    subs_[handle] = Sub{path, cb};
    by_path_[path] = handle;
  }
  // Deliver the snapshot that came back with the subscribe response.
  if (cb) cb(ToUpdate(resp));
  return handle;
}

void SignalClient::Unsubscribe(uint64_t handle) {
  std::string path;
  {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = subs_.find(handle);
    if (it == subs_.end()) return;
    path = it->second.path;
    subs_.erase(it);
    by_path_.erase(path);
  }
  tp::WireMessage resp;
  Rpc(path, tp::Method::Unsubscribe, nullptr, resp, 1000);
}

void SignalClient::OnMessage(const tp::WireMessage& m) {
  if (m.type == tp::MsgType::RpcResponse) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      responses_[m.correlation_id] = m;
      response_ready_[m.correlation_id] = true;
    }
    cv_.notify_all();
    return;
  }
  if (m.type == tp::MsgType::Publish && m.method == tp::Method::NotifyCurrent) {
    UpdateCallback cb;
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto it = by_path_.find(m.signal_path);
      if (it == by_path_.end()) return;
      cb = subs_[it->second].cb;
    }
    if (cb) cb(ToUpdate(m));
  }
}

}  // namespace signal_api
