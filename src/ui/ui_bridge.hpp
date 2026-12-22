#pragma once

#include <functional>
#include <string>

#include <nlohmann/json.hpp>

namespace WingsOfSteel
{

// Named JSON messages between the game and its web UI, with the same API on every platform so
// game code needs no platform #ifs around UI calls. The JS side is pandora-bridge.ts, next to this.
//
// - Web: Emit() calls window.__pandora.dispatch(name, json); the page calls back through the
//   embind function Module.pandoraInvoke(name, json).
// - Native with PANDORA_WEB_UI: the CEF host (ui/cef/web_ui.hpp) runs the same script calls in its
//   page, and the page calls back through CefMessageRouter. Without it, Emit() is a no-op.
class UIBridge
{
public:
    using Handler = std::function<void(const nlohmann::json&)>;

    // Sends an event to the UI. Dropped if no UI is listening.
    static void Emit(const std::string& name, const nlohmann::json& payload = {});

    // Registers the handler for a call from the UI, replacing any previous one for that name.
    static void On(const std::string& name, Handler handler);

    // Entry point for backends: runs the handler registered for `name` with the parsed payload.
    // Unknown names and malformed JSON are logged and ignored.
    static void Invoke(const std::string& name, const std::string& payloadJson);
};

} // namespace WingsOfSteel
