/// @file test_redirect.cc
/// @brief The HTTP listener that only redirects: what it answers, and
/// what it refuses to repeat.
// Copyright (c) 2026 Einheit Networks

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <string>

#include <gtest/gtest.h>

#include "einheit/ui/redirect.h"

namespace einheit::ui {
namespace {

auto Location(const std::string &reply) -> std::string {
  const std::string key = "Location: ";
  const auto at = reply.find(key);
  if (at == std::string::npos) return {};
  return reply.substr(at + key.size(),
                      reply.find("\r\n", at) - at - key.size());
}

TEST(Redirect, TheSameHostAndPathOnHttps) {
  const auto r = RedirectReply(
      "GET /policy/rules?zone=lan HTTP/1.1\r\nHost: fw.lan\r\n\r\n", 443);
  EXPECT_TRUE(r.starts_with("HTTP/1.1 308 "));
  EXPECT_EQ(Location(r), "https://fw.lan/policy/rules?zone=lan");
  EXPECT_NE(r.find("Connection: close"), std::string::npos);
}

TEST(Redirect, ThePortOfTheRequestIsNotThePortOfTheAnswer) {
  EXPECT_EQ(Location(RedirectReply(
                "GET / HTTP/1.1\r\nhost: 10.9.0.1:80\r\n\r\n", 443)),
            "https://10.9.0.1/");
  EXPECT_EQ(Location(RedirectReply(
                "GET /x HTTP/1.1\r\nHost: 10.9.0.1\r\n\r\n", 8443)),
            "https://10.9.0.1:8443/x");
  EXPECT_EQ(Location(RedirectReply(
                "GET / HTTP/1.1\r\nHost: [fd00::1]:80\r\n\r\n", 443)),
            "https://[fd00::1]/");
}

TEST(Redirect, WhatIsNotAHostIsNotRepeated) {
  for (const char *head :
       {"GET / HTTP/1.1\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: \r\n\r\n",
        "GET / HTTP/1.1\r\nHost: evil.example/path\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: a b\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: x\"><script>\r\n\r\n",
        "GET / HTTP/1.1\r\nHost: [fd00::1\r\n\r\n", "", "garbage"}) {
    const auto r = RedirectReply(head, 443);
    EXPECT_TRUE(r.starts_with("HTTP/1.1 400 ")) << head;
    EXPECT_EQ(r.find("Location"), std::string::npos) << head;
  }
}

TEST(Redirect, APathThatIsNotPlainlyOneBecomesTheRoot) {
  for (const char *line :
       {"GET //evil.example/ HTTP/1.1", "GET http://evil.example/ HTTP/1.1",
        "GET /a\tb HTTP/1.1", "GET /\"x HTTP/1.1", "GET"}) {
    const auto r =
        RedirectReply(std::string(line) + "\r\nHost: fw.lan\r\n\r\n", 443);
    EXPECT_EQ(Location(r), "https://fw.lan/") << line;
  }
  const auto longpath = "GET /" + std::string(2000, 'a') + " HTTP/1.1";
  EXPECT_EQ(Location(RedirectReply(longpath + "\r\nHost: fw.lan\r\n\r\n",
                                   443)),
            "https://fw.lan/");
}

auto Ask(std::uint16_t port, const std::string &request) -> std::string {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  timeval tv{.tv_sec = 5, .tv_usec = 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  if (::connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
    ::close(fd);
    return {};
  }
  if (!request.empty()) {
    (void)::send(fd, request.data(), request.size(), MSG_NOSIGNAL);
  }
  std::string out;
  char buf[512];
  for (;;) {
    const auto n = ::recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) break;
    out.append(buf, static_cast<std::size_t>(n));
  }
  ::close(fd);
  return out;
}

TEST(Redirect, TheListenerAnswersAndCloses) {
  HttpsRedirector r;
  ASSERT_TRUE(r.Start("127.0.0.1", 0, 443).has_value());
  ASSERT_NE(r.Port(), 0);
  const auto reply =
      Ask(r.Port(), "GET /login HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
  EXPECT_EQ(Location(reply), "https://127.0.0.1/login");
  // A second caller is served after the first.
  EXPECT_TRUE(Ask(r.Port(), "GET / HTTP/1.1\r\nHost: a\r\n\r\n")
                  .starts_with("HTTP/1.1 308"));
}

TEST(Redirect, ASilentClientIsLetGoAndAHugeHeadIsNotReadToItsEnd) {
  HttpsRedirector r;
  ASSERT_TRUE(r.Start("127.0.0.1", 0, 443).has_value());
  const auto t0 = std::chrono::steady_clock::now();
  EXPECT_TRUE(Ask(r.Port(), "").starts_with("HTTP/1.1 400"));
  EXPECT_LT(std::chrono::steady_clock::now() - t0, std::chrono::seconds(4));
  const auto big = "GET / HTTP/1.1\r\nX: " + std::string(20000, 'a');
  EXPECT_TRUE(Ask(r.Port(), big).starts_with("HTTP/1.1 400"));
}

TEST(Redirect, AnAddressThatIsNotOneIsRefused) {
  HttpsRedirector r;
  EXPECT_FALSE(r.Start("not-an-address", 0, 443).has_value());
}

}  // namespace
}  // namespace einheit::ui
