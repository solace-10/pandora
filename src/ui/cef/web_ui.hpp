#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>
#include <webgpu/webgpu_cpp.h>

#include <include/cef_base.h>
#include <include/internal/cef_types_wrappers.h>

class CefBrowser;

namespace WingsOfSteel
{

class WebUIClient;

// The native web UI: CEF renders the game's web UI off-screen, and it is drawn over
// the game in UIRenderPass, under the debug draw and ImGui.
//
// - The UI is the game's static web build in a `ui` directory next to the executable, served as
//   app://ui/. Set PANDORA_WEB_UI_URL to load something else instead, such as the Vite dev server
//   (`npm run dev`, then PANDORA_WEB_UI_URL=http://localhost:6173/). Navigating anywhere else is
//   blocked, as CEF runs unsandboxed.
// - Paint is software: CEF hands over a BGRA buffer and its dirty rects, which go straight into a
//   texture. A copy of its alpha decides who gets the mouse: the UI where it has drawn something,
//   the game elsewhere. Elements with `pointer-events: none` leave it to the game, as on web, once the
//   page has reported what is under the cursor (a frame or two after it moves).
// - The keyboard goes to the UI only while a text field has focus, which the page reports. In
//   cursor-locked mode everything goes to the game.
// - UIBridge::Emit() ends up in Emit() below; calls from the page come back through
//   CefMessageRouter. The page side is in pandora_cef_helper (helper/helper_main.cpp).
// - Debug builds expose devtools on port 9222: open chrome://inspect in Chrome.
class WebUI
{
public:
    WebUI();
    ~WebUI();

    // CEF's message loop work and resizing. Once per frame.
    void Update();
    void Render(wgpu::RenderPassEncoder& renderPass);

    void Emit(const std::string& name, const std::string& payloadJson);
    void SetOffset(const glm::ivec2& offset) { m_Offset = offset; } // See UIBridge::SetNativeOffset().

    // Each returns true if the event is the UI's, and the game should not see it.
    bool HandleMouseButton(int button, int action, int mods);
    bool HandleMousePosition(const glm::vec2& position);
    bool HandleMouseWheel(double xOffset, double yOffset);
    void HandleCursorLeave();
    bool HandleKey(int key, int scancode, int action, int mods);
    void HandleChar(unsigned int codepoint);

private:
    friend class WebUIClient;

    // Called by WebUIClient, which also reads the size and scale below.
    void OnPaint(const void* pBuffer, int width, int height, const std::vector<CefRect>& dirtyRects);
    void OnPageLoadStarted();
    void OnPageReady();
    bool IsAllowedUrl(const std::string& url) const;

    bool IsUnderCursor() const;
    bool IsActive() const;
    void SendMouseMove(bool leave);
    int GetEventFlags() const;
    void ExecuteJavaScript(const std::string& code);
    void CreatePipeline();

    bool m_CefInitialized{ false };
    bool m_Closed{ false };
    CefRefPtr<WebUIClient> m_pClient;
    CefRefPtr<CefBrowser> m_pBrowser;
    std::string m_StartUrl;
    std::string m_DevUrl;
    std::filesystem::path m_RootCachePath;
    std::chrono::steady_clock::time_point m_StartTime;

    // In window pixels; CEF works in DIPs, which are these divided by m_Scale.
    uint32_t m_Width{ 0 };
    uint32_t m_Height{ 0 };
    float m_Scale{ 1.0f };

    // UIBridge::Emit() calls until the page's pandora-bridge.ts is listening: only the latest of each.
    bool m_PageReady{ false };
    std::vector<std::pair<std::string, std::string>> m_PendingEmits;

    // Input state.
    std::optional<glm::vec2> m_CursorPosition;
    uint32_t m_UIButtons{ 0 }; // Buttons pressed over the UI, which get their release too.
    uint32_t m_GameButtons{ 0 }; // Buttons pressed over the game, which keep the mouse until released.
    int m_Mods{ 0 };
    bool m_TextFieldFocused{ false };
    bool m_PointerOverElement{ true }; // Until the page reports otherwise.
    int m_LastClickButton{ -1 };
    int m_ClickCount{ 0 };
    std::chrono::steady_clock::time_point m_LastClickTime;
    glm::vec2 m_LastClickPosition{ 0.0f };

    // The latest paint: its alpha for the mouse, and the texture that is drawn.
    uint32_t m_PaintWidth{ 0 };
    uint32_t m_PaintHeight{ 0 };
    std::vector<uint8_t> m_Alpha;
    wgpu::Texture m_Texture;
    glm::ivec2 m_Offset{ 0 };
    wgpu::Buffer m_OffsetBuffer;
    wgpu::BindGroup m_BindGroup;
    wgpu::RenderPipeline m_Pipeline;
};

// Null unless the web UI is running.
WebUI* GetWebUI();

} // namespace WingsOfSteel
