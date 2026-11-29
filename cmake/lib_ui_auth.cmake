# libui_auth — UI accounts, password hashing, sessions, login limiting.
# Crow-free on purpose: a product's CLI links this to create the
# accounts its web UI checks, and must not drag in an HTTP server to do
# it. The HTTP gate that uses it (src/auth/gate.cc) is in ui_core.
#
# libsodium supplies argon2id (crypto_pwhash), the random source and
# constant-time comparison. It is already a hard dependency of every
# build that links the CLI (CurveZMQ), so this adds no new package.

if(NOT TARGET PkgConfig::einheit_ui_sodium)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(einheit_ui_sodium REQUIRED IMPORTED_TARGET GLOBAL
    libsodium)
endif()

add_library(einheit_ui_auth STATIC
  src/auth/authenticator.cc
  src/auth/form.cc
  src/auth/password.cc
  src/auth/rate_limit.cc
  src/auth/session.cc
  src/auth/user_store.cc
)

target_include_directories(einheit_ui_auth
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

target_link_libraries(einheit_ui_auth
  PUBLIC
    PkgConfig::einheit_ui_sodium
)
