/// @file gallery.h
/// @brief What the widget gallery shows: every typed field in every
/// state. The page is `templates/partials/widget_gallery.html.inja`,
/// rendered by a product into its console layout in a development
/// build and routed nowhere in a release.
// Copyright (c) 2026 Einheit Networks

#ifndef INCLUDE_EINHEIT_UI_WIDGETS_GALLERY_H_
#define INCLUDE_EINHEIT_UI_WIDGETS_GALLERY_H_

#include <nlohmann/json.hpp>

namespace einheit::ui::widgets {

/// The gallery's data: `{"widgets": [{type, title, unit, list, min,
/// max, words, multiline, secret, states: [{name, value, disabled,
/// readonly, focus, judge}]}]}`. Every type of `KnownTypes()` is in
/// it, with a value its validator takes and one it refuses.
/// @returns The data for the template.
auto GalleryData() -> nlohmann::json;

}  // namespace einheit::ui::widgets

#endif  // INCLUDE_EINHEIT_UI_WIDGETS_GALLERY_H_
