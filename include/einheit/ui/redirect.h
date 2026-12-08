/// @file redirect.h
/// @brief A listener that sends plain HTTP to HTTPS and does nothing
/// else.
///
/// A console that serves HTTPS on 443 is typed into an address bar as
/// a bare host name, which a browser tries on port 80 first. Nothing
/// of the console is served there: every request is answered with a
/// redirect to the same host and path on HTTPS, and the connection is
/// closed. It reads one request head of bounded size with a deadline,
/// keeps no state and parses nothing but the request line and `Host`.
// Copyright (c) 2026 Einheit Networks
#ifndef INCLUDE_EINHEIT_UI_REDIRECT_H_
#define INCLUDE_EINHEIT_UI_REDIRECT_H_

#include <atomic>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <thread>

namespace einheit::ui {

/// The most of a request this listener reads, in bytes.
inline constexpr std::size_t kRedirectMaxHead = 4096;

/// The whole reply to one request head: a 308 to
/// `https://<host>[:https_port]<path>`, or a 400 when the request has
/// no usable `Host` (the reply never echoes what it could not read as
/// a host name or a path).
/// @param head The request as received, up to the blank line.
/// @param https_port The port HTTPS is served on.
auto RedirectReply(std::string_view head, std::uint16_t https_port)
    -> std::string;

/// The listener. Starts a thread; stops and joins it on destruction.
class HttpsRedirector {
 public:
  HttpsRedirector() = default;
  ~HttpsRedirector();
  HttpsRedirector(const HttpsRedirector &) = delete;
  auto operator=(const HttpsRedirector &) -> HttpsRedirector & = delete;

  /// Bind `bind_addr:port` and start answering.
  /// @param bind_addr An IPv4 or IPv6 address.
  /// @param port The HTTP port; 0 picks a free one (see Port).
  /// @param https_port Where the redirects point.
  /// @returns Nothing, or why the port could not be bound.
  auto Start(const std::string &bind_addr, std::uint16_t port,
             std::uint16_t https_port) -> std::expected<void, std::string>;

  /// The port it listens on, once started.
  auto Port() const -> std::uint16_t { return port_; }

  /// Stop answering. Idempotent.
  auto Stop() -> void;

 private:
  auto Serve() -> void;

  int fd_ = -1;
  std::uint16_t port_ = 0;
  std::uint16_t https_port_ = 443;
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace einheit::ui

#endif  // INCLUDE_EINHEIT_UI_REDIRECT_H_
