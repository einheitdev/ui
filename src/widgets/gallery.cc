/// @file gallery.cc
/// @brief The widget gallery's data.
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/widgets/gallery.h"

#include <string>
#include <vector>

namespace einheit::ui::widgets {
namespace {

struct Entry {
  const char *type;
  const char *title;
  // A value the type takes, and one it refuses.
  const char *good;
  const char *bad;
  const char *unit = "";
  const char *list = "";
  const char *min = "";
  const char *max = "";
  const char *words = "";
  // A number's data-w-units: group, si, bytes.
  const char *units = "";
};

constexpr const char *kPem =
    "-----BEGIN CERTIFICATE-----\nMIIBszCCAVmgAwIBAgIUQ2x1\n"
    "-----END CERTIFICATE-----";
constexpr const char *kSshKey =
    "ssh-ed25519 "
    "AAAAC3NzaC1lZDI1NTE5AAAAIBjrQ5i8vVJ9WTk2Z1M6o2P3kWbRy4kZ7KJ0yN7zN0pS "
    "ana@laptop";

const std::vector<Entry> &Entries() {
  static const std::vector<Entry> entries = {
      {"ipv4", "IPv4 address", "192.0.2.1", "192.0.2.300"},
      {"ipv6", "IPv6 address", "2001:db8::1", "2001:db8:::1"},
      {"ip", "Address", "2001:db8::1", "example.net"},
      {"ip", "Addresses", "9.9.9.9 1.1.1.1", "9.9.9.9 dns.example", "",
       "space"},
      {"cidr4", "IPv4 prefix", "192.0.2.0/24", "192.0.2.0/33"},
      {"cidr", "Address with prefix", "10.0.0.1/24", "10.0.0.1",
       "with prefix"},
      {"ip-or-cidr", "Address or prefix", "10.0.0.0/24", "ten", "", "", "",
       "", "any"},
      {"ip4-or-cidr4", "IPv4 address or prefix", "203.0.113.7",
       "2001:db8::1"},
      {"ip4-range", "Address ranges", "10.9.0.100-10.9.0.200, 10.9.1.0/24",
       "10.9.0.100", "first-last or a prefix", "comma"},
      {"mac", "MAC", "52:54:00:f1:00:aa", "52:54:00:f1:00"},
      {"port", "Port", "443", "70000"},
      {"port-range", "Ports", "80, 443, 8000-8010", "80, http",
       "one or several", "comma"},
      {"host", "Host", "logs.example.net", "$(id)"},
      {"host", "Hosts", "pool.ntp.org 192.0.2.5", "pool.ntp.org -x", "",
       "space"},
      {"hostname", "Hostname", "nas.lab.example", "nas_1"},
      {"ifname", "Interface name", "lan0v120", "0lan"},
      {"ident", "Name", "blocked", "wan-ssh"},
      {"label", "Device name", "bench-3", "bench.3"},
      {"int", "VLAN ID", "120", "4095", "1 to 4094", "", "1", "4094"},
      {"int", "Timeout", "86400", "30k", "seconds", "", "1", "2592000", "",
       "group"},
      {"int", "Rate limit", "1.5k", "1.5x", "packets a second", "", "1", "",
       "", "si"},
      {"int", "Size", "64KiB", "64 XB", "bytes", "", "1", "", "", "bytes"},
      {"duration", "Lease time", "12h", "12x"},
      {"path", "File", "/etc/f/tables/blocked.txt", "tables/blocked"},
      {"pem", "Certificate", kPem, "not a certificate",
       "PEM, with its chain"},
      {"comment", "Comment", "open ssh for the ops team", "two\tlines",
       "optional"},
      {"secret", "Password", "correct horse", ""},
      {"ssh-pubkey", "SSH public key", kSshKey, "ssh-dss AAAAB3NzaC1kc3M= old",
       "the line in the .pub file"},
  };
  return entries;
}

auto State(const char *name, const std::string &value) -> nlohmann::json {
  return {{"name", name},  {"value", value}, {"disabled", false},
          {"readonly", false}, {"focus", false}, {"judge", false}};
}

}  // namespace

auto GalleryData() -> nlohmann::json {
  auto widgets = nlohmann::json::array();
  for (const auto &e : Entries()) {
    const std::string type = e.type;
    auto states = nlohmann::json::array();
    states.push_back(State("empty", ""));
    states.push_back(State("filled", e.good));
    auto focused = State("focused", e.good);
    focused["focus"] = true;
    states.push_back(focused);
    // A secret refuses nothing but emptiness where it is required.
    auto invalid = State("invalid", e.bad);
    invalid["judge"] = true;
    states.push_back(invalid);
    auto disabled = State("disabled", e.good);
    disabled["disabled"] = true;
    states.push_back(disabled);
    auto readonly = State("read-only", e.good);
    readonly["readonly"] = true;
    states.push_back(readonly);
    widgets.push_back({{"type", type},
                       {"title", e.title},
                       {"unit", e.unit},
                       {"list", e.list},
                       {"min", e.min},
                       {"max", e.max},
                       {"words", e.words},
                       {"units", e.units},
                       {"multiline", type == "pem" || type == "ssh-pubkey"},
                       {"secret", type == "secret"},
                       {"states", states}});
  }
  return {{"widgets", widgets}};
}

}  // namespace einheit::ui::widgets
