/// @file template_engine.cc
// Copyright (c) 2026 Einheit Networks

#include "einheit/ui/render/template_engine.h"

#include <filesystem>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>

#include <inja/inja.hpp>
#include <spdlog/spdlog.h>

#include "einheit/ui/numbers.h"

namespace einheit::ui::render {

struct TemplateEngine::Impl {
  TemplateEngineConfig cfg;
  inja::Environment env;
};

namespace {

auto MakeError(TemplateError code, std::string msg)
    -> Error<TemplateError> {
  return Error<TemplateError>{code, std::move(msg)};
}

// A template's number as decimal text: a JSON integer or double, or a
// string that already is one.
auto NumberText(const nlohmann::json &v) -> std::string {
  if (v.is_number_unsigned()) return numbers::Text(v.get<std::uint64_t>());
  if (v.is_number_integer()) return numbers::Text(v.get<std::int64_t>());
  if (v.is_number_float()) return numbers::Text(v.get<double>());
  if (v.is_string()) return v.get<std::string>();
  return "";
}

auto KindArg(const inja::Arguments &args) -> numbers::Kind {
  return args.size() > 1 && args[1]->is_string()
             ? numbers::KindOf(args[1]->get<std::string>())
             : numbers::Kind::kCount;
}

// The number callbacks every template has, all in the format of the
// request being rendered (numbers::Current):
//   num(v[, kind])       the number as its reader chose
//   numexact(v[, kind])  the whole value
//   numtext(v)           decimal text, for data-n
// kind is count (the default), rate, bytes or bits. A page writes a
// number as
//   <span class="c-num" data-n="{{ numtext(v) }}" data-nk="rate">
//     {{ num(v, "rate") }}</span>
// so that the browser can write it again (numbers.js).
void AddNumberCallbacks(inja::Environment *env) {
  for (const int arity : {1, 2}) {
    env->add_callback("num", arity, [](inja::Arguments &args) {
      return numbers::Format(NumberText(*args[0]), KindArg(args),
                             numbers::Current());
    });
    env->add_callback("numexact", arity, [](inja::Arguments &args) {
      return numbers::Exact(NumberText(*args[0]), KindArg(args),
                            numbers::Current());
    });
  }
  env->add_callback("numtext", 1, [](inja::Arguments &args) {
    return NumberText(*args[0]);
  });
}

}  // namespace

TemplateEngine::TemplateEngine(TemplateEngineConfig cfg)
    : impl_(std::make_unique<Impl>(Impl{std::move(cfg), {}})) {
  // inja's default `{% include %}` resolves relative to the parent
  // template's directory. That breaks cross-root composition (e.g.
  // an adapter template including a framework partial), so we
  // override the loader to walk our multi-root search path
  // instead.
  impl_->env.set_search_included_templates_in_files(true);
  impl_->env.set_html_autoescape(impl_->cfg.auto_escape);

  impl_->env.set_include_callback(
      [this](const std::filesystem::path & /*base*/,
             const std::string &target) -> inja::Template {
        auto resolved = Resolve(target);
        if (!resolved) {
          throw inja::FileError(resolved.error().message);
        }
        return impl_->env.parse_template(*resolved);
      });
  AddNumberCallbacks(&impl_->env);
}

TemplateEngine::~TemplateEngine() = default;

TemplateEngine::TemplateEngine(TemplateEngine &&) noexcept = default;
auto TemplateEngine::operator=(TemplateEngine &&) noexcept
    -> TemplateEngine & = default;

auto TemplateEngine::Resolve(std::string_view name) const
    -> std::expected<std::string, Error<TemplateError>> {
  const std::string n{name};
  // Candidate filenames to try, in order. The default-suffix path
  // (e.g. "partials/card" -> "partials/card.html.inja") wins on
  // first hit; the bare ".inja" alternate handles non-HTML
  // templates like "theme.css.inja"; the literal name handles
  // callers that already pass a full filename.
  std::vector<std::string> candidates;
  if (!n.ends_with(".inja")) {
    candidates.push_back(n + impl_->cfg.default_suffix);
    candidates.push_back(n + ".inja");
  }
  candidates.push_back(n);
  for (const auto &root : impl_->cfg.search_paths) {
    for (const auto &cand : candidates) {
      auto path = std::filesystem::path(root) / cand;
      std::error_code ec;
      if (std::filesystem::exists(path, ec) && !ec) {
        return path.string();
      }
    }
  }
  return std::unexpected(MakeError(
      TemplateError::NotFound,
      std::format("template '{}' not found in any search path", n)));
}

auto TemplateEngine::Render(std::string_view name,
                            const nlohmann::json &ctx) const
    -> std::expected<std::string, Error<TemplateError>> {
  auto path = Resolve(name);
  if (!path) return std::unexpected(path.error());
  try {
    if (impl_->cfg.hot_reload) {
      // parse_template re-reads from disk every call; cheap enough
      // for dev mode and avoids stale-template debugging.
      auto tpl = impl_->env.parse_template(*path);
      return impl_->env.render(tpl, ctx);
    }
    return impl_->env.render_file(*path, ctx);
  } catch (const inja::ParserError &e) {
    return std::unexpected(MakeError(
        TemplateError::ParseFailed,
        std::format("parse '{}': {}", *path, e.what())));
  } catch (const inja::RenderError &e) {
    return std::unexpected(MakeError(
        TemplateError::RenderFailed,
        std::format("render '{}': {}", *path, e.what())));
  } catch (const inja::FileError &e) {
    return std::unexpected(MakeError(
        TemplateError::IoFailed,
        std::format("read '{}': {}", *path, e.what())));
  } catch (const std::exception &e) {
    return std::unexpected(MakeError(
        TemplateError::RenderFailed,
        std::format("render '{}': {}", *path, e.what())));
  }
}

auto TemplateEngine::RenderString(std::string_view source,
                                  const nlohmann::json &ctx) const
    -> std::expected<std::string, Error<TemplateError>> {
  try {
    return impl_->env.render(std::string{source}, ctx);
  } catch (const inja::ParserError &e) {
    return std::unexpected(MakeError(
        TemplateError::ParseFailed,
        std::format("parse inline: {}", e.what())));
  } catch (const inja::RenderError &e) {
    return std::unexpected(MakeError(
        TemplateError::RenderFailed,
        std::format("render inline: {}", e.what())));
  } catch (const std::exception &e) {
    return std::unexpected(MakeError(
        TemplateError::RenderFailed,
        std::format("render inline: {}", e.what())));
  }
}

}  // namespace einheit::ui::render
