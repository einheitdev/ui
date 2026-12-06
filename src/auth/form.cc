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

auto Lower(std::string_view in) -> std::string {
  std::string out(in);
  for (auto &c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

auto Trim(std::string_view s) -> std::string_view {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
    s.remove_prefix(1);
  }
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
    s.remove_suffix(1);
  }
  return s;
}

// The value of `key` in a header's `; key=value` parameters, unquoted.
auto HeaderParam(std::string_view header, std::string_view key)
    -> std::string {
  auto rest = header;
  while (!rest.empty()) {
    const auto semi = rest.find(';');
    const auto part = Trim(rest.substr(0, semi));
    rest = semi == std::string_view::npos ? std::string_view{}
                                          : rest.substr(semi + 1);
    const auto eq = part.find('=');
    if (eq == std::string_view::npos) continue;
    if (Lower(Trim(part.substr(0, eq))) != key) continue;
    auto value = Trim(part.substr(eq + 1));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
    }
    return std::string(value);
  }
  return {};
}

}  // namespace

auto MultipartBoundary(std::string_view content_type) -> std::string {
  const auto semi = content_type.find(';');
  if (Lower(Trim(content_type.substr(0, semi))) != "multipart/form-data") {
    return {};
  }
  if (semi == std::string_view::npos) return {};
  return HeaderParam(content_type.substr(semi + 1), "boundary");
}

auto ParseMultipart(std::string_view body, std::string_view boundary)
    -> std::expected<std::unordered_map<std::string, std::string>,
                     FormError> {
  std::unordered_map<std::string, std::string> out;
  if (boundary.empty() || boundary.size() > 70) {
    return std::unexpected(FormError::Malformed);
  }
  if (body.size() > kMaxFormBytes) {
    return std::unexpected(FormError::TooLarge);
  }
  const std::string delim = "--" + std::string(boundary);
  auto pos = body.find(delim);
  if (pos == std::string_view::npos) {
    return std::unexpected(FormError::Malformed);
  }
  while (true) {
    pos += delim.size();
    // `--` after a delimiter closes the body.
    if (body.substr(pos, 2) == "--") return out;
    if (body.substr(pos, 2) != "\r\n") {
      return std::unexpected(FormError::Malformed);
    }
    pos += 2;
    const auto head_end = body.find("\r\n\r\n", pos);
    if (head_end == std::string_view::npos) {
      return std::unexpected(FormError::Malformed);
    }
    const auto headers = body.substr(pos, head_end - pos);
    const auto value_at = head_end + 4;
    const auto next = body.find("\r\n" + delim, value_at);
    if (next == std::string_view::npos) {
      return std::unexpected(FormError::Malformed);
    }
    std::string name;
    bool is_file = false;
    auto lines = headers;
    while (!lines.empty()) {
      const auto eol = lines.find("\r\n");
      const auto line = lines.substr(0, eol);
      lines = eol == std::string_view::npos ? std::string_view{}
                                            : lines.substr(eol + 2);
      const auto colon = line.find(':');
      if (colon == std::string_view::npos) continue;
      if (Lower(Trim(line.substr(0, colon))) != "content-disposition") {
        continue;
      }
      const auto params = line.substr(colon + 1);
      name = HeaderParam(params, "name");
      is_file = params.find("filename=") != std::string_view::npos;
    }
    if (!name.empty() && !is_file) {
      out.try_emplace(std::move(name),
                      std::string(body.substr(value_at, next - value_at)));
    }
    pos = next + 2;
  }
}

auto ParseFormBody(std::string_view content_type, std::string_view body)
    -> std::expected<std::unordered_map<std::string, std::string>,
                     FormError> {
  if (body.size() > kMaxFormBytes) {
    return std::unexpected(FormError::TooLarge);
  }
  const auto type =
      Lower(Trim(content_type.substr(0, content_type.find(';'))));
  if (type.empty() || type == "application/x-www-form-urlencoded") {
    return ParseForm(body);
  }
  if (type == "multipart/form-data") {
    return ParseMultipart(body, MultipartBoundary(content_type));
  }
  return std::unexpected(FormError::UnsupportedType);
}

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
