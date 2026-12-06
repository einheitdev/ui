/// @file routes.h
/// @brief Arm the authentication gate and mount `/login` and
/// `/logout` on an app.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_AUTH_ROUTES_H_
#define INCLUDE_EINHEIT_UI_AUTH_ROUTES_H_

#include <memory>

#include "einheit/ui/app.h"
#include "einheit/ui/auth/authenticator.h"
#include "einheit/ui/auth/gate.h"
#include "einheit/ui/render/template_engine.h"

namespace einheit::ui::auth {

/// Arm the gate on `app` and register the login routes:
///   GET  /login   the form (or a redirect, when already logged in)
///   POST /login   check `user` and `password`, open a session
///   POST /logout  end the session
/// Call once, before the server runs.
/// @param app The app.
/// @param auth Account file, sessions and limiter. Must outlive app.
/// @param templates Renders `auth/login` and `auth/setup`. May be
///   null for plain-text pages. Must outlive app.
/// @param cfg Presentation.
/// @returns The armed state, also reachable through GateOf(app).
auto InstallAuth(App &app, Authenticator &auth,
                 const render::TemplateEngine *templates, GateConfig cfg)
    -> std::shared_ptr<GateState>;

/// The gate's state on `app`; null when not armed.
/// @param app The app.
/// Register the rule that answers every path no other rule has, so
/// that such a request passes the gate like any other: 404 for a
/// caller with a session, the login redirect for one without. Call it
/// LAST, after every route is mounted: among several matching rules
/// Crow takes the one registered first, so this one never shadows a
/// real route. `/` is not matched and needs a route of its own.
/// @param app The Crow app.
/// @param templates Renders the 404 page; null for plain text.
auto InstallNotFound(App &app, const render::TemplateEngine *templates)
    -> void;

auto GateOf(App &app) -> std::shared_ptr<GateState>;

}  // namespace einheit::ui::auth

#endif  // INCLUDE_EINHEIT_UI_AUTH_ROUTES_H_
