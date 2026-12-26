#include "ui/cef/web_ui.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <thread>

#if defined(TARGET_PLATFORM_WINDOWS)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>

#include <include/cef_app.h>
#include <include/cef_browser.h>
#include <include/cef_client.h>
#include <include/cef_parser.h>
#include <include/cef_scheme.h>
#include <include/cef_version.h>
#include <include/wrapper/cef_message_router.h>
#include <include/wrapper/cef_stream_resource_handler.h>

#include "core/log.hpp"
#include "input/input_system.hpp"
#include "pandora.hpp"
#include "render/rendersystem.hpp"
#include "render/window.hpp"
#include "ui/cef/shared/app_scheme.hpp"
#include "ui/ui_bridge.hpp"

namespace WingsOfSteel
{

namespace
{

    // Messages from the page that the host handles itself, rather than the game's UIBridge::On().
    // __pandoraReady comes from pandora-bridge.ts, the others from the helper's injected script.
    constexpr const char* kReadyMessage = "__pandoraReady";
    constexpr const char* kTextFocusMessage = "__pandoraTextFocus";
    constexpr const char* kPointerOverMessage = "__pandoraPointerOver";

    constexpr int kWheelPixelsPerLine = 40;
    constexpr auto kDoubleClickTime = std::chrono::milliseconds(500);
    constexpr float kDoubleClickDistance = 4.0f;

    std::filesystem::path GetExecutableDirectory()
    {
#if defined(TARGET_PLATFORM_WINDOWS)
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        return std::filesystem::path(path).parent_path();
#else
        std::error_code error;
        return std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
#endif
    }

    // GLFW key → the Windows virtual-key code CEF expects on every platform. Letters, digits and
    // space are the same in both.
    int ToWindowsKeyCode(int key)
    {
        if ((key >= GLFW_KEY_A && key <= GLFW_KEY_Z) || (key >= GLFW_KEY_0 && key <= GLFW_KEY_9) || key == GLFW_KEY_SPACE)
        {
            return key;
        }
        if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F24)
        {
            return 0x70 + (key - GLFW_KEY_F1);
        }
        if (key >= GLFW_KEY_KP_0 && key <= GLFW_KEY_KP_9)
        {
            return 0x60 + (key - GLFW_KEY_KP_0);
        }

        switch (key)
        {
        case GLFW_KEY_ESCAPE:
            return 0x1B;
        case GLFW_KEY_ENTER:
            return 0x0D;
        case GLFW_KEY_KP_ENTER:
            return 0x0D;
        case GLFW_KEY_TAB:
            return 0x09;
        case GLFW_KEY_BACKSPACE:
            return 0x08;
        case GLFW_KEY_INSERT:
            return 0x2D;
        case GLFW_KEY_DELETE:
            return 0x2E;
        case GLFW_KEY_RIGHT:
            return 0x27;
        case GLFW_KEY_LEFT:
            return 0x25;
        case GLFW_KEY_DOWN:
            return 0x28;
        case GLFW_KEY_UP:
            return 0x26;
        case GLFW_KEY_PAGE_UP:
            return 0x21;
        case GLFW_KEY_PAGE_DOWN:
            return 0x22;
        case GLFW_KEY_HOME:
            return 0x24;
        case GLFW_KEY_END:
            return 0x23;
        case GLFW_KEY_CAPS_LOCK:
            return 0x14;
        case GLFW_KEY_LEFT_SHIFT:
        case GLFW_KEY_RIGHT_SHIFT:
            return 0x10;
        case GLFW_KEY_LEFT_CONTROL:
        case GLFW_KEY_RIGHT_CONTROL:
            return 0x11;
        case GLFW_KEY_LEFT_ALT:
        case GLFW_KEY_RIGHT_ALT:
            return 0x12;
        case GLFW_KEY_KP_DECIMAL:
            return 0x6E;
        case GLFW_KEY_KP_DIVIDE:
            return 0x6F;
        case GLFW_KEY_KP_MULTIPLY:
            return 0x6A;
        case GLFW_KEY_KP_SUBTRACT:
            return 0x6D;
        case GLFW_KEY_KP_ADD:
            return 0x6B;
        case GLFW_KEY_APOSTROPHE:
            return 0xDE;
        case GLFW_KEY_COMMA:
            return 0xBC;
        case GLFW_KEY_MINUS:
            return 0xBD;
        case GLFW_KEY_PERIOD:
            return 0xBE;
        case GLFW_KEY_SLASH:
            return 0xBF;
        case GLFW_KEY_SEMICOLON:
            return 0xBA;
        case GLFW_KEY_EQUAL:
            return 0xBB;
        case GLFW_KEY_LEFT_BRACKET:
            return 0xDB;
        case GLFW_KEY_BACKSLASH:
            return 0xDC;
        case GLFW_KEY_RIGHT_BRACKET:
            return 0xDD;
        case GLFW_KEY_GRAVE_ACCENT:
            return 0xC0;
        default:
            return 0;
        }
    }

    int ToEventFlags(int mods)
    {
        int flags = 0;
        flags |= (mods & GLFW_MOD_SHIFT) ? EVENTFLAG_SHIFT_DOWN : 0;
        flags |= (mods & GLFW_MOD_CONTROL) ? EVENTFLAG_CONTROL_DOWN : 0;
        flags |= (mods & GLFW_MOD_ALT) ? EVENTFLAG_ALT_DOWN : 0;
        flags |= (mods & GLFW_MOD_SUPER) ? EVENTFLAG_COMMAND_DOWN : 0;
        flags |= (mods & GLFW_MOD_CAPS_LOCK) ? EVENTFLAG_CAPS_LOCK_ON : 0;
        flags |= (mods & GLFW_MOD_NUM_LOCK) ? EVENTFLAG_NUM_LOCK_ON : 0;
        return flags;
    }

    // GLFW's left, right and middle buttons, which are the ones CEF knows.
    std::optional<cef_mouse_button_type_t> ToMouseButton(int button)
    {
        switch (button)
        {
        case GLFW_MOUSE_BUTTON_LEFT:
            return MBT_LEFT;
        case GLFW_MOUSE_BUTTON_RIGHT:
            return MBT_RIGHT;
        case GLFW_MOUSE_BUTTON_MIDDLE:
            return MBT_MIDDLE;
        default:
            return std::nullopt;
        }
    }

    // A full-screen triangle that draws the UI texture 1:1 over the surface. Its BGRA texels are
    // premultiplied, and the surface is BGRA8Unorm, so they go out exactly as CEF painted them.
    constexpr const char* kShader = R"(
@group(0) @binding(0) var uiTexture: texture_2d<f32>;
@group(0) @binding(1) var<uniform> offset: vec2i;

@vertex
fn vertexMain(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(uv * 2.0 - 1.0, 0.0, 1.0);
}

@fragment
fn fragmentMain(@builtin(position) position: vec4f) -> @location(0) vec4f {
    let size = vec2i(textureDimensions(uiTexture));
    let texel = vec2i(position.xy) - offset;
    if (any(texel < vec2i(0)) || any(texel >= size)) {
        return vec4f(0.0);
    }
    return textureLoad(uiTexture, texel, 0);
}
)";

    // Serves app://ui/<path> from the `ui` directory next to the executable.
    class AppSchemeHandlerFactory : public CefSchemeHandlerFactory
    {
    public:
        explicit AppSchemeHandlerFactory(std::filesystem::path root)
            : m_Root(std::move(root))
        {
        }

        CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, const CefString&, CefRefPtr<CefRequest> pRequest) override
        {
            CefURLParts parts;
            if (!CefParseURL(pRequest->GetURL(), parts))
            {
                return nullptr;
            }

            std::string path = CefURIDecode(CefString(&parts.path), false, static_cast<cef_uri_unescape_rule_t>(UU_SPACES | UU_URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS)).ToString();
            if (path.empty() || path.back() == '/')
            {
                path += "index.html";
            }

            // CEF has already resolved any "..", but the file must stay inside the UI directory regardless.
            std::filesystem::path file = (m_Root / std::filesystem::path(path).relative_path()).lexically_normal();
            const std::filesystem::path relative = file.lexically_relative(m_Root);
            if (relative.empty() || *relative.begin() == "..")
            {
                return nullptr;
            }

            std::error_code error;
            if (!std::filesystem::is_regular_file(file, error))
            {
                // A client-side route, such as a SvelteKit page: the static build's SPA fallback.
                if (file.has_extension())
                {
                    return nullptr;
                }
                file = m_Root / "index.html";
            }

            CefRefPtr<CefStreamReader> pStream = CefStreamReader::CreateForFile(file.string());
            if (!pStream)
            {
                return nullptr;
            }

            const std::string extension = file.extension().string();
            std::string mimeType = CefGetMimeType(extension.empty() ? std::string() : extension.substr(1)).ToString();
            if (mimeType.empty())
            {
                mimeType = "application/octet-stream";
            }
            return new CefStreamResourceHandler(mimeType, pStream);
        }

    private:
        std::filesystem::path m_Root;

        IMPLEMENT_REFCOUNTING(AppSchemeHandlerFactory);
    };

    class WebUIApp : public CefApp
    {
    public:
        void OnBeforeCommandLineProcessing(const CefString& processType, CefRefPtr<CefCommandLine> pCommandLine) override
        {
            if (processType.empty())
            {
                // Software paint only: no GPU process.
                pCommandLine->AppendSwitch("disable-gpu");
                pCommandLine->AppendSwitch("disable-gpu-compositing");
#if defined(__linux__)
                // The game's window is X11 (Dawn's GLFW has no Wayland), so CEF uses the same display
                // rather than picking Wayland from the session type and failing without a Wayland socket.
                pCommandLine->AppendSwitchWithValue("ozone-platform", "x11");
                // The game stores no passwords, so CEF mustn't open the player's desktop wallet for a key.
                pCommandLine->AppendSwitchWithValue("password-store", "basic");
#endif
            }
        }

        void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> pRegistrar) override
        {
            WebUIShared::RegisterAppScheme(pRegistrar);
        }

    private:
        IMPLEMENT_REFCOUNTING(WebUIApp);
    };

} // namespace

class WebUIClient : public CefClient,
                    public CefRenderHandler,
                    public CefLifeSpanHandler,
                    public CefLoadHandler,
                    public CefRequestHandler,
                    public CefDisplayHandler,
                    public CefMessageRouterBrowserSide::Handler
{
public:
    explicit WebUIClient(WebUI* pWebUI)
        : m_pWebUI(pWebUI)
        , m_pRouter(CefMessageRouterBrowserSide::Create(CefMessageRouterConfig()))
    {
        m_pRouter->AddHandler(this, false);
    }

    ~WebUIClient() override
    {
        for (GLFWcursor* pCursor : m_Cursors)
        {
            if (pCursor)
            {
                glfwDestroyCursor(pCursor);
            }
        }
    }

    void Detach()
    {
        m_pRouter->RemoveHandler(this);
        m_pWebUI = nullptr;
    }

    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }

    bool OnProcessMessageReceived(CefRefPtr<CefBrowser> pBrowser, CefRefPtr<CefFrame> pFrame, CefProcessId sourceProcess, CefRefPtr<CefProcessMessage> pMessage) override
    {
        return m_pRouter->OnProcessMessageReceived(pBrowser, pFrame, sourceProcess, pMessage);
    }

    // CefRenderHandler
    void GetViewRect(CefRefPtr<CefBrowser>, CefRect& rect) override
    {
        const float scale = m_pWebUI ? m_pWebUI->m_Scale : 1.0f;
        const uint32_t width = m_pWebUI ? m_pWebUI->m_Width : 1;
        const uint32_t height = m_pWebUI ? m_pWebUI->m_Height : 1;
        rect = CefRect(0, 0, std::max(1, static_cast<int>(std::ceil(width / scale))), std::max(1, static_cast<int>(std::ceil(height / scale))));
    }

    bool GetScreenInfo(CefRefPtr<CefBrowser> pBrowser, CefScreenInfo& screenInfo) override
    {
        CefRect rect;
        GetViewRect(pBrowser, rect);
        screenInfo.device_scale_factor = m_pWebUI ? m_pWebUI->m_Scale : 1.0f;
        screenInfo.rect = rect;
        screenInfo.available_rect = rect;
        return true;
    }

    void OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList& dirtyRects, const void* pBuffer, int width, int height) override
    {
        // ponytail: popups (<select> dropdowns) are not drawn; add PET_POPUP when a UI needs one.
        if (m_pWebUI && type == PET_VIEW)
        {
            m_pWebUI->OnPaint(pBuffer, width, height, dirtyRects);
        }
    }

    // CefLifeSpanHandler
    bool OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int, const CefString& targetUrl, const CefString&, WindowOpenDisposition, bool, const CefPopupFeatures&, CefWindowInfo&, CefRefPtr<CefClient>&, CefBrowserSettings&, CefRefPtr<CefDictionaryValue>&, bool*) override
    {
        Log::Warning() << "Web UI: blocked a popup to " << targetUrl.ToString();
        return true;
    }

    void OnBeforeClose(CefRefPtr<CefBrowser> pBrowser) override
    {
        m_pRouter->OnBeforeClose(pBrowser);
        if (m_pWebUI)
        {
            m_pWebUI->m_Closed = true;
        }
    }

    // CefLoadHandler
    void OnLoadStart(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> pFrame, TransitionType) override
    {
        if (m_pWebUI && pFrame->IsMain())
        {
            m_pWebUI->OnPageLoadStarted();
        }
    }

    void OnLoadError(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, ErrorCode errorCode, const CefString& errorText, const CefString& failedUrl) override
    {
        Log::Warning() << "Web UI: failed to load " << failedUrl.ToString() << ": " << errorText.ToString() << " (" << errorCode << ")";
    }

    // CefRequestHandler
    bool OnBeforeBrowse(CefRefPtr<CefBrowser> pBrowser, CefRefPtr<CefFrame> pFrame, CefRefPtr<CefRequest> pRequest, bool, bool) override
    {
        m_pRouter->OnBeforeBrowse(pBrowser, pFrame);
        const std::string url = pRequest->GetURL().ToString();
        if (m_pWebUI && m_pWebUI->IsAllowedUrl(url))
        {
            return false;
        }

        Log::Warning() << "Web UI: blocked navigation to " << url;
        return true;
    }

    void OnRenderProcessTerminated(CefRefPtr<CefBrowser> pBrowser, TerminationStatus status, int errorCode, const CefString& errorString) override
    {
        Log::Error() << "Web UI: the renderer process ended (" << status << ", " << errorCode << "): " << errorString.ToString();
        m_pRouter->OnRenderProcessTerminated(pBrowser);
    }

    // CefDisplayHandler
    bool OnConsoleMessage(CefRefPtr<CefBrowser>, cef_log_severity_t level, const CefString& message, const CefString& source, int line) override
    {
        const std::string text = "Web UI console: " + message.ToString() + " (" + source.ToString() + ":" + std::to_string(line) + ")";
        if (level >= LOGSEVERITY_ERROR)
        {
            Log::Error() << text;
        }
        else if (level == LOGSEVERITY_WARNING)
        {
            Log::Warning() << text;
        }
        else
        {
            Log::Info() << text;
        }
        return true;
    }

    bool OnCursorChange(CefRefPtr<CefBrowser>, CefCursorHandle, cef_cursor_type_t type, const CefCursorInfo&) override
    {
        int shape = GLFW_ARROW_CURSOR;
        size_t index = 0;
        if (type == CT_HAND)
        {
            shape = GLFW_POINTING_HAND_CURSOR;
            index = 1;
        }
        else if (type == CT_IBEAM)
        {
            shape = GLFW_IBEAM_CURSOR;
            index = 2;
        }

        if (!m_Cursors[index])
        {
            m_Cursors[index] = glfwCreateStandardCursor(shape);
        }
        glfwSetCursor(GetWindow()->GetRawWindow(), m_Cursors[index]);
        return true;
    }

    // CefMessageRouterBrowserSide::Handler: window.cefQuery({ request: JSON.stringify([name, payloadJson]) }).
    bool OnQuery(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int64_t, const CefString& request, bool, CefRefPtr<Callback> pCallback) override
    {
        const nlohmann::json message = nlohmann::json::parse(request.ToString(), nullptr, false);
        if (!message.is_array() || message.size() != 2 || !message[0].is_string() || !message[1].is_string())
        {
            pCallback->Failure(0, "Expected [name, payloadJson].");
            return true;
        }

        const std::string& name = message[0].get_ref<const std::string&>();
        const std::string& payloadJson = message[1].get_ref<const std::string&>();
        pCallback->Success("");

        if (!m_pWebUI)
        {
            return true;
        }
        else if (name == kReadyMessage)
        {
            m_pWebUI->OnPageReady();
        }
        else if (name == kTextFocusMessage)
        {
            m_pWebUI->m_TextFieldFocused = payloadJson == "true";
        }
        else if (name == kPointerOverMessage)
        {
            m_pWebUI->m_PointerOverElement = payloadJson == "true";
        }
        else
        {
            UIBridge::Invoke(name, payloadJson);
        }
        return true;
    }

private:
    WebUI* m_pWebUI;
    CefRefPtr<CefMessageRouterBrowserSide> m_pRouter;
    GLFWcursor* m_Cursors[3]{}; // Arrow, hand, I-beam.

    IMPLEMENT_REFCOUNTING(WebUIClient);
};

WebUI::WebUI()
{
    m_StartTime = std::chrono::steady_clock::now();

    const std::filesystem::path executableDirectory = GetExecutableDirectory();
    const std::filesystem::path uiDirectory = executableDirectory / "ui";
    if (const char* pDevUrl = std::getenv("PANDORA_WEB_UI_URL"); pDevUrl && *pDevUrl)
    {
        m_DevUrl = pDevUrl;
        m_StartUrl = m_DevUrl;
    }
    else if (std::filesystem::exists(uiDirectory / "index.html"))
    {
        m_StartUrl = WebUIShared::kAppOrigin;
    }
    else
    {
        Log::Warning() << "Web UI: " << (uiDirectory / "index.html").string() << " not found, running without the web UI.";
        return;
    }

#if defined(TARGET_PLATFORM_WINDOWS)
    CefMainArgs mainArgs(GetModuleHandleW(nullptr));
    const std::filesystem::path helperPath = executableDirectory / "pandora_cef_helper.exe";
#else
    static char sProgramName[] = "pandora";
    static char* sArgv[] = { sProgramName, nullptr };
    CefMainArgs mainArgs(1, sArgv);
    const std::filesystem::path helperPath = executableDirectory / "pandora_cef_helper";
#endif

    CefSettings settings;
    settings.no_sandbox = true; // Navigation is limited to the UI instead; see IsAllowedUrl().
    settings.windowless_rendering_enabled = true;
    settings.multi_threaded_message_loop = false;
    settings.background_color = 0;
    settings.log_severity = LOGSEVERITY_WARNING;
    CefString(&settings.browser_subprocess_path) = helperPath.string();
    CefString(&settings.log_file) = (executableDirectory / "cef_log.txt").string();
    // Nothing is meant to persist (no cache_path, so the profile is in memory), but Chromium still
    // needs a directory of its own: the default is shared by every CEF app, and a second instance
    // using it would hand over to the first and exit. One per process, removed at shutdown.
    std::error_code error;
#if defined(TARGET_PLATFORM_WINDOWS)
    const unsigned long processId = GetCurrentProcessId();
#else
    const long processId = static_cast<long>(getpid());
#endif
    m_RootCachePath = std::filesystem::temp_directory_path(error) / ("pandora-cef-" + std::to_string(processId));
    CefString(&settings.root_cache_path) = m_RootCachePath.string();
#if defined(BUILD_DEBUG)
    settings.remote_debugging_port = 9222;
#endif

    CefRefPtr<WebUIApp> pApp = new WebUIApp();
    if (!CefInitialize(mainArgs, settings, pApp, nullptr))
    {
        Log::Error() << "Web UI: failed to initialize CEF (" << CefGetExitCode() << ").";
        return;
    }
    m_CefInitialized = true;
    CefRegisterSchemeHandlerFactory(WebUIShared::kAppScheme, "ui", new AppSchemeHandlerFactory(uiDirectory));

    m_Width = GetWindow()->GetWidth();
    m_Height = GetWindow()->GetHeight();
    glfwGetWindowContentScale(GetWindow()->GetRawWindow(), &m_Scale, nullptr);

    CreatePipeline();

    CefWindowInfo windowInfo;
    windowInfo.SetAsWindowless(0);
    CefBrowserSettings browserSettings;
    browserSettings.windowless_frame_rate = 60;
    browserSettings.background_color = 0; // Transparent: the game shows through wherever the page doesn't draw.

    m_pClient = new WebUIClient(this);
    m_pBrowser = CefBrowserHost::CreateBrowserSync(windowInfo, m_pClient, m_StartUrl, browserSettings, nullptr, nullptr);
    if (!m_pBrowser)
    {
        Log::Error() << "Web UI: failed to create the browser.";
        return;
    }
    m_pBrowser->GetHost()->SetFocus(true);

    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - m_StartTime);
    Log::Info() << "Web UI: CEF " << CEF_VERSION << " started in " << elapsed.count() << " ms, loading " << m_StartUrl;
}

WebUI::~WebUI()
{
    if (m_pBrowser)
    {
        m_pBrowser->GetHost()->CloseBrowser(true);
        // ponytail: bounded wait for OnBeforeClose; CEF asserts in CefShutdown if a browser is still open.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!m_Closed && std::chrono::steady_clock::now() < deadline)
        {
            CefDoMessageLoopWork();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        m_pBrowser = nullptr;
    }

    if (m_pClient)
    {
        m_pClient->Detach();
        m_pClient = nullptr;
    }

    if (m_CefInitialized)
    {
        CefClearSchemeHandlerFactories();
        CefShutdown();
        std::error_code error;
        std::filesystem::remove_all(m_RootCachePath, error);
    }
}

bool WebUI::IsActive() const
{
    return m_pBrowser && GetInputSystem()->GetCursorMode() != CursorMode::Locked;
}

bool WebUI::IsAllowedUrl(const std::string& url) const
{
    // Subresources (fonts, say) aren't navigations, so this doesn't limit them.
    return url.starts_with(WebUIShared::kAppOrigin) || (!m_DevUrl.empty() && url.starts_with(m_DevUrl));
}

void WebUI::Update()
{
    if (!m_CefInitialized)
    {
        return;
    }

    // ponytail: pumped once per frame; switch to external_message_pump if input or paint lag.
    CefDoMessageLoopWork();

    if (!m_pBrowser)
    {
        return;
    }

    const uint32_t width = GetWindow()->GetWidth();
    const uint32_t height = GetWindow()->GetHeight();
    float scale = 1.0f;
    glfwGetWindowContentScale(GetWindow()->GetRawWindow(), &scale, nullptr);
    if (scale != m_Scale)
    {
        m_Scale = scale;
        m_Width = width;
        m_Height = height;
        m_pBrowser->GetHost()->NotifyScreenInfoChanged();
        m_pBrowser->GetHost()->WasResized();
    }
    else if (width != m_Width || height != m_Height)
    {
        m_Width = width;
        m_Height = height;
        m_pBrowser->GetHost()->WasResized();
    }
}

void WebUI::CreatePipeline()
{
    wgpu::Device device = GetRenderSystem()->GetDevice();

    wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = kShader;
    wgpu::ShaderModuleDescriptor shaderModuleDescriptor{
        .nextInChain = &wgsl,
        .label = "Web UI shader"
    };
    wgpu::ShaderModule shaderModule = device.CreateShaderModule(&shaderModuleDescriptor);

    const wgpu::BlendState premultipliedAlpha{
        .color = { .operation = wgpu::BlendOperation::Add, .srcFactor = wgpu::BlendFactor::One, .dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha },
        .alpha = { .operation = wgpu::BlendOperation::Add, .srcFactor = wgpu::BlendFactor::One, .dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha }
    };
    wgpu::ColorTargetState colorTargetState{
        .format = GetWindow()->GetSurfaceFormat(),
        .blend = &premultipliedAlpha
    };
    wgpu::FragmentState fragmentState{
        .module = shaderModule,
        .entryPoint = "fragmentMain",
        .targetCount = 1,
        .targets = &colorTargetState
    };
    wgpu::RenderPipelineDescriptor descriptor{
        .label = "Web UI pipeline",
        .vertex = { .module = shaderModule, .entryPoint = "vertexMain" },
        .fragment = &fragmentState
    };
    m_Pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::BufferDescriptor bufferDescriptor{
        .label = "Web UI offset",
        .usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
        .size = sizeof(m_Offset)
    };
    m_OffsetBuffer = device.CreateBuffer(&bufferDescriptor);
}

void WebUI::OnPaint(const void* pBuffer, int width, int height, const std::vector<CefRect>& dirtyRects)
{
    const uint8_t* pPixels = static_cast<const uint8_t*>(pBuffer);
    const uint32_t paintWidth = static_cast<uint32_t>(width);
    const uint32_t paintHeight = static_cast<uint32_t>(height);
    std::vector<CefRect> rects = dirtyRects;

    if (paintWidth != m_PaintWidth || paintHeight != m_PaintHeight)
    {
        m_PaintWidth = paintWidth;
        m_PaintHeight = paintHeight;
        m_Alpha.assign(static_cast<size_t>(paintWidth) * paintHeight, 0);

        wgpu::TextureDescriptor textureDescriptor{
            .label = "Web UI texture",
            .usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst,
            .size = { .width = paintWidth, .height = paintHeight },
            .format = wgpu::TextureFormat::BGRA8Unorm
        };
        m_Texture = GetRenderSystem()->GetDevice().CreateTexture(&textureDescriptor);

        const std::array<wgpu::BindGroupEntry, 2> entries{
            wgpu::BindGroupEntry{ .binding = 0, .textureView = m_Texture.CreateView() },
            wgpu::BindGroupEntry{ .binding = 1, .buffer = m_OffsetBuffer, .size = sizeof(m_Offset) }
        };
        wgpu::BindGroupDescriptor bindGroupDescriptor{
            .layout = m_Pipeline.GetBindGroupLayout(0),
            .entryCount = entries.size(),
            .entries = entries.data()
        };
        m_BindGroup = GetRenderSystem()->GetDevice().CreateBindGroup(&bindGroupDescriptor);

        // A new texture starts out empty, whatever CEF says is dirty.
        rects = { CefRect(0, 0, width, height) };
    }

    // WriteTexture copies the data before it returns, so CEF's buffer goes straight in: there is no
    // copy of ours to double-buffer, as OnPaint runs on this thread, between frames.
    const uint32_t bytesPerRow = paintWidth * 4;
    for (const CefRect& rect : rects)
    {
        const int x = std::clamp(rect.x, 0, width);
        const int y = std::clamp(rect.y, 0, height);
        const int rectWidth = std::min(rect.width, width - x);
        const int rectHeight = std::min(rect.height, height - y);
        if (rectWidth <= 0 || rectHeight <= 0)
        {
            continue;
        }

        const size_t offset = (static_cast<size_t>(y) * paintWidth + x) * 4;
        wgpu::TexelCopyTextureInfo destination{
            .texture = m_Texture,
            .origin = { .x = static_cast<uint32_t>(x), .y = static_cast<uint32_t>(y) },
            .aspect = wgpu::TextureAspect::All
        };
        wgpu::TexelCopyBufferLayout layout{
            .offset = 0,
            .bytesPerRow = bytesPerRow,
            .rowsPerImage = static_cast<uint32_t>(rectHeight)
        };
        wgpu::Extent3D size{ static_cast<uint32_t>(rectWidth), static_cast<uint32_t>(rectHeight), 1 };
        const size_t dataSize = static_cast<size_t>(bytesPerRow) * (rectHeight - 1) + static_cast<size_t>(rectWidth) * 4;
        GetRenderSystem()->GetDevice().GetQueue().WriteTexture(&destination, pPixels + offset, dataSize, &layout, &size);

        for (int row = y; row < y + rectHeight; row++)
        {
            const uint8_t* pSource = pPixels + (static_cast<size_t>(row) * paintWidth + x) * 4 + 3;
            uint8_t* pAlpha = m_Alpha.data() + static_cast<size_t>(row) * paintWidth + x;
            for (int column = 0; column < rectWidth; column++)
            {
                pAlpha[column] = pSource[column * 4];
            }
        }
    }
}

void WebUI::Render(wgpu::RenderPassEncoder& renderPass)
{
    if (!m_BindGroup)
    {
        return;
    }

    GetRenderSystem()->GetDevice().GetQueue().WriteBuffer(m_OffsetBuffer, 0, &m_Offset, sizeof(m_Offset));
    renderPass.SetPipeline(m_Pipeline);
    renderPass.SetBindGroup(0, m_BindGroup);
    renderPass.Draw(3);
}

void WebUI::OnPageLoadStarted()
{
    m_PageReady = false;
    m_TextFieldFocused = false;
    m_PointerOverElement = true;
}

void WebUI::OnPageReady()
{
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - m_StartTime);
    Log::Info() << "Web UI: page ready " << elapsed.count() << " ms after CEF started initializing.";

    m_PageReady = true;
    std::vector<std::pair<std::string, std::string>> pending;
    pending.swap(m_PendingEmits);
    for (const auto& [name, payloadJson] : pending)
    {
        Emit(name, payloadJson);
    }
}

void WebUI::Emit(const std::string& name, const std::string& payloadJson)
{
    if (!m_pBrowser)
    {
        return;
    }

    if (!m_PageReady)
    {
        // Only the latest of each event matters to a page that hasn't seen any of them yet.
        auto it = std::find_if(m_PendingEmits.begin(), m_PendingEmits.end(), [&name](const auto& emit) { return emit.first == name; });
        if (it != m_PendingEmits.end())
        {
            it->second = payloadJson;
        }
        else
        {
            m_PendingEmits.emplace_back(name, payloadJson);
        }
        return;
    }

    // Both arguments become JS string literals; dispatch() parses the payload itself.
    ExecuteJavaScript("window.__pandora.dispatch(" + nlohmann::json(name).dump() + "," + nlohmann::json(payloadJson).dump() + ");");
}

void WebUI::ExecuteJavaScript(const std::string& code)
{
    CefRefPtr<CefFrame> pFrame = m_pBrowser->GetMainFrame();
    pFrame->ExecuteJavaScript(code, pFrame->GetURL(), 0);
}

bool WebUI::IsUnderCursor() const
{
    if (!m_CursorPosition.has_value() || !m_PointerOverElement)
    {
        return false;
    }

    const int x = static_cast<int>(m_CursorPosition->x);
    const int y = static_cast<int>(m_CursorPosition->y);
    if (x < 0 || y < 0 || x >= static_cast<int>(m_PaintWidth) || y >= static_cast<int>(m_PaintHeight))
    {
        return false;
    }
    return m_Alpha[static_cast<size_t>(y) * m_PaintWidth + x] > 0;
}

int WebUI::GetEventFlags() const
{
    int flags = ToEventFlags(m_Mods);
    flags |= (m_UIButtons & (1u << GLFW_MOUSE_BUTTON_LEFT)) ? EVENTFLAG_LEFT_MOUSE_BUTTON : 0;
    flags |= (m_UIButtons & (1u << GLFW_MOUSE_BUTTON_RIGHT)) ? EVENTFLAG_RIGHT_MOUSE_BUTTON : 0;
    flags |= (m_UIButtons & (1u << GLFW_MOUSE_BUTTON_MIDDLE)) ? EVENTFLAG_MIDDLE_MOUSE_BUTTON : 0;
    return flags;
}

void WebUI::SendMouseMove(bool leave)
{
    if (!m_CursorPosition.has_value())
    {
        return;
    }

    CefMouseEvent event;
    event.x = static_cast<int>(m_CursorPosition->x / m_Scale);
    event.y = static_cast<int>(m_CursorPosition->y / m_Scale);
    event.modifiers = GetEventFlags();
    m_pBrowser->GetHost()->SendMouseMoveEvent(event, leave);
}

bool WebUI::HandleMousePosition(const glm::vec2& position)
{
    m_CursorPosition = position;
    if (!IsActive())
    {
        return false;
    }

    SendMouseMove(false);

    // A drag that started on the game stays with the game, and one that started on the UI with the UI.
    if (m_GameButtons != 0)
    {
        return false;
    }
    return m_UIButtons != 0 || IsUnderCursor();
}

void WebUI::HandleCursorLeave()
{
    if (IsActive())
    {
        SendMouseMove(true);
    }
    m_CursorPosition.reset();
}

bool WebUI::HandleMouseButton(int button, int action, int mods)
{
    m_Mods = mods;
    const std::optional<cef_mouse_button_type_t> cefButton = ToMouseButton(button);
    if (!IsActive() || !cefButton.has_value() || !m_CursorPosition.has_value())
    {
        return false;
    }

    const uint32_t bit = 1u << button;
    if (action == GLFW_PRESS)
    {
        if (!IsUnderCursor() || m_GameButtons != 0)
        {
            m_GameButtons |= bit;
            if (m_TextFieldFocused)
            {
                // As on web, where clicking the canvas takes the focus away from the page.
                ExecuteJavaScript("document.activeElement && document.activeElement.blur();");
            }
            return false;
        }

        const auto now = std::chrono::steady_clock::now();
        const glm::vec2 offset = *m_CursorPosition - m_LastClickPosition;
        if (button == m_LastClickButton && now - m_LastClickTime < kDoubleClickTime && std::abs(offset.x) <= kDoubleClickDistance && std::abs(offset.y) <= kDoubleClickDistance)
        {
            m_ClickCount = m_ClickCount % 3 + 1;
        }
        else
        {
            m_ClickCount = 1;
        }
        m_LastClickButton = button;
        m_LastClickTime = now;
        m_LastClickPosition = *m_CursorPosition;
        m_UIButtons |= bit;
    }
    else if (action == GLFW_RELEASE)
    {
        if (!(m_UIButtons & bit))
        {
            m_GameButtons &= ~bit;
            return false;
        }
    }

    CefMouseEvent event;
    event.x = static_cast<int>(m_CursorPosition->x / m_Scale);
    event.y = static_cast<int>(m_CursorPosition->y / m_Scale);
    event.modifiers = GetEventFlags();
    const bool mouseUp = action == GLFW_RELEASE;
    m_pBrowser->GetHost()->SendMouseClickEvent(event, cefButton.value(), mouseUp, m_ClickCount);
    if (mouseUp)
    {
        m_UIButtons &= ~bit;
    }
    return true;
}

bool WebUI::HandleMouseWheel(double xOffset, double yOffset)
{
    if (!IsActive() || !m_CursorPosition.has_value() || m_GameButtons != 0 || !(m_UIButtons != 0 || IsUnderCursor()))
    {
        return false;
    }

    CefMouseEvent event;
    event.x = static_cast<int>(m_CursorPosition->x / m_Scale);
    event.y = static_cast<int>(m_CursorPosition->y / m_Scale);
    event.modifiers = GetEventFlags();
    m_pBrowser->GetHost()->SendMouseWheelEvent(event, static_cast<int>(xOffset * kWheelPixelsPerLine), static_cast<int>(yOffset * kWheelPixelsPerLine));
    return true;
}

bool WebUI::HandleKey(int key, int scancode, int action, int mods)
{
    m_Mods = mods;
    if (!IsActive() || !m_TextFieldFocused)
    {
        return false;
    }

    CefKeyEvent event;
    event.type = action == GLFW_RELEASE ? KEYEVENT_KEYUP : KEYEVENT_RAWKEYDOWN;
    event.windows_key_code = ToWindowsKeyCode(key);
    event.modifiers = ToEventFlags(mods);
#if defined(TARGET_PLATFORM_WINDOWS)
    // A WM_KEYDOWN lParam: the scan code in bits 16-23, and the extended-key flag in bit 24.
    event.native_key_code = 1 | ((scancode & 0xFF) << 16) | ((scancode & 0x100) << 16);
#else
    event.native_key_code = scancode; // The X11 keycode.
#endif
    m_pBrowser->GetHost()->SendKeyEvent(event);

    // GLFW has no character for Enter, which a form needs to submit.
    if (action != GLFW_RELEASE && (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER))
    {
        event.type = KEYEVENT_CHAR;
        event.character = event.unmodified_character = u'\r';
        m_pBrowser->GetHost()->SendKeyEvent(event);
    }
    return true;
}

void WebUI::HandleChar(unsigned int codepoint)
{
    // ponytail: characters outside the BMP (emoji) are dropped; send surrogate pairs if that matters.
    if (!IsActive() || !m_TextFieldFocused || codepoint > 0xFFFF)
    {
        return;
    }

    CefKeyEvent event;
    event.type = KEYEVENT_CHAR;
    event.windows_key_code = static_cast<int>(codepoint);
    event.character = event.unmodified_character = static_cast<char16_t>(codepoint);
    event.modifiers = ToEventFlags(m_Mods);
    m_pBrowser->GetHost()->SendKeyEvent(event);
}

} // namespace WingsOfSteel
