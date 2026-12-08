/// @file redirect.cc
/// @brief Plain HTTP to HTTPS. See redirect.h.
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/redirect.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <format>

namespace einheit::ui {
namespace {

constexpr const char *kBadRequest =
    "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n"
    "Connection: close\r\n\r\n";

// A host as a URL may hold one: a name, an IPv4 address, or an IPv6
// address in brackets. Nothing that could end the header or the URL.
auto HostOf(std::string_view value) -> std::string {
  while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
    value.remove_prefix(1);
  }
  while (!value.empty() && (value.back() == ' ' || value.back() == '\t' ||
                            value.back() == '\r')) {
    value.remove_suffix(1);
  }
  std::string_view host = value;
  if (!host.empty() && host.front() == '[') {
    const auto close = host.find(']');
    if (close == std::string_view::npos) return {};
    host = host.substr(0, close + 1);
  } else if (const auto colon = host.rfind(':');
             colon != std::string_view::npos) {
    host = host.substr(0, colon);
  }
  if (host.empty() || host.size() > 255) return {};
  const bool ok = std::all_of(host.begin(), host.end(), [](unsigned char c) {
    return std::isalnum(c) != 0 || c == '.' || c == '-' || c == ':' ||
           c == '[' || c == ']';
  });
  return ok ? std::string(host) : std::string();
}

// The request's path, or "/" for anything that is not plainly one.
auto PathOf(std::string_view line) -> std::string {
  const auto a = line.find(' ');
  if (a == std::string_view::npos) return "/";
  const auto b = line.find(' ', a + 1);
  auto path = line.substr(a + 1, b == std::string_view::npos
                                     ? std::string_view::npos
                                     : b - a - 1);
  if (path.empty() || path.front() != '/' || path.size() > 1024 ||
      path.starts_with("//")) {
    return "/";
  }
  const bool ok = std::all_of(path.begin(), path.end(), [](unsigned char c) {
    return c > 0x20 && c < 0x7f && c != '"' && c != '<' && c != '>' &&
           c != '\\';
  });
  return ok ? std::string(path) : std::string("/");
}

}  // namespace

auto RedirectReply(std::string_view head, std::uint16_t https_port)
    -> std::string {
  const auto line_end = head.find('\n');
  if (line_end == std::string_view::npos) return kBadRequest;
  const auto path = PathOf(head.substr(0, line_end));
  std::string host;
  std::size_t at = line_end + 1;
  while (at < head.size()) {
    auto end = head.find('\n', at);
    if (end == std::string_view::npos) end = head.size();
    const auto line = head.substr(at, end - at);
    at = end + 1;
    if (line.size() > 5 &&
        (line[0] == 'H' || line[0] == 'h') &&
        (line[1] == 'o' || line[1] == 'O') &&
        (line[2] == 's' || line[2] == 'S') &&
        (line[3] == 't' || line[3] == 'T') && line[4] == ':') {
      host = HostOf(line.substr(5));
      break;
    }
  }
  if (host.empty()) return kBadRequest;
  const auto port =
      https_port == 443 ? std::string() : std::format(":{}", https_port);
  return std::format(
      "HTTP/1.1 308 Permanent Redirect\r\nLocation: https://{}{}{}\r\n"
      "Content-Length: 0\r\nConnection: close\r\n\r\n",
      host, port, path);
}

HttpsRedirector::~HttpsRedirector() { Stop(); }

auto HttpsRedirector::Start(const std::string &bind_addr, std::uint16_t port,
                            std::uint16_t https_port)
    -> std::expected<void, std::string> {
  sockaddr_storage ss{};
  socklen_t len = 0;
  auto *v4 = reinterpret_cast<sockaddr_in *>(&ss);
  auto *v6 = reinterpret_cast<sockaddr_in6 *>(&ss);
  if (::inet_pton(AF_INET, bind_addr.c_str(), &v4->sin_addr) == 1) {
    v4->sin_family = AF_INET;
    v4->sin_port = htons(port);
    len = sizeof(sockaddr_in);
  } else if (::inet_pton(AF_INET6, bind_addr.c_str(), &v6->sin6_addr) == 1) {
    v6->sin6_family = AF_INET6;
    v6->sin6_port = htons(port);
    len = sizeof(sockaddr_in6);
  } else {
    return std::unexpected(
        std::format("'{}' is not an address", bind_addr));
  }
  const int fd = ::socket(ss.ss_family, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) return std::unexpected(std::strerror(errno));
  const int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  if (::bind(fd, reinterpret_cast<sockaddr *>(&ss), len) != 0 ||
      ::listen(fd, 16) != 0) {
    const std::string why = std::strerror(errno);
    ::close(fd);
    return std::unexpected(
        std::format("{} port {}: {}", bind_addr, port, why));
  }
  sockaddr_storage bound{};
  socklen_t blen = sizeof(bound);
  if (::getsockname(fd, reinterpret_cast<sockaddr *>(&bound), &blen) == 0) {
    port_ = ntohs(bound.ss_family == AF_INET
                      ? reinterpret_cast<sockaddr_in *>(&bound)->sin_port
                      : reinterpret_cast<sockaddr_in6 *>(&bound)->sin6_port);
  }
  fd_ = fd;
  https_port_ = https_port;
  stop_.store(false);
  thread_ = std::thread([this] { Serve(); });
  return {};
}

auto HttpsRedirector::Stop() -> void {
  stop_.store(true);
  if (thread_.joinable()) thread_.join();
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

auto HttpsRedirector::Serve() -> void {
  while (!stop_.load()) {
    pollfd p{.fd = fd_, .events = POLLIN, .revents = 0};
    if (::poll(&p, 1, 200) <= 0) continue;
    const int c = ::accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC);
    if (c < 0) continue;
    // One request head, and not for long: a client that sends nothing
    // holds this listener for two seconds and no more.
    timeval tv{.tv_sec = 2, .tv_usec = 0};
    ::setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    std::string head;
    char buf[1024];
    while (head.size() < kRedirectMaxHead &&
           head.find("\r\n\r\n") == std::string::npos &&
           head.find("\n\n") == std::string::npos) {
      const auto n = ::recv(c, buf, sizeof(buf), 0);
      if (n <= 0) break;
      head.append(buf, static_cast<std::size_t>(n));
    }
    const auto reply = RedirectReply(head, https_port_);
    (void)::send(c, reply.data(), reply.size(), MSG_NOSIGNAL);
    ::close(c);
  }
}

}  // namespace einheit::ui
