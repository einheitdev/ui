/// @file form.cc
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/auth/form.h"

namespace einheit::ui::auth {
namespace {

auto HexValue(char c) -> int {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

auto Decode(std::string_view in) -> std::string {
  std::string out;
  out.reserve(in.size());
  for (std::size_t i = 0; i < in.size(); ++i) {
    const char c = in[i];
    if (c == '+') {
      out.push_back(' ');
    } else if (c == '%' && i + 2 < in.size() && HexValue(in[i + 1]) >= 0 &&
               HexValue(in[i + 2]) >= 0) {
      out.push_back(
          static_cast<char>(HexValue(in[i + 1]) * 16 + HexValue(in[i + 2])));
      i += 2;
    } else {
      out.push_back(c);
    }
  }
  return out;
}

}  // namespace

auto ParseForm(std::string_view body)
    -> std::unordered_map<std::string, std::string> {
  std::unordered_map<std::string, std::string> out;
  if (body.size() > kMaxFormBytes) return out;
  while (!body.empty()) {
    const auto amp = body.find('&');
    const auto pair = body.substr(0, amp);
    body = amp == std::string_view::npos ? std::string_view{}
                                         : body.substr(amp + 1);
    if (pair.empty()) continue;
    const auto eq = pair.find('=');
    auto key = Decode(pair.substr(0, eq));
    auto value = eq == std::string_view::npos ? std::string()
                                              : Decode(pair.substr(eq + 1));
    out.try_emplace(std::move(key), std::move(value));
  }
  return out;
}

}  // namespace einheit::ui::auth
