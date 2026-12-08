/// @file gate.h
/// @brief The HTTP side of UI authentication: a Crow middleware that
/// every request passes, and the login and logout routes.
///
/// The gate is a global middleware rather than a wrapper each route
/// remembers to use, so a route added later is protected without
/// anyone thinking about it. Until it is armed with InstallAuth it
/// passes everything through, which is what the framework's own unit
/// tests rely on; a product binary that serves real data arms it
/// before it mounts a single route.
///
/// Armed, it allows exactly:
///   - with no accounts yet (or an unreadable account file): the
///     configured public paths, and for everything else a setup page
///     saying how to create an account;
///   - with accounts: the public paths and `/login` to anyone, and
///     every other path, including WebSocket upgrades, only with a
///     live session cookie.
///
/// **Every state-changing request carries a CSRF token.** A request
/// with a session whose method is not GET or HEAD is refused with 403
/// unless it carries the session's token, in the `X-CSRF-Token` header
/// or in a `csrf` form field. The token is `CurrentCsrfToken()`; the
/// layouts put it in `meta.csrf`, in a `<meta name="csrf-token">` and
/// in `hx-headers`, so every HTMX request sends it and a plain form
/// needs only `<input type="hidden" name="csrf" value="{{ meta.csrf }}">`.
/// A route added later is covered without anyone thinking about it.
/// The login form, which has no session yet, is covered by a token in
/// a cookie of its own that the form must repeat (`LoginCsrfCookie`).
///
/// **A path no route has is not an oracle.** Crow answers one before
/// any middleware runs, so an anonymous caller could tell which paths
/// exist. `InstallNotFound` (auth/routes.h), called after every other
/// route is mounted, registers a last rule that matches any path: the
/// gate then sees those requests too, and 404 is something only a
/// logged-in caller is told.
///
/// WebSocket upgrades need extra care. Crow runs the middleware for
/// an upgrade but then hands the socket to the WebSocket rule whether
/// or not the middleware answered, so the gate cannot refuse one by
/// writing a response. It instead points the request at a path no
/// rule has, which Crow refuses; and the framework's own WebSocket
/// routes also check UpgradeAllowed in `onaccept`, so the refusal
/// does not rest on one mechanism.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_GATE_H_
#define INCLUDE_EINHEIT_UI_AUTH_GATE_H_

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <crow.h>
#include <nlohmann/json.hpp>

#include "einheit/ui/auth/authenticator.h"

namespace einheit::ui::render {
class TemplateEngine;
}  // namespace einheit::ui::render

namespace einheit::ui::auth {

/// What the setup page's form asks for.
struct SetupAsk {
  /// The one-time code, as typed.
  std::string code;
  /// The first account's name.
  std::string user;
  /// Its password. The callee wipes nothing: the gate does, after.
  std::string password;
  /// The address the request came from.
  std::string remote;
};

/// What became of it.
struct SetupResult {
  /// The account exists now.
  bool ok = false;
  /// Why not, for the page. Never says whether a code was close.
  std::string error;
  /// The code was wrong (counted against the address), as opposed to
  /// a name or a password the product will not take.
  bool wrong_code = false;
};

/// How the gate presents itself.
struct GateConfig {
  /// Session cookie name. With `secure_cookie` the `__Host-` prefix
  /// is added, which tells the browser to accept the cookie only over
  /// HTTPS, for this exact host, with Path=/.
  std::string cookie_name = "einheit_session";
  /// Mark the cookie Secure. Set it whenever the server serves TLS.
  bool secure_cookie = false;
  /// Paths served without a session, matched exactly. Only what the
  /// login and setup pages themselves load belongs here: nothing in
  /// this list may carry data.
  std::vector<std::string> public_paths = {"/assets/base.css"};
  /// Product name shown on the login and setup pages.
  std::string product = "einheit";
  /// The command that creates the first account, shown on the setup
  /// page, e.g. `einheit-f set ui user <name> role admin`.
  std::string setup_command;
  /// Extra values for the login and setup templates, asked on every
  /// render: a product's own login page can show its host name or a
  /// one-line state. Whatever this returns is shown to callers who
  /// have NOT logged in, so it must carry nothing they should not
  /// know. Keys the gate sets itself (`error`, `kind`, `next`, `user`,
  /// `csrf`, `product`, ...) are not overridden. May be empty.
  std::function<nlohmann::json()> page_extra;
  /// Where a login that was going nowhere in particular lands: asked
  /// with the user's name when `next` is `/`, for a product that lets
  /// each user choose a start page. What it returns goes through
  /// `SafeNext`, so it can only ever be a path of this site; empty is
  /// `/`. A login sent to a page keeps that page. May be empty.
  std::function<std::string(const std::string &user)> landing;
  /// The first account, made from the setup page. Unset (the
  /// default), the page has no form: it names `setup_command` and the
  /// account is made on the box.
  ///
  /// Set, the page asks for a setup code, a name and a password, and
  /// a form posted to `/setup` while no account exists is handed to
  /// this function. The page must not be an open door, and what keeps
  /// it shut is the product's: it decides what the code is, where it
  /// is shown, and that it works once. The gate does its own part
  /// before it calls: the form's token, the password's length and
  /// that it was typed the same twice, and a limit on wrong tries per
  /// address (the login's own limiter, so five wrong codes lock an
  /// address out as five wrong passwords do).
  std::function<SetupResult(const SetupAsk &)> setup;
  /// Send `Strict-Transport-Security` (180 days) with every reply.
  /// For a product to turn on only when its certificate is one a
  /// browser accepts: with a self-signed one the header would turn
  /// the warning a user may click through into one they may not.
  bool hsts = false;
};

/// The gate's armed state. Shared by the middleware and the routes.
struct GateState {
  /// Account file, sessions and limiter. Borrowed.
  Authenticator *auth = nullptr;
  /// Renders the login and setup pages. Borrowed; may be null, in
  /// which case plain-text pages are served.
  const render::TemplateEngine *templates = nullptr;
  /// Presentation.
  GateConfig cfg;
  /// Keys the per-session CSRF tokens. Random per process, so a token
  /// dies with the sessions it belonged to.
  std::string csrf_key;
};

/// Crow middleware. Every request passes `before_handle`.
struct AuthGate {
  /// Per-request context Crow keeps for the middleware.
  struct context {
    /// The caller, when the request carried a live session.
    std::optional<Principal> principal;
  };

  /// Decide whether the request may reach its route.
  /// @param req Request (its URL is rewritten to refuse an upgrade).
  /// @param res Response, filled and ended when refused.
  /// @param ctx Per-request context.
  void before_handle(crow::request &req, crow::response &res,
                     context &ctx);

  /// Add the security headers every response carries.
  /// @param req Request.
  /// @param res Response.
  /// @param ctx Per-request context.
  void after_handle(crow::request &req, crow::response &res,
                    context &ctx);

  /// Null until InstallAuth arms the gate.
  std::shared_ptr<GateState> state;
};

/// The caller of the request this thread is handling, if it carried a
/// live session. Set by the gate before the route runs, so a route
/// handler (and the layout render it calls) can read it without the
/// app. Meaningful only on the thread running the route handler.
/// @returns The principal, or nullopt.
auto CurrentPrincipal() -> std::optional<Principal>;

/// The CSRF token of the session this thread's request carried, or
/// empty without one. What a template puts in a form's `csrf` field.
/// Meaningful only on the thread running the route handler.
/// @returns The token.
auto CurrentCsrfToken() -> std::string;

/// The CSRF token that belongs to a session.
/// @param state The gate's state.
/// @param session_token The session cookie's value.
/// @returns Hex digest keyed by the gate's `csrf_key`.
auto CsrfTokenFor(const GateState &state, std::string_view session_token)
    -> std::string;

/// Compare two tokens in constant time. Empty never matches.
/// @param a One token.
/// @param b The other.
/// @returns true when both are non-empty and equal.
auto TokensEqual(std::string_view a, std::string_view b) -> bool;

/// The name of the cookie that carries the login form's CSRF token.
/// @param cfg Gate configuration.
/// @returns `<cookie_name>_csrf`.
auto LoginCsrfCookieName(const GateConfig &cfg) -> std::string;

/// The Set-Cookie value for the login form's CSRF token.
/// @param cfg Gate configuration.
/// @param token The token the form repeats.
/// @returns Header value.
auto LoginCsrfCookie(const GateConfig &cfg, std::string_view token)
    -> std::string;

/// Value of cookie `name` in the request's Cookie header.
/// @param cookie_header The raw header.
/// @param name Cookie name.
/// @returns The value, or empty.
auto CookieValue(std::string_view cookie_header, std::string_view name)
    -> std::string;

/// A post-login redirect target that cannot leave this site: a path
/// starting with a single `/`, without control characters or a
/// backslash. Anything else becomes "/".
/// @param next Requested target.
/// @returns A safe local path.
auto SafeNext(std::string_view next) -> std::string;

/// Whether a request's Origin header, if it has one, names the host
/// the request was sent to. A browser sends Origin on every POST and
/// WebSocket upgrade, so a cross-site form or socket fails this.
/// @param origin Origin header (may be empty).
/// @param host Host header.
/// @returns true when absent or same-origin.
auto SameOrigin(std::string_view origin, std::string_view host) -> bool;

/// The effective cookie name for `cfg`.
/// @param cfg Gate configuration.
/// @returns `cfg.cookie_name`, with `__Host-` when secure.
auto EffectiveCookieName(const GateConfig &cfg) -> std::string;

/// The Set-Cookie value that opens a session.
/// @param cfg Gate configuration.
/// @param token Session token.
/// @returns Header value.
auto SessionCookie(const GateConfig &cfg, std::string_view token)
    -> std::string;

/// The Set-Cookie value that removes the session cookie.
/// @param cfg Gate configuration.
/// @returns Header value.
auto ClearedCookie(const GateConfig &cfg) -> std::string;

/// Decide, for a WebSocket route's `onaccept`, whether this upgrade
/// may proceed. True when the gate is not armed.
/// @param state The gate's state (null = not armed).
/// @param req The upgrade request.
/// @returns true to accept.
auto UpgradeAllowed(const std::shared_ptr<GateState> &state,
                    const crow::request &req) -> bool;

/// Who opened a WebSocket, for a route that acts for its caller.
struct UpgradeCaller {
  /// The account and its role, as the account file says now.
  Principal principal;
  /// The session cookie's value: what `SessionPrincipal` asks about
  /// later, while the socket is open. Never sent to the browser.
  std::string session;
  /// The session's CSRF token. A socket that starts something compares
  /// what the page sent over it with this (`TokensEqual`), so a page of
  /// another site that somehow opened the socket still cannot act.
  std::string csrf;
};

/// The caller of a WebSocket upgrade, for `onaccept`: everything
/// `UpgradeAllowed` checks (an armed gate with accounts, a same-origin
/// request, a live session), and who it is. nullopt when it may not
/// proceed, and always when the gate is not armed: a route that acts
/// for somebody has nobody to act for.
/// @param state The gate's state.
/// @param req The upgrade request.
/// @returns The caller, or nullopt.
auto UpgradeCallerOf(const std::shared_ptr<GateState> &state,
                     const crow::request &req)
    -> std::optional<UpgradeCaller>;

/// Whom a session opens now: nullopt once it ended, was logged out or
/// its account was removed. A long-lived socket asks this before it
/// acts, as every request does through the gate.
/// @param state The gate's state.
/// @param session The session cookie's value.
/// @returns The principal, or nullopt.
auto SessionPrincipal(const std::shared_ptr<GateState> &state,
                      std::string_view session) -> std::optional<Principal>;

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_GATE_H_
