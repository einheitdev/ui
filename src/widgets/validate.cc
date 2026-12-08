/// @file validate.cc
/// @brief The typed fields' validators. Every function here has its
/// twin in assets/console/widgets.js, in the same order and with the
/// same sentences; tests/widget_vectors.json holds both to it.
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/widgets/validate.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace einheit::ui::widgets {
namespace {

auto IsDigit(char c) -> bool { return c >= '0' && c <= '9'; }
auto IsHex(char c) -> bool {
  return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
auto IsAlpha(char c) -> bool {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
auto IsSpace(char c) -> bool {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
         c == '\v';
}

auto IsInt(std::string_view s) -> bool {
  return !s.empty() && std::all_of(s.begin(), s.end(), IsDigit);
}

auto SplitOn(std::string_view s, char sep) -> std::vector<std::string_view> {
  std::vector<std::string_view> out;
  std::size_t from = 0;
  while (true) {
    const auto at = s.find(sep, from);
    if (at == std::string_view::npos) {
      out.push_back(s.substr(from));
      return out;
    }
    out.push_back(s.substr(from, at - from));
    from = at + 1;
  }
}

auto ToNumber(std::string_view s) -> long long {
  long long n = 0;
  for (const char c : s) n = n * 10 + (c - '0');
  return n;
}

auto InRange(std::string_view s, long long lo, long long hi) -> bool {
  if (!IsInt(s) || s.size() > 15) return false;
  const auto n = ToNumber(s);
  return n >= lo && n <= hi;
}

auto IsIpv4(std::string_view s) -> bool {
  const auto parts = SplitOn(s, '.');
  if (parts.size() != 4) return false;
  for (const auto p : parts) {
    if (p.empty() || p.size() > 3 || !IsInt(p)) return false;
    if (p.size() > 1 && p.front() == '0') return false;
    if (ToNumber(p) > 255) return false;
  }
  return true;
}

auto IsIpv6(std::string_view s) -> bool {
  if (s.find(':') == std::string_view::npos) return false;
  for (const char c : s) {
    if (!IsHex(c) && c != ':' && c != '.') return false;
  }
  // The halves on either side of "::", as a split on "::" gives them.
  std::vector<std::string_view> halves;
  std::size_t from = 0;
  while (true) {
    const auto at = s.find("::", from);
    if (at == std::string_view::npos) {
      halves.push_back(s.substr(from));
      break;
    }
    halves.push_back(s.substr(from, at - from));
    from = at + 2;
  }
  if (halves.size() > 2) return false;
  int groups = 0;
  for (std::size_t h = 0; h < halves.size(); ++h) {
    if (halves[h].empty()) continue;
    const auto parts = SplitOn(halves[h], ':');
    for (std::size_t i = 0; i < parts.size(); ++i) {
      const auto p = parts[i];
      const bool last = h == halves.size() - 1 && i == parts.size() - 1;
      if (last && p.find('.') != std::string_view::npos) {
        if (!IsIpv4(p)) return false;
        groups += 2;
      } else {
        if (p.empty() || p.size() > 4 ||
            !std::all_of(p.begin(), p.end(), IsHex)) {
          return false;
        }
        groups += 1;
      }
    }
  }
  return halves.size() == 2 ? groups <= 7 : groups == 8;
}

// The family of a prefix (4 or 6), or 0 when it is none of `family`
// (0 for either).
auto PrefixOf(std::string_view s, int family) -> int {
  const auto slash = s.find('/');
  if (slash == std::string_view::npos) return 0;
  const auto addr = s.substr(0, slash);
  const auto len = s.substr(slash + 1);
  if (!IsInt(len) || len.size() > 3) return 0;
  if (family != 6 && IsIpv4(addr) && ToNumber(len) <= 32) return 4;
  if (family != 4 && IsIpv6(addr) && ToNumber(len) <= 128) return 6;
  return 0;
}

auto IsLabel(std::string_view s) -> bool {
  if (s.empty() || s.size() > 63) return false;
  const auto alnum = [](char c) { return IsAlpha(c) || IsDigit(c); };
  if (!alnum(s.front()) || !alnum(s.back())) return false;
  return std::all_of(s.begin(), s.end(),
                     [&](char c) { return alnum(c) || c == '-'; });
}

auto IsHostname(std::string_view s) -> bool {
  if (s.empty() || s.size() > 253 || s.front() == '-') return false;
  if (std::all_of(s.begin(), s.end(),
                  [](char c) { return IsDigit(c) || c == '.'; })) {
    return false;
  }
  if (s.back() == '.') s.remove_suffix(1);
  const auto labels = SplitOn(s, '.');
  return std::all_of(labels.begin(), labels.end(), IsLabel);
}

auto IsPortOrRange(std::string_view s) -> bool {
  const auto ends = SplitOn(s, '-');
  if (ends.size() == 1) return InRange(s, 1, 65535);
  if (ends.size() != 2) return false;
  return InRange(ends[0], 1, 65535) && InRange(ends[1], 1, 65535) &&
         ToNumber(ends[0]) <= ToNumber(ends[1]);
}

// A valid dotted quad as a number.
auto Ipv4Number(std::string_view s) -> std::uint32_t {
  std::uint32_t n = 0;
  for (const auto p : SplitOn(s, '.')) {
    n = (n << 8) | static_cast<std::uint32_t>(ToNumber(p));
  }
  return n;
}

auto Ipv4Text(std::uint32_t n) -> std::string {
  return std::to_string(n >> 24) + "." + std::to_string((n >> 16) & 255) +
         "." + std::to_string((n >> 8) & 255) + "." +
         std::to_string(n & 255);
}

// A pool of addresses: <first>-<last>, or a network whose host
// addresses it is (the network and broadcast addresses are not), so
// /30 or wider and with its host bits clear. '' or why not.
auto CheckIp4Range(const std::string &v) -> std::string {
  const auto slash = v.find('/');
  if (slash != std::string::npos) {
    const auto addr = std::string_view(v).substr(0, slash);
    const auto len = std::string_view(v).substr(slash + 1);
    const bool len_ok = len == "0" || (IsInt(len) && len.size() <= 2 &&
                                       len.front() != '0');
    if (IsIpv4(addr) && len_ok && ToNumber(len) <= 32) {
      const auto bits = static_cast<int>(ToNumber(len));
      if (bits > 30) {
        return v + " is too small to hand addresses out of: a prefix "
                   "needs to be /30 or wider";
      }
      const std::uint32_t mask =
          bits == 0 ? 0u : 0xffffffffu << (32 - bits);
      const auto net = Ipv4Number(addr) & mask;
      if (net != Ipv4Number(addr)) {
        return v + " has host bits set: the network is " + Ipv4Text(net) +
               "/" + std::to_string(bits);
      }
      return "";
    }
  } else {
    const auto ends = SplitOn(v, '-');
    if (ends.size() == 2 && IsIpv4(ends[0]) && IsIpv4(ends[1])) return "";
  }
  return v + " is not a range of two IPv4 addresses or a prefix, like "
             "192.0.2.100-192.0.2.200 or 192.0.2.0/24";
}

auto IsMac(std::string_view s) -> bool {
  if (s.size() != 17) return false;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (i % 3 == 2) {
      if (c != ':') return false;
    } else if (!(IsDigit(c) || (c >= 'a' && c <= 'f'))) {
      return false;
    }
  }
  return true;
}

auto IsName(std::string_view s, std::string_view extra, std::size_t most,
            bool underscore_first) -> bool {
  if (s.empty() || s.size() > most) return false;
  if (!IsAlpha(s.front()) && !(underscore_first && s.front() == '_')) {
    return false;
  }
  return std::all_of(s.begin() + 1, s.end(), [&](char c) {
    return IsAlpha(c) || IsDigit(c) ||
           extra.find(c) != std::string_view::npos;
  });
}

auto IsDuration(std::string_view s) -> bool {
  if (s == "infinite") return true;
  if (s.empty()) return false;
  const char unit = s.back();
  if (unit == 's' || unit == 'm' || unit == 'h' || unit == 'd') {
    s.remove_suffix(1);
  }
  return !s.empty() && s.size() <= 9 && IsInt(s) && s.front() != '0';
}

// One PEM block after another and nothing else.
auto IsPem(std::string_view s) -> bool {
  constexpr std::string_view kBegin = "-----BEGIN ";
  constexpr std::string_view kDashes = "-----";
  bool any = false;
  std::size_t at = 0;
  while (true) {
    while (at < s.size() && IsSpace(s[at])) ++at;
    if (at == s.size()) return any;
    if (s.substr(at, kBegin.size()) != kBegin) return false;
    const auto name_at = at + kBegin.size();
    const auto name_end = s.find(kDashes, name_at);
    if (name_end == std::string_view::npos || name_end == name_at) {
      return false;
    }
    const auto name = s.substr(name_at, name_end - name_at);
    for (const char c : name) {
      if (!((c >= 'A' && c <= 'Z') || IsDigit(c) || c == ' ')) return false;
    }
    const auto body_at = name_end + kDashes.size();
    const std::string end = "-----END " + std::string(name) + "-----";
    const auto end_at = s.find(end, body_at);
    if (end_at == std::string_view::npos || end_at == body_at) return false;
    for (const char c : s.substr(body_at, end_at - body_at)) {
      if (!(IsAlpha(c) || IsDigit(c) || c == '+' || c == '/' || c == '=' ||
            IsSpace(c))) {
        return false;
      }
    }
    any = true;
    at = end_at + end.size();
  }
}

auto Trim(std::string_view s) -> std::string_view {
  while (!s.empty() && IsSpace(s.front())) s.remove_prefix(1);
  while (!s.empty() && IsSpace(s.back())) s.remove_suffix(1);
  return s;
}

// -- ssh-pubkey ----------------------------------------------------------
//
// One OpenSSH public key per line, as a .pub file holds it: the type,
// the key in base64, and a comment. What a box should let in, and
// nothing that changes what a key may do: no options before the type
// (command=, from=), no certificates, no DSA, no RSA under 3072 bits.
// A private key pasted by mistake is named as one, so that whoever
// pasted it knows it was refused for that and not kept.

constexpr std::size_t kSshMaxKeys = 20;
constexpr std::size_t kSshMaxLine = 16384;
constexpr std::size_t kSshMaxComment = 256;
constexpr int kSshRsaMinBits = 3072;
constexpr int kSshRsaMaxBits = 16384;

constexpr std::array<std::string_view, 7> kSshTypes = {{
    "ssh-ed25519",
    "ecdsa-sha2-nistp256",
    "ecdsa-sha2-nistp384",
    "ecdsa-sha2-nistp521",
    "ssh-rsa",
    "sk-ssh-ed25519@openssh.com",
    "sk-ecdsa-sha2-nistp256@openssh.com",
}};

auto IsSshType(std::string_view t) -> bool {
  return std::find(kSshTypes.begin(), kSshTypes.end(), t) != kSshTypes.end();
}

// A word that names a key type, taken or not.
auto LooksLikeSshType(std::string_view t) -> bool {
  return t.starts_with("ssh-") || t.starts_with("ecdsa-") ||
         t.starts_with("sk-") || t.find("@openssh.com") != t.npos;
}

auto Base64Value(char c) -> int {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (IsDigit(c)) return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

// Strict base64: the standard alphabet, padded to a multiple of four.
auto DecodeBase64(std::string_view s, std::string *out) -> bool {
  if (s.empty() || s.size() % 4 != 0) return false;
  out->clear();
  for (std::size_t i = 0; i < s.size(); i += 4) {
    int v[4];
    int pad = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = s[i + k];
      if (c == '=') {
        // Padding only at the very end, and at most two.
        if (i + 4 != s.size() || k < 2) return false;
        v[k] = 0;
        ++pad;
      } else {
        if (pad) return false;
        v[k] = Base64Value(c);
        if (v[k] < 0) return false;
      }
    }
    const std::uint32_t n = (v[0] << 18) | (v[1] << 12) | (v[2] << 6) | v[3];
    out->push_back(static_cast<char>((n >> 16) & 0xff));
    if (pad < 2) out->push_back(static_cast<char>((n >> 8) & 0xff));
    if (pad < 1) out->push_back(static_cast<char>(n & 0xff));
  }
  return true;
}

// The SSH wire format's `string`: a 32-bit length, then the bytes.
auto ReadSshString(std::string_view *blob, std::string_view *out) -> bool {
  if (blob->size() < 4) return false;
  const auto *b = reinterpret_cast<const unsigned char *>(blob->data());
  const std::uint32_t len = (std::uint32_t{b[0]} << 24) |
                            (std::uint32_t{b[1]} << 16) |
                            (std::uint32_t{b[2]} << 8) | b[3];
  if (len > blob->size() - 4) return false;
  *out = blob->substr(4, len);
  blob->remove_prefix(4 + len);
  return true;
}

// Bits of a positive mpint, or -1 for one that is not.
auto MpintBits(std::string_view m) -> int {
  if (m.empty() || (static_cast<unsigned char>(m[0]) & 0x80)) return -1;
  while (!m.empty() && m[0] == '\0') m.remove_prefix(1);
  if (m.empty()) return -1;
  int top = 0;
  for (auto c = static_cast<unsigned char>(m[0]); c; c >>= 1) ++top;
  return static_cast<int>((m.size() - 1) * 8) + top;
}

auto Damaged() -> std::string {
  return "The key's data is damaged: copy the whole line again";
}

// The blob of a key of type `type` (one of kSshTypes), held to its
// type's layout exactly. "" when it is a key this field takes.
auto CheckSshBlob(std::string_view type, std::string_view blob)
    -> std::string {
  std::string_view name;
  if (!ReadSshString(&blob, &name) || name != type) return Damaged();
  std::string_view a, b, c;
  if (type == "ssh-ed25519") {
    if (!ReadSshString(&blob, &a) || a.size() != 32) return Damaged();
  } else if (type == "sk-ssh-ed25519@openssh.com") {
    if (!ReadSshString(&blob, &a) || a.size() != 32 ||
        !ReadSshString(&blob, &b) || b.empty()) {
      return Damaged();
    }
  } else if (type.starts_with("ecdsa-sha2-") ||
             type == "sk-ecdsa-sha2-nistp256@openssh.com") {
    const bool sk = type.starts_with("sk-");
    const auto curve = sk ? std::string_view("nistp256") : type.substr(11);
    const std::size_t point = curve == "nistp256"   ? 65
                              : curve == "nistp384" ? 97
                                                    : 133;
    if (!ReadSshString(&blob, &a) || a != curve ||
        !ReadSshString(&blob, &b) || b.size() != point || b[0] != '\x04') {
      return Damaged();
    }
    if (sk && (!ReadSshString(&blob, &c) || c.empty())) return Damaged();
  } else if (type == "ssh-rsa") {
    if (!ReadSshString(&blob, &a) || !ReadSshString(&blob, &b)) {
      return Damaged();
    }
    const int bits = MpintBits(b);
    if (MpintBits(a) < 0 || bits < 0) return Damaged();
    if (bits < kSshRsaMinBits) {
      return "This RSA key has " + std::to_string(bits) +
             " bits: 3072 or more are taken";
    }
    if (bits > kSshRsaMaxBits) {
      return "This RSA key has " + std::to_string(bits) +
             " bits: at most 16384 are taken";
    }
  }
  return blob.empty() ? "" : Damaged();
}

// One line of the field: one key.
auto CheckSshLine(std::string_view line) -> std::string {
  if (line.size() > kSshMaxLine) return Damaged();
  const auto sp = line.find(' ');
  const auto type = line.substr(0, sp);
  if (!IsSshType(type)) {
    if (type.find("-cert-v01@openssh.com") != type.npos) {
      return "A certificate is not taken: paste the plain public key";
    }
    // A taken type later on the line: options were written before it.
    std::size_t at = sp;
    while (at != std::string_view::npos) {
      const auto next = line.find(' ', at + 1);
      const auto word = line.substr(
          at + 1, next == line.npos ? line.npos : next - at - 1);
      if (IsSshType(word)) {
        return "Options before the key, like command= or from=, are not "
               "taken: paste the key alone, starting with its type";
      }
      at = next;
    }
    if (LooksLikeSshType(type) && type.find('=') == type.npos) {
      return std::string(type) +
             " keys are not taken: use ed25519, ECDSA, RSA of 3072 bits or "
             "more, or a security key";
    }
    return "This is not an SSH public key: a line like ssh-ed25519 AAAA... "
           "name";
  }
  if (sp == std::string_view::npos) return Damaged();
  const auto rest = line.substr(sp + 1);
  const auto sp2 = rest.find(' ');
  const auto data = rest.substr(0, sp2);
  const auto comment = sp2 == std::string_view::npos ? std::string_view()
                                                     : rest.substr(sp2 + 1);
  std::string blob;
  if (!DecodeBase64(data, &blob)) return Damaged();
  if (auto why = CheckSshBlob(type, blob); !why.empty()) return why;
  const bool control =
      std::any_of(comment.begin(), comment.end(), [](char ch) {
        const auto u = static_cast<unsigned char>(ch);
        return u < 0x20 || u == 0x7f;
      });
  if (control) return "The comment after the key is one line of text";
  if (comment.size() > kSshMaxComment) {
    return "The comment after the key is longer than 256 characters";
  }
  return "";
}

auto CheckSshPubkeys(std::string_view v) -> std::string {
  if (v.find("PRIVATE KEY-----") != v.npos ||
      v.find("PuTTY-User-Key-File") != v.npos) {
    return "This is a private key: paste the public key instead, the line "
           "in the .pub file. A private key is never kept";
  }
  if (v.find("BEGIN SSH2 PUBLIC KEY") != v.npos) {
    return "This is an SSH2 key file: convert it with ssh-keygen -i -f "
           "<file> and paste the line that prints";
  }
  std::vector<std::string_view> lines;
  for (const auto line : SplitOn(v, '\n')) {
    if (!line.empty()) lines.push_back(line);
  }
  if (lines.size() > kSshMaxKeys) return "At most 20 keys at once";
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto why = CheckSshLine(lines[i]);
    if (why.empty()) continue;
    return lines.size() > 1 ? "Line " + std::to_string(i + 1) + ": " + why
                            : why;
  }
  return "";
}

// Line breaks made one, each line trimmed and its blanks made single
// spaces, empty lines gone.
auto TidySshPubkeys(std::string_view v) -> std::string {
  std::string out;
  std::string line;
  auto flush = [&] {
    while (!line.empty() && line.back() == ' ') line.pop_back();
    if (line.empty()) return;
    if (!out.empty()) out.push_back('\n');
    out += line;
    line.clear();
  };
  for (const char c : v) {
    if (c == '\n' || c == '\r') {
      flush();
    } else if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
      if (!line.empty() && line.back() != ' ') line.push_back(' ');
    } else {
      line.push_back(c);
    }
  }
  flush();
  return out;
}

auto Lower(std::string_view s) -> std::string {
  std::string out(s);
  for (auto &c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

// The pieces of a list: spaces, commas, semicolons and line breaks
// all separate.
auto Pieces(std::string_view s) -> std::vector<std::string> {
  std::vector<std::string> out;
  std::string cur;
  for (const char c : s) {
    if (IsSpace(c) || c == ',' || c == ';') {
      if (!cur.empty()) out.push_back(cur);
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

struct Type {
  std::string_view name;
  // The value is one text, never a list, and keeps its case.
  bool whole = false;
  // Case carries meaning (a name, a path).
  bool keep_case = false;
};

constexpr std::array<Type, 23> kTypes = {{
    {"ipv4"}, {"ipv6"}, {"ip"}, {"cidr4"}, {"cidr"}, {"ip-or-cidr"},
    {"ip4-or-cidr4"}, {"ip4-range"}, {"mac"}, {"port"}, {"port-range"},
    {"host"}, {"hostname"}, {"ifname", false, true},
    {"ident", false, true}, {"label", false, true}, {"int"},
    {"duration"},
    {"path", false, true}, {"pem", true, true}, {"comment", true, true},
    {"secret", true, true}, {"ssh-pubkey", true, true},
}};

auto Find(std::string_view type) -> const Type * {
  for (const auto &t : kTypes) {
    if (t.name == type) return &t;
  }
  return nullptr;
}

auto TidyOne(const Type &t, std::string_view raw, const FieldOptions &opts)
    -> std::string {
  std::string v(Trim(raw));
  if (!t.keep_case && !t.whole) v = Lower(v);
  if (t.name == "mac") {
    std::string hex;
    for (const char c : v) {
      if (c == '-' || c == ':' || c == '.' || IsSpace(c)) continue;
      hex.push_back(c);
    }
    if (hex.size() == 12 && std::all_of(hex.begin(), hex.end(), IsHex)) {
      std::string out;
      for (std::size_t i = 0; i < 12; i += 2) {
        if (i) out.push_back(':');
        out += Lower(hex.substr(i, 2));
      }
      return out;
    }
  } else if (t.name == "int" && !opts.units.empty()) {
    // 100,000, 1.5k or 64KiB is the integer it reads as; what reads as
    // none stays as typed, to be refused in the person's own words.
    const auto n = numbers::Parse(v, numbers::UnitsOf(opts.units),
                                  opts.number_format);
    if (n) return std::to_string(*n);
  } else if (t.name == "duration") {
    std::string out;
    for (const char c : v) {
      if (!IsSpace(c)) out.push_back(c);
    }
    return Lower(out);
  } else if (t.name == "pem") {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
      if (v[i] == '\r') {
        out.push_back('\n');
        if (i + 1 < v.size() && v[i + 1] == '\n') ++i;
      } else {
        out.push_back(v[i]);
      }
    }
    return std::string(Trim(out));
  } else if (t.name == "ssh-pubkey") {
    return TidySshPubkeys(v);
  }
  return v;
}

auto CheckOne(const Type &t, const std::string &v, const FieldOptions &opts)
    -> std::string {
  const auto n = t.name;
  if (n == "ipv4") {
    return IsIpv4(v) ? "" : v + " is not an IPv4 address, like 192.0.2.1";
  }
  if (n == "ipv6") {
    return IsIpv6(v) ? "" : v + " is not an IPv6 address, like 2001:db8::1";
  }
  if (n == "ip") {
    return IsIpv4(v) || IsIpv6(v)
               ? ""
               : v + " is not an address, like 192.0.2.1 or 2001:db8::1";
  }
  if (n == "cidr4") {
    return PrefixOf(v, 4) ? ""
                          : v + " is not an IPv4 prefix, like 192.0.2.0/24";
  }
  if (n == "cidr") {
    return PrefixOf(v, 0) ? ""
                          : v + " is not an address with its prefix "
                                "length, like 192.0.2.0/24 or 2001:db8::/64";
  }
  if (n == "ip-or-cidr") {
    return IsIpv4(v) || IsIpv6(v) || PrefixOf(v, 0)
               ? ""
               : v + " is not an address or a prefix, like 192.0.2.7 or "
                     "192.0.2.0/24";
  }
  if (n == "ip4-or-cidr4") {
    return IsIpv4(v) || PrefixOf(v, 4)
               ? ""
               : v + " is not an IPv4 address or prefix, like 192.0.2.7 "
                     "or 192.0.2.0/24";
  }
  if (n == "ip4-range") return CheckIp4Range(v);
  if (n == "mac") {
    return IsMac(v) ? ""
                    : v + " is not a MAC address, like 52:54:00:f1:00:aa";
  }
  if (n == "port") {
    return InRange(v, 1, 65535)
               ? ""
               : v + " is not a port: a number from 1 to 65535";
  }
  if (n == "port-range") {
    return IsPortOrRange(v) ? ""
                            : v + " is not a port or a range of ports, "
                                  "like 443 or 8000-8010";
  }
  if (n == "host") {
    return IsIpv4(v) || IsIpv6(v) || IsHostname(v)
               ? ""
               : v + " is not an address or a host name";
  }
  if (n == "hostname") {
    return IsHostname(v) ? ""
                         : v + " is not a host name: letters, digits and "
                               "hyphens, joined by dots";
  }
  if (n == "ifname") {
    return IsName(v, "_.-", 15, false)
               ? ""
               : v + " is not an interface name: a letter, then at most "
                     "14 letters, digits, \".\", \"_\" or \"-\"";
  }
  if (n == "ident") {
    return IsName(v, "_", 63, true)
               ? ""
               : v + " is not a name: letters, digits and _, starting "
                     "with a letter";
  }
  if (n == "label") {
    const bool first =
        !v.empty() && (IsAlpha(v.front()) || IsDigit(v.front()));
    return first && v.size() <= 63 &&
                   std::all_of(v.begin(), v.end(), [](char c) {
                     return IsAlpha(c) || IsDigit(c) || c == '-' ||
                            c == '_';
                   })
               ? ""
               : v + " is not a name: letters, digits, - and _, starting "
                     "with a letter or a digit";
  }
  if (n == "int") {
    const auto lo = opts.min.value_or(0);
    const auto hi = opts.max.value_or(4294967295LL);
    return InRange(v, lo, hi) ? ""
                              : v + " is not a number from " +
                                    std::to_string(lo) + " to " +
                                    std::to_string(hi);
  }
  if (n == "duration") {
    return IsDuration(v) ? ""
                         : v + " is not a time: a number of seconds, or "
                               "one with s, m, h or d, like 30m or 12h";
  }
  if (n == "path") {
    const bool clean = std::none_of(v.begin(), v.end(), [](char c) {
      return c == '"' || c == '\\' || IsSpace(c);
    });
    return !v.empty() && v.front() == '/' && clean
               ? ""
               : v + " is not an absolute path without spaces or quotes";
  }
  if (n == "pem") {
    return IsPem(v) ? ""
                    : "This is not PEM text: it begins with -----BEGIN "
                      "and ends with -----END";
  }
  if (n == "comment") {
    const bool control = std::any_of(v.begin(), v.end(), [](char c) {
      const auto u = static_cast<unsigned char>(c);
      return u < 0x20 || u == 0x7f;
    });
    return control ? "A comment is one line of text" : "";
  }
  if (n == "ssh-pubkey") return CheckSshPubkeys(v);
  return "";
}

}  // namespace

auto KnownTypes() -> std::vector<std::string> {
  std::vector<std::string> out;
  for (const auto &t : kTypes) out.emplace_back(t.name);
  return out;
}

auto Tidy(std::string_view type, std::string_view value,
          const FieldOptions &opts) -> std::string {
  const auto *t = Find(type);
  if (!t) return std::string(value);
  if (t->name == "secret") return std::string(value);
  if (!opts.list.empty() && !t->whole) {
    std::string out;
    for (const auto &piece : Pieces(value)) {
      if (!out.empty()) out += opts.list == "comma" ? ", " : " ";
      out += TidyOne(*t, piece, opts);
    }
    return out;
  }
  return TidyOne(*t, value, opts);
}

auto Validate(std::string_view type, std::string_view value,
              const FieldOptions &opts) -> std::string {
  const auto *t = Find(type);
  if (!t) return "";
  const auto v = Tidy(type, value, opts);
  if (v.empty()) return opts.required ? "This field is needed" : "";
  const auto items = !opts.list.empty() && !t->whole
                         ? Pieces(v)
                         : std::vector<std::string>{v};
  for (const auto &item : items) {
    if (std::find(opts.words.begin(), opts.words.end(), item) !=
        opts.words.end()) {
      continue;
    }
    const auto why = CheckOne(*t, item, opts);
    if (why.empty()) continue;
    if (opts.msg.empty()) return why;
    // The product's own sentence; a {} in it is the refused value.
    std::string said = opts.msg;
    for (auto at = said.find("{}"); at != std::string::npos;
         at = said.find("{}", at + item.size())) {
      said.replace(at, 2, item);
    }
    return said;
  }
  return "";
}

}  // namespace einheit::ui::widgets
