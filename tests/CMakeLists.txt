include(GoogleTest)

function(einheit_ui_add_test name)
  add_executable(${name} ${name}.cc)
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR})
  target_link_libraries(${name}
    PRIVATE
      einheit_ui
      GTest::gtest
      GTest::gtest_main
  )
  gtest_discover_tests(${name}
    DISCOVERY_TIMEOUT 10
    PROPERTIES TIMEOUT 30
  )
endfunction()

einheit_ui_add_test(test_escape)
einheit_ui_add_test(test_theme)
einheit_ui_add_test(test_template_engine)
einheit_ui_add_test(test_route)
einheit_ui_add_test(test_stream)
einheit_ui_add_test(test_boundary)
einheit_ui_add_test(test_signals)
einheit_ui_add_test(test_listen_policy)
einheit_ui_add_test(test_auth_store)
einheit_ui_add_test(test_auth_session)
einheit_ui_add_test(test_auth_form)

# The gate against a live server: renders the framework's auth pages
# from disk and drives them with cpp-httplib and a raw socket.
add_executable(test_auth_gate test_auth_gate.cc)
target_include_directories(test_auth_gate PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_auth_gate
  PRIVATE
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
)
target_link_libraries(test_auth_gate
  PRIVATE
    einheit_ui
    httplib::httplib
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_auth_gate
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE
)

# Live-server resilience/fault-injection test. Brings up a real Crow
# app on a loopback port and hits it with cpp-httplib, so it links the
# HTTP client too.
add_executable(test_server_resilience test_server_resilience.cc)
target_include_directories(test_server_resilience
  PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(test_server_resilience
  PRIVATE
    einheit_ui
    httplib::httplib
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_server_resilience
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 60
)

# test_partials renders framework templates from disk; needs the
# templates dir baked in.
add_executable(test_partials test_partials.cc)
target_include_directories(test_partials PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_partials
  PRIVATE
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
    EINHEIT_UI_FRAMEWORK_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets"
)
target_link_libraries(test_partials
  PRIVATE
    einheit_ui
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_partials
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 30
)

# hd-relay adapter contract test links against the hd-relay
# adapter library; renders its templates against fake JSON shaped
# like hd's actual responses.
add_executable(test_hd_relay_adapter test_hd_relay_adapter.cc)
target_include_directories(test_hd_relay_adapter
  PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_hd_relay_adapter
  PRIVATE
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
)
target_link_libraries(test_hd_relay_adapter
  PRIVATE
    einheit_ui
    einheit_ui_adapter_hd_relay
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_hd_relay_adapter
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 30
)

# Adapter contract test links the shipped example adapter to assert
# the templates render and the route registrations behave.
add_executable(test_example_adapter test_example_adapter.cc)
target_include_directories(test_example_adapter
  PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_example_adapter
  PRIVATE
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
)
target_link_libraries(test_example_adapter
  PRIVATE
    einheit_ui
    einheit_ui_adapter_example
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_example_adapter
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 30
)

# takt adapter contract test.
add_executable(test_takt_adapter test_takt_adapter.cc)
target_include_directories(test_takt_adapter
  PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_takt_adapter
  PRIVATE
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
)
target_link_libraries(test_takt_adapter
  PRIVATE
    einheit_ui
    einheit_ui_adapter_takt
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_takt_adapter
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 30
)

# Shell adapter mount-time validation. The PTY/WS bridge isn't
# exercised here — that requires real launcher/cli binaries.
add_executable(test_shell_adapter test_shell_adapter.cc)
target_include_directories(test_shell_adapter
  PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_shell_adapter
  PRIVATE
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
)
target_link_libraries(test_shell_adapter
  PRIVATE
    einheit_ui
    einheit_ui_adapter_shell
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_shell_adapter
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 30
)

# einheit-shell-launcher argv-shape test. Links the launcher's
# sandbox object directly so we can call BuildCliArgv without
# building or executing the launcher binary itself.
if(TARGET einheit-shell-launcher)
  add_executable(test_shell_launcher_argv
    ${PROJECT_SOURCE_DIR}/binaries/einheit-shell-launcher/tests/test_argv.cc
    ${PROJECT_SOURCE_DIR}/binaries/einheit-shell-launcher/src/sandbox.cc
  )
  target_include_directories(test_shell_launcher_argv
    PRIVATE ${PROJECT_SOURCE_DIR})
  target_link_libraries(test_shell_launcher_argv
    PRIVATE GTest::gtest GTest::gtest_main)
  gtest_discover_tests(test_shell_launcher_argv
    DISCOVERY_TIMEOUT 10
    PROPERTIES TIMEOUT 30
  )
endif()

# Command-engine seam tests. Only built when the sibling cli engine is
# linked (EINHEIT_UI_WITH_ENGINE). test_command_driver proves the
# mutation->engine path plus audit/auth parity vs the CLI, and links the
# Crow-free `einheit_ui_command` seam directly (no einheit_ui). The confd
# adapter test proves its templates surface the commit-confirmed lifecycle.
if(TARGET einheit_ui_command)
  add_executable(test_command_driver test_command_driver.cc)
  target_include_directories(test_command_driver
    PRIVATE ${PROJECT_SOURCE_DIR})
  target_link_libraries(test_command_driver
    PRIVATE
      einheit_ui_command
      GTest::gtest
      GTest::gtest_main
  )
  gtest_discover_tests(test_command_driver
    DISCOVERY_TIMEOUT 10
    PROPERTIES TIMEOUT 30
  )

  add_executable(test_confd_adapter test_confd_adapter.cc)
  target_include_directories(test_confd_adapter
    PRIVATE ${PROJECT_SOURCE_DIR})
  target_compile_definitions(test_confd_adapter
    PRIVATE
      EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
  )
  target_link_libraries(test_confd_adapter
    PRIVATE
      einheit_ui
      einheit_ui_adapter_confd
      GTest::gtest
      GTest::gtest_main
  )
  gtest_discover_tests(test_confd_adapter
    DISCOVERY_TIMEOUT 10
    PROPERTIES TIMEOUT 30
  )
endif()

# The CodeMirror bundle's build script: its commands, its digest line,
# and what `--check` says about a bundle that is not what was built.
# No network and no npm: the build itself is handed in.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  add_test(NAME BuildCm6
    COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/test_build_cm6.py)
  # The terminal's xterm.js: which tarball, which files, what --check
  # compares. No network: the fetch is handed in.
  add_test(NAME BuildXterm
    COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/test_build_xterm.py)
endif()

add_executable(test_redirect test_redirect.cc)
target_include_directories(test_redirect PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(test_redirect
  PRIVATE
    einheit_ui
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_redirect
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 60
)

# The number formatter and reader against the vectors numbers.js is
# tested with, and the format a request is rendered in.
add_executable(test_numbers test_numbers.cc)
target_include_directories(test_numbers PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_numbers
  PRIVATE
    EINHEIT_UI_NUMBER_VECTORS="${PROJECT_SOURCE_DIR}/tests/number_vectors.json"
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
    EINHEIT_UI_FRAMEWORK_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets"
)
target_link_libraries(test_numbers
  PRIVATE
    einheit_ui
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_numbers
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 30
)

# The browser's side of the same vectors: numbers.js and widgets.js
# under node, where there is one. Without node it is skipped and says
# so; the product's browser check runs widgets.js in a real browser.
find_program(EINHEIT_UI_NODE NAMES node nodejs)
if(EINHEIT_UI_NODE)
  add_test(NAME JsVectors
    COMMAND ${EINHEIT_UI_NODE}
      ${PROJECT_SOURCE_DIR}/tests/js/test_vectors.js
      ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/assets)
  set_tests_properties(JsVectors PROPERTIES TIMEOUT 30)
else()
  message(STATUS "node not found: the JsVectors test is not run")
endif()

# The typed fields' validators against the vectors the browser's are
# tested with.
add_executable(test_widgets test_widgets.cc)
target_include_directories(test_widgets PRIVATE ${PROJECT_SOURCE_DIR})
target_compile_definitions(test_widgets
  PRIVATE
    EINHEIT_UI_FRAMEWORK_TEMPLATES_DIR="${PROJECT_SOURCE_DIR}/templates"
    EINHEIT_UI_FRAMEWORK_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets"
    EINHEIT_UI_WIDGET_VECTORS="${PROJECT_SOURCE_DIR}/tests/widget_vectors.json"
)
target_link_libraries(test_widgets
  PRIVATE
    einheit_ui
    GTest::gtest
    GTest::gtest_main
)
gtest_discover_tests(test_widgets
  DISCOVERY_TIMEOUT 10
  PROPERTIES TIMEOUT 30
)
