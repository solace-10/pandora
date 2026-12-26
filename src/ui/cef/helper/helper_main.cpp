// pandora_cef_helper: the executable CEF runs as its renderer, GPU and utility processes. The game
// itself is only ever the browser process (see web_ui.cpp).
//
// The renderer side of the UIBridge lives here: before any page script runs, it defines
// window.__pandora with `native: true` and `invoke(name, json)`, which sends the call to the game
// through CefMessageRouter's window.cefQuery. pandora-bridge.ts picks it up from there.

#if defined(_WIN32)
#include <windows.h>
#endif

#include <include/cef_app.h>
#include <include/wrapper/cef_message_router.h>

#include "ui/cef/shared/app_scheme.hpp"

namespace
{

// __pandoraTextFocus tells the game whether a text field has keyboard focus, so that it can send
// keys to the page while one does, and to the game otherwise.
// __pandoraPointerOver tells it whether the cursor is over an element that takes the mouse, rather than
// only over elements with `pointer-events: none`, which leaves the page's root as the target.
constexpr const char* kInjectedScript = R"JS(
(() => {
    const pandora = (window.__pandora = window.__pandora || {});
    pandora.native = true;
    pandora.invoke = (name, payloadJson) => window.cefQuery({ request: JSON.stringify([name, payloadJson]) });

    const nonTextInputs = ['button', 'checkbox', 'color', 'file', 'image', 'radio', 'range', 'reset', 'submit'];
    const isTextField = (element) =>
        !!element &&
        (element.isContentEditable ||
            element.tagName === 'TEXTAREA' ||
            element.tagName === 'SELECT' ||
            (element.tagName === 'INPUT' && !nonTextInputs.includes(element.type)));
    window.addEventListener('focusin', (event) => pandora.invoke('__pandoraTextFocus', JSON.stringify(isTextField(event.target))), true);
    window.addEventListener('focusout', () => pandora.invoke('__pandoraTextFocus', 'false'), true);

    let pointerOver = null;
    window.addEventListener('mousemove', (event) => {
        const over = event.target !== document.documentElement && event.target !== document.body;
        if (over !== pointerOver) {
            pointerOver = over;
            pandora.invoke('__pandoraPointerOver', JSON.stringify(over));
        }
    }, true);
})();
)JS";

class HelperApp : public CefApp, public CefRenderProcessHandler
{
public:
    CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override { return this; }

    void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> pRegistrar) override
    {
        WingsOfSteel::WebUIShared::RegisterAppScheme(pRegistrar);
    }

    void OnWebKitInitialized() override
    {
        m_pRouter = CefMessageRouterRendererSide::Create(CefMessageRouterConfig());
    }

    void OnContextCreated(CefRefPtr<CefBrowser> pBrowser, CefRefPtr<CefFrame> pFrame, CefRefPtr<CefV8Context> pContext) override
    {
        m_pRouter->OnContextCreated(pBrowser, pFrame, pContext);
        if (pFrame->IsMain())
        {
            CefRefPtr<CefV8Value> pResult;
            CefRefPtr<CefV8Exception> pException;
            pContext->Eval(kInjectedScript, pFrame->GetURL(), 0, pResult, pException);
        }
    }

    void OnContextReleased(CefRefPtr<CefBrowser> pBrowser, CefRefPtr<CefFrame> pFrame, CefRefPtr<CefV8Context> pContext) override
    {
        m_pRouter->OnContextReleased(pBrowser, pFrame, pContext);
    }

    bool OnProcessMessageReceived(CefRefPtr<CefBrowser> pBrowser, CefRefPtr<CefFrame> pFrame, CefProcessId sourceProcess, CefRefPtr<CefProcessMessage> pMessage) override
    {
        return m_pRouter->OnProcessMessageReceived(pBrowser, pFrame, sourceProcess, pMessage);
    }

private:
    CefRefPtr<CefMessageRouterRendererSide> m_pRouter;

    IMPLEMENT_REFCOUNTING(HelperApp);
};

} // namespace

#if defined(_WIN32)
int APIENTRY wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int)
{
    CefMainArgs mainArgs(hInstance);
#else
int main(int argc, char* argv[])
{
    CefMainArgs mainArgs(argc, argv);
#endif
    CefRefPtr<HelperApp> pApp = new HelperApp();
    return CefExecuteProcess(mainArgs, pApp, nullptr);
}
