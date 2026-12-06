/// @file test_auth_form.cc
/// @brief Form decoding: urlencoded, multipart, and the bodies that
/// are neither.
// Copyright (c) 2026 Einheit Networks

#include <gtest/gtest.h>

#include <string>

#include "einheit/ui/auth/form.h"

namespace einheit::ui::auth {
namespace {

constexpr const char *kType = "multipart/form-data; boundary=XbX";

auto Part(const std::string &name, const std::string &value) -> std::string {
  return "--XbX\r\nContent-Disposition: form-data; name=\"" + name +
         "\"\r\n\r\n" + value + "\r\n";
}

TEST(Form, UrlencodedDecodes) {
  auto f = ParseForm("user=al%69ce&password=a+b%2Bc&empty=&flag");
  EXPECT_EQ(f["user"], "alice");
  EXPECT_EQ(f["password"], "a b+c");
  EXPECT_EQ(f.count("empty"), 1U);
  EXPECT_EQ(f.count("flag"), 1U);
}

TEST(Form, BoundaryIsReadFromTheContentType) {
  EXPECT_EQ(MultipartBoundary(kType), "XbX");
  EXPECT_EQ(MultipartBoundary("Multipart/Form-Data; charset=utf-8; "
                              "boundary=\"a b\""),
            "a b");
  EXPECT_EQ(MultipartBoundary("multipart/form-data"), "");
  EXPECT_EQ(MultipartBoundary("application/x-www-form-urlencoded"), "");
  EXPECT_EQ(MultipartBoundary("multipart/mixed; boundary=x"), "");
}

TEST(Form, MultipartFieldsDecode) {
  const auto body =
      Part("user", "alice") + Part("password", "p w\r\n+%41") + "--XbX--\r\n";
  auto f = ParseMultipart(body, "XbX");
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ((*f)["user"], "alice");
  // Nothing in a multipart value is an escape: it is the bytes sent.
  EXPECT_EQ((*f)["password"], "p w\r\n+%41");
}

TEST(Form, MultipartSkipsFilesAndKeepsTheFirstOfAName) {
  const std::string file =
      "--XbX\r\nContent-Disposition: form-data; name=\"up\"; "
      "filename=\"a.txt\"\r\nContent-Type: text/plain\r\n\r\nDATA\r\n";
  const auto body =
      file + Part("user", "one") + Part("user", "two") + "--XbX--";
  auto f = ParseMultipart(body, "XbX");
  ASSERT_TRUE(f.has_value());
  EXPECT_EQ(f->count("up"), 0U);
  EXPECT_EQ((*f)["user"], "one");
}

TEST(Form, MultipartThatDoesNotFollowItsBoundaryIsMalformed) {
  EXPECT_EQ(ParseMultipart("nothing here", "XbX").error(),
            FormError::Malformed);
  EXPECT_EQ(ParseMultipart(Part("user", "a"), "").error(),
            FormError::Malformed);
  // A part that never ends.
  EXPECT_EQ(ParseMultipart("--XbX\r\nContent-Disposition: form-data; "
                           "name=\"a\"\r\n\r\nvalue",
                           "XbX")
                .error(),
            FormError::Malformed);
  // Headers that never end.
  EXPECT_EQ(ParseMultipart("--XbX\r\nContent-Disposition: x", "XbX").error(),
            FormError::Malformed);
}

TEST(Form, BodyIsDecodedByItsContentType) {
  auto url = ParseFormBody("application/x-www-form-urlencoded; charset=UTF-8",
                           "a=1");
  ASSERT_TRUE(url.has_value());
  EXPECT_EQ((*url)["a"], "1");
  // No Content-Type is what a bare client sends with a urlencoded body.
  auto bare = ParseFormBody("", "a=2");
  ASSERT_TRUE(bare.has_value());
  EXPECT_EQ((*bare)["a"], "2");
  auto multi = ParseFormBody(kType, Part("a", "3") + "--XbX--");
  ASSERT_TRUE(multi.has_value());
  EXPECT_EQ((*multi)["a"], "3");
  EXPECT_EQ(ParseFormBody("application/json", "{}").error(),
            FormError::UnsupportedType);
  EXPECT_EQ(ParseFormBody("text/plain", "a=1").error(),
            FormError::UnsupportedType);
}

TEST(Form, AnOversizedBodyIsRefusedWhole) {
  const std::string big(kMaxFormBytes + 1, 'a');
  EXPECT_EQ(ParseFormBody("", big).error(), FormError::TooLarge);
  EXPECT_EQ(ParseFormBody(kType, big).error(), FormError::TooLarge);
  EXPECT_TRUE(ParseForm(big).empty());
}

}  // namespace
}  // namespace einheit::ui::auth
