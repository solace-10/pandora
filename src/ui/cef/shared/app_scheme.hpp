#pragma once

// Shared by the game (the CEF browser process) and pandora_cef_helper (every other CEF process):
// custom schemes have to be registered identically in all of them.

#include <include/cef_scheme.h>

namespace WingsOfSteel::WebUIShared
{

// The web UI is served from app://ui/, out of the `ui` directory next to the executable. A standard
// scheme needs a host, and "ui" is the only one.
constexpr const char* kAppScheme = "app";
constexpr const char* kAppOrigin = "app://ui/";

inline void RegisterAppScheme(CefRawPtr<CefSchemeRegistrar> pRegistrar)
{
    // Standard and secure, so that the page behaves as on https: relative URLs, localStorage,
    // fetch() and module scripts all work.
    pRegistrar->AddCustomScheme(kAppScheme, CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE | CEF_SCHEME_OPTION_CORS_ENABLED | CEF_SCHEME_OPTION_FETCH_ENABLED);
}

} // namespace WingsOfSteel::WebUIShared
