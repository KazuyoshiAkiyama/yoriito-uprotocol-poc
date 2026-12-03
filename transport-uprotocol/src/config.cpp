#include "transport_uprotocol/config.hpp"

#include <fstream>
#include <sstream>

namespace transport_uprotocol {

static std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

bool LoadNodeConfig(const std::string& path, NodeConfig& out, std::string& error) {
  std::ifstream in(path);
  if (!in) {
    error = "cannot open config: " + path;
    return false;
  }
  std::string line;
  int lineno = 0;
  while (std::getline(in, line)) {
    ++lineno;
    std::string t = Trim(line);
    if (t.empty() || t[0] == '#') continue;
    std::istringstream ss(t);
    std::string kw;
    ss >> kw;
    if (kw == "node") {
      ss >> out.node_name;
    } else if (kw == "codec") {
      ss >> out.codec;
    } else if (kw == "link") {
      LinkConfig lc;
      std::string mode, ep;
      ss >> lc.name >> mode >> ep;
      if (mode == "connect") lc.connect = ep;
      else if (mode == "listen") lc.listen = ep;
      else { error = "bad link mode at line " + std::to_string(lineno); return false; }
      out.links.push_back(lc);
    } else if (kw == "route") {
      std::string auth, link;
      ss >> auth >> link;
      out.routes[auth] = link;
    } else {
      error = "unknown keyword '" + kw + "' at line " + std::to_string(lineno);
      return false;
    }
  }
  if (out.node_name.empty()) {
    error = "config has no node name";
    return false;
  }
  return true;
}

}  // namespace transport_uprotocol
