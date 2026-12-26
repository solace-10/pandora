#include "ui/ui_bridge.hpp"

#include <unordered_map>

#if defined(TARGET_PLATFORM_WEB)
#include <emscripten/bind.h>
#include <emscripten/val.h>
#endif

#include "core/log.hpp"

#if defined(TARGET_PLATFORM_NATIVE)
#include "ui/cef/web_ui.hpp"
#endif

namespace WingsOfSteel
{

namespace
{

    std::unordered_map<std::string, UIBridge::Handler>& GetHandlers()
    {
        static std::unordered_map<std::string, UIBridge::Handler> sHandlers;
        return sHandlers;
    }

} // namespace

void UIBridge::Emit(const std::string& name, const nlohmann::json& payload)
{
#if defined(TARGET_PLATFORM_WEB)
    emscripten::val bridge = emscripten::val::global("__pandora");
    if (bridge.isUndefined() || bridge.isNull())
    {
        return;
    }

    bridge.call<void>("dispatch", name, payload.dump());
#else
    if (WebUI* pWebUI = GetWebUI())
    {
        pWebUI->Emit(name, payload.dump());
    }
#endif
}

void UIBridge::SetNativeOffset(const glm::ivec2& offset)
{
#if defined(TARGET_PLATFORM_NATIVE)
    if (WebUI* pWebUI = GetWebUI())
    {
        pWebUI->SetOffset(offset);
    }
#endif
}

void UIBridge::On(const std::string& name, Handler handler)
{
    GetHandlers()[name] = std::move(handler);
}

void UIBridge::Invoke(const std::string& name, const std::string& payloadJson)
{
    auto it = GetHandlers().find(name);
    if (it == GetHandlers().end())
    {
        Log::Warning() << "UIBridge: no handler for '" << name << "'.";
        return;
    }

    // Non-throwing parse: web builds run with exception catching disabled.
    nlohmann::json payload = nlohmann::json::parse(payloadJson, nullptr, false);
    if (payload.is_discarded())
    {
        Log::Warning() << "UIBridge: malformed payload for '" << name << "'.";
        return;
    }

    it->second(payload);
}

#if defined(TARGET_PLATFORM_WEB)
// In the same translation unit as Emit/On, so linking anything that uses the bridge also keeps
// this static initialiser.
EMSCRIPTEN_BINDINGS(pandora_ui_bridge)
{
    emscripten::function("pandoraInvoke", &UIBridge::Invoke);
}
#endif

} // namespace WingsOfSteel
