/// @file test_listen_policy.cc
/// @brief Plain HTTP is for loopback only, unless asked for by name.
// Copyright (c) 2026 Einheit Networks

#include <gtest/gtest.h>

#include "einheit/ui/server.h"

namespace einheit::ui {
namespace {

TEST(ListenPolicy, LoopbackAddresses) {
  for (const auto *a : {"127.0.0.1", "127.8.9.10", "::1", "[::1]",
                        "localhost", "::ffff:127.0.0.1"}) {
    EXPECT_TRUE(IsLoopbackAddress(a)) << a;
  }
  for (const auto *a : {"0.0.0.0", "::", "10.0.0.1", "192.0.2.1",
                        "fe80::1", "::ffff:10.0.0.1", "box.example", "",
                        "128.0.0.1"}) {
    EXPECT_FALSE(IsLoopbackAddress(a)) << a;
  }
}

TEST(ListenPolicy, DefaultIsLoopback) {
  EXPECT_TRUE(CheckListenPolicy(ServerConfig{}).has_value());
}

TEST(ListenPolicy, PlainHttpOffHostIsRefused) {
  ServerConfig cfg;
  cfg.bind_addr = "0.0.0.0";
  auto r = CheckListenPolicy(cfg);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ServerError::InsecureBind);
  EXPECT_NE(r.error().message.find("--insecure-http"), std::string::npos);
  EXPECT_NE(r.error().message.find("0.0.0.0"), std::string::npos);
}

TEST(ListenPolicy, InsecureHttpIsAnExplicitChoice) {
  ServerConfig cfg;
  cfg.bind_addr = "192.0.2.1";
  cfg.insecure_http = true;
  EXPECT_TRUE(CheckListenPolicy(cfg).has_value());
}

TEST(ListenPolicy, TlsAnywhereIsFine) {
  ServerConfig cfg;
  cfg.bind_addr = "0.0.0.0";
  cfg.tls_cert_path = "/etc/cert.pem";
  cfg.tls_key_path = "/etc/key.pem";
  EXPECT_TRUE(CheckListenPolicy(cfg).has_value());
  // Half a TLS configuration is still plain HTTP.
  cfg.tls_key_path.clear();
  EXPECT_FALSE(CheckListenPolicy(cfg).has_value());
}

TEST(ListenPolicy, RunRefusesBeforeBinding) {
  App app;
  ServerConfig cfg;
  cfg.install_signals = false;
  cfg.bind_addr = "0.0.0.0";
  auto r = einheit::ui::Run(app, cfg);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().code, ServerError::InsecureBind);
}

}  // namespace
}  // namespace einheit::ui
