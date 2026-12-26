#pragma once

#include <functional>
#include <string>

#include <glm/vec2.hpp>
#include <nlohmann/json.hpp>

namespace WingsOfSteel
{

// Named JSON messages between the game and its web UI, with the same API on every platform so
// game code needs no platform #ifs around UI calls. The JS side is pandora-bridge.ts, next to this.
//
// - Web: Emit() calls window.__pandora.dispatch(name, json); the page calls back through the
//   embind function Module.pandoraInvoke(name, json).
// - Native: the CEF host (ui/cef/web_ui.hpp) runs the same script calls in its page, and the page
//   calls back through CefMessageRouter.
class UIBridge
{
public:
    using Handler = std::function<void(const nlohmann::json&)>;

    // Sends an event to the UI. Dropped if no UI is listening.
    static void Emit(const std::string& name, const nlohmann::json& payload = {});

    // Native only: draws the whole page this many window pixels away from its place, from this frame on. The page
    // paints a varying number of frames late, so what follows something in the game should stay still in the page
    // and be moved with this instead. Does nothing on web, where the page and the game are shown together.
    // ponytail: moves everything, and the mouse isn't adjusted. Once the page also has parts that stay put or
    // take clicks while this is used, limit it to a region of the page.
    static void SetNativeOffset(const glm::ivec2& offset);

    // Registers the handler for a call from the UI, replacing any previous one for that name.
    static void On(const std::string& name, Handler handler);

    // Entry point for backends: runs the handler registered for `name` with the parsed payload.
    // Unknown names and malformed JSON are logged and ignored.
    static void Invoke(const std::string& name, const std::string& payloadJson);
};

} // namespace WingsOfSteel
