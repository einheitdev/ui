/// @file app.h
/// @brief The Crow application type every einheit UI is built on.
///
/// `crow::SimpleApp` has no middleware. This one has the
/// authentication gate (`auth/gate.h`), so every route on it, the
/// framework's and every adapter's, passes the gate. Use this type
/// wherever Crow's app type is named.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_APP_H_
#define INCLUDE_EINHEIT_UI_APP_H_

#include <crow.h>

#include "einheit/ui/auth/gate.h"

namespace einheit::ui {

/// Crow app with the authentication gate installed.
using App = crow::App<auth::AuthGate>;

}  // namespace einheit::ui

#endif  // INCLUDE_EINHEIT_UI_APP_H_
