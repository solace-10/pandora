#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_wgpu.h"

#include "imgui/imgui_system.hpp"

#include "imgui/fonts/exo2_regular_data.hpp"
#include "imgui/fonts/exo2_semi_bold_data.hpp"
#include "imgui/fonts/icons_font_awesome.hpp"
#include "imgui/fonts/icons_font_awesome_data.hpp"
#include "imgui/fonts/supplymono_regular_data.hpp"
#include "imgui/fonts/supplymono_semibold_data.hpp"
#include "imgui/fonts/ubuntu_mono_data.hpp"
#include "imgui/profiling_overlay.hpp"
#include "input/input_system.hpp"
#include "pandora.hpp"
#include "render/lighting/lighting_system.hpp"
#include "render/debug_render.hpp"
#include "render/debug_render_demo.hpp"
#include "render/rendersystem.hpp"
#include "render/shader_editor.hpp"
#include "render/window.hpp"

namespace WingsOfSteel
{

ImGuiSystem::ImGuiSystem()
{
    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGui::StyleColorsDark();

    // Setup Platform/Renderer backends
    ImGui_ImplGlfw_InitForOther(GetWindow()->GetRawWindow(), true);
#if defined(TARGET_PLATFORM_WEB)
    ImGui_ImplGlfw_InstallEmscriptenCallbacks(GetWindow()->GetRawWindow(), "#canvas");
    ImGui::GetIO().IniFilename = nullptr; // Disable ini files when targetting web, as we don't support writing temporary files.
#endif
    ImGui_ImplWGPU_InitInfo init_info;
    init_info.Device = GetRenderSystem()->GetDevice().Get();
    init_info.NumFramesInFlight = 3;
    init_info.RenderTargetFormat = static_cast<WGPUTextureFormat>(GetWindow()->GetSurfaceFormat());
    init_info.DepthStencilFormat = WGPUTextureFormat_Undefined;
    ImGui_ImplWGPU_Init(&init_info);

    RegisterFonts();
    ApplyStyle();

    m_pProfilingOverlay = std::make_unique<ProfilingOverlay>();
}

ImGuiSystem::~ImGuiSystem()
{
    ImGui_ImplWGPU_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
}

void ImGuiSystem::OnFrameStart()
{    
    ImGui_ImplWGPU_NewFrame();
    ImGui_ImplGlfw_NewFrame();

    // The GLFW backend asks the OS for the window's size, which can already be newer than the one the surface
    // was configured with: on X11, glfwPollEvents() may leave a resize unread until the next frame. Drawing at
    // that size would put scissor rects outside the surface, which is a validation error.
    ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(GetWindow()->GetWidth()), static_cast<float>(GetWindow()->GetHeight()));

    // Override the cursor position with the one from the InputSystem.
    // This needs to happen before new frame, which is where the events are processed.
    const std::optional<glm::vec2> cursorPosition = GetInputSystem()->GetCursorPosition();
    if (cursorPosition.has_value())
    {
        const glm::vec2& pos = cursorPosition.value();
        ImGui::GetIO().AddMousePosEvent(pos.x, pos.y);
    }
    
    ImGui::NewFrame();
}

void ImGuiSystem::Update()
{
#if defined(BUILD_DEBUG)
    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("Engine"))
        {
            if (ImGui::BeginMenu("Demos"))
            {
                ImGui::MenuItem("ImGui demo window", nullptr, &m_ShowDemoWindow);

                if (ImGui::MenuItem("Debug draw demo", nullptr, &m_DebugDrawDemo))
                {
                    GetDebugRender()->GetDemo()->Show(m_DebugDrawDemo);
                }

                ImGui::EndMenu();
            }

            LightingSystem* pLightingSystem = GetRenderSystem()->GetLightingSystem();
            bool showLighting = pLightingSystem->IsDebugUIVisible();
            if (ImGui::MenuItem("Lighting", nullptr, &showLighting))
            {
                pLightingSystem->ShowDebugUI(showLighting);
            }

            ImGui::MenuItem("Post-processing", nullptr, &m_ShowPostProcessing);

            bool showProfiling = m_pProfilingOverlay->IsVisible();
            if (ImGui::MenuItem("Profiling", nullptr, &showProfiling))
            {
                m_pProfilingOverlay->Show(showProfiling);
            }

            if (ImGui::MenuItem("Shader editor", nullptr, &m_ShowShaderEditor))
            {
                GetRenderSystem()->GetShaderEditor()->Show(m_ShowShaderEditor);
            }

            ImGui::EndMenu();
        }

        if (m_GameMenuBarCallback)
        {
            m_GameMenuBarCallback();
        }

        ImGui::EndMainMenuBar();
    }

    if (m_ShowDemoWindow)
    {
        ImGui::ShowDemoWindow(&m_ShowDemoWindow);
    }

    if (m_ShowPostProcessing)
    {
        DrawPostProcessingWindow();
    }

    m_pProfilingOverlay->Update();
#endif // BUILD_DEBUG
}

void ImGuiSystem::DrawPostProcessingWindow()
{
    ImGui::SetNextWindowSize(ImVec2(500, 0), ImGuiCond_Once);
    if (ImGui::Begin("Post-processing", &m_ShowPostProcessing))
    {
        LightingSystem* pLightingSystem = GetRenderSystem()->GetLightingSystem();

        float exposure = pLightingSystem->GetExposure();
        if (ImGui::SliderFloat("Exposure (EV)", &exposure, -10.0f, 10.0f))
        {
            pLightingSystem->SetExposure(exposure);
        }

        float bloomStrength = pLightingSystem->GetBloomStrength();
        if (ImGui::SliderFloat("Bloom strength", &bloomStrength, 0.0f, 1.0f))
        {
            pLightingSystem->SetBloomStrength(bloomStrength);
        }

        float bleachBypass = pLightingSystem->GetBleachBypass();
        if (ImGui::SliderFloat("Bleach bypass", &bleachBypass, 0.0f, 1.0f))
        {
            pLightingSystem->SetBleachBypass(bleachBypass);
        }

        int tonemapper = static_cast<int>(pLightingSystem->GetTonemapper());
        if (ImGui::Combo("Tonemapper", &tonemapper, "PBR Neutral\0ACES\0AgX\0"))
        {
            pLightingSystem->SetTonemapper(static_cast<Tonemapper>(tonemapper));
        }
    }
    ImGui::End();
}

void ImGuiSystem::Render(wgpu::RenderPassEncoder& pass)
{
    ImGui::Render();

    ImDrawData* pDrawData = ImGui::GetDrawData();
    if (!m_Visible)
    {
        pDrawData->CmdLists.clear();
        pDrawData->CmdListsCount = 0;
        pDrawData->TotalVtxCount = 0;
        pDrawData->TotalIdxCount = 0;
        pDrawData->AddDrawList(ImGui::GetForegroundDrawList());
    }

    ImGui_ImplWGPU_RenderDrawData(pDrawData, pass.Get());
}

void ImGuiSystem::Show(bool state)
{
    m_Visible = state;

    const ImGuiConfigFlags inputFlags = ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;
    if (state)
    {
        ImGui::GetIO().ConfigFlags &= ~inputFlags;
    }
    else
    {
        ImGui::GetIO().ConfigFlags |= inputFlags;
    }
}

void ImGuiSystem::SetGameMenuBarCallback(ImGuiGameMenuBarCallback callback)
{
    m_GameMenuBarCallback = callback;
}

void ImGuiSystem::RegisterFonts()
{
    // Ideally font loading would be requested by the game and loaded asynchronously.
    const float defaultFontSize = 22.0f;
    const float defaultIconsFontSize = 22.0f;

    ImFontAtlas* pFontAtlas = ImGui::GetIO().Fonts;
    ImFont* pDefaultFont = pFontAtlas->AddFontFromMemoryCompressedTTF(sExo2Regular_compressed_data, sExo2Regular_compressed_size, defaultFontSize);

    // Merge FontAwesome into the default font.
    const ImWchar iconsRanges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 };
    ImFontConfig iconsConfig;
    iconsConfig.MergeMode = true;
    iconsConfig.GlyphMinAdvanceX = defaultFontSize;
    iconsConfig.GlyphOffset = ImVec2(0.0f, 2.0f);
    pFontAtlas->AddFontFromMemoryCompressedTTF(sFontAwesomeCompressedData, sFontAwesomeCompressedSize, defaultIconsFontSize, &iconsConfig, iconsRanges);
    RegisterFont(Font::EXO2_REGULAR_22, pDefaultFont);
    RegisterFont(Font::EXO2_SEMIBOLD_22, pFontAtlas->AddFontFromMemoryCompressedTTF(sExo2SemiBold_compressed_data, sExo2SemiBold_compressed_size, defaultFontSize));
    RegisterFont(Font::EXO2_SEMIBOLD_32, pFontAtlas->AddFontFromMemoryCompressedTTF(sExo2SemiBold_compressed_data, sExo2SemiBold_compressed_size, 32.0f));
    RegisterFont(Font::UBUNTU_MONO_18, pFontAtlas->AddFontFromMemoryCompressedTTF(sUbuntuMono_compressed_data, sUbuntuMono_compressed_size, 18.0f));
    RegisterFont(Font::SUPPLY_MONO_SEMIBOLD_18, pFontAtlas->AddFontFromMemoryCompressedTTF(sSupplyMonoSemiBold_compressed_data, sSupplyMonoSemiBold_compressed_size, 24.0f));
    RegisterFont(Font::SUPPLY_MONO_REGULAR_22, pFontAtlas->AddFontFromMemoryCompressedTTF(sSupplyMonoRegular_compressed_data, sSupplyMonoRegular_compressed_size, 16.0f));
    RegisterFont(Font::SUPPLY_MONO_REGULAR_32, pFontAtlas->AddFontFromMemoryCompressedTTF(sSupplyMonoRegular_compressed_data, sSupplyMonoRegular_compressed_size, 32.0f));
    pFontAtlas->Build();
}

void ImGuiSystem::RegisterFont(Font font, ImFont* pImFont)
{
    m_Fonts[static_cast<size_t>(font)] = pImFont;
}

void ImGuiSystem::ApplyStyle()
{
    ImGuiStyle* pStyle = &ImGui::GetStyle();

    pStyle->WindowBorderSize = 0.0f;
    pStyle->WindowPadding = ImVec2(15, 15);
    pStyle->WindowRounding = 10.0f;
    pStyle->FramePadding = ImVec2(5, 5);
    pStyle->FrameRounding = 4.0f;
    pStyle->ItemSpacing = ImVec2(12, 8);
    pStyle->ItemInnerSpacing = ImVec2(8, 6);
    pStyle->IndentSpacing = 25.0f;
    pStyle->ScrollbarSize = 15.0f;
    pStyle->ScrollbarRounding = 9.0f;
    pStyle->GrabMinSize = 5.0f;
    pStyle->GrabRounding = 3.0f;

    pStyle->Colors[ImGuiCol_Text] = ImColor(240, 240, 240, 255);
    pStyle->Colors[ImGuiCol_TextDisabled] = ImVec4(0.40f, 0.39f, 0.38f, 0.77f);
    pStyle->Colors[ImGuiCol_WindowBg] = ImColor(46, 46, 46, 240);
    pStyle->Colors[ImGuiCol_ChildBg] = ImColor(0, 0, 0, 14);
    pStyle->Colors[ImGuiCol_PopupBg] = ImColor(70, 70, 70, 230);
    pStyle->Colors[ImGuiCol_Border] = ImColor(5, 250, 191, 50);
    pStyle->Colors[ImGuiCol_BorderShadow] = ImVec4(0.92f, 0.91f, 0.88f, 0.00f);
    pStyle->Colors[ImGuiCol_FrameBg] = ImColor(70, 70, 70, 255);
    pStyle->Colors[ImGuiCol_FrameBgHovered] = ImColor(80, 80, 80, 255);
    pStyle->Colors[ImGuiCol_FrameBgActive] = ImColor(90, 90, 90, 255);
    pStyle->Colors[ImGuiCol_TitleBg] = ImColor(70, 70, 70, 255);
    pStyle->Colors[ImGuiCol_TitleBgCollapsed] = ImColor(80, 80, 80, 255);
    pStyle->Colors[ImGuiCol_TitleBgActive] = ImColor(90, 90, 90, 255);
    pStyle->Colors[ImGuiCol_MenuBarBg] = ImColor(70, 70, 70, 255);
    pStyle->Colors[ImGuiCol_ScrollbarBg] = ImVec4(1.00f, 0.98f, 0.95f, 0.00f);
    pStyle->Colors[ImGuiCol_ScrollbarGrab] = ImColor(70, 70, 70, 255);
    pStyle->Colors[ImGuiCol_ScrollbarGrabHovered] = ImColor(80, 80, 80, 255);
    pStyle->Colors[ImGuiCol_ScrollbarGrabActive] = ImColor(5, 250, 191, 200);
    // pStyle->Colors[ImGuiCol_ComboBg]               = ImVec4(1.00f, 0.98f, 0.95f, 1.00f);
    pStyle->Colors[ImGuiCol_CheckMark] = ImVec4(0.02f, 0.98f, 0.75f, 0.80f);
    pStyle->Colors[ImGuiCol_SliderGrab] = ImColor(5, 250, 191, 200);
    pStyle->Colors[ImGuiCol_SliderGrabActive] = ImColor(5, 250, 191, 255);
    pStyle->Colors[ImGuiCol_Button] = ImVec4(0.02f, 0.98f, 0.75f, 0.75f);
    pStyle->Colors[ImGuiCol_ButtonHovered] = ImVec4(0.02f, 0.98f, 0.75f, 1.00f);
    pStyle->Colors[ImGuiCol_ButtonActive] = ImVec4(0.02f, 0.98f, 0.75f, 1.00f);
    pStyle->Colors[ImGuiCol_Header] = ImColor(70, 70, 70, 255);
    pStyle->Colors[ImGuiCol_HeaderHovered] = ImColor(5, 250, 191, 200);
    pStyle->Colors[ImGuiCol_HeaderActive] = ImColor(5, 250, 191, 255);
    // pStyle->Colors[ImGuiCol_Column]                = ImVec4(0.00f, 0.00f, 0.00f, 0.32f);
    // pStyle->Colors[ImGuiCol_ColumnHovered]         = ImVec4(0.02f, 0.98f, 0.75f, 0.78f);
    // pStyle->Colors[ImGuiCol_ColumnActive]          = ImVec4(0.02f, 0.98f, 0.75f, 1.00f);
    pStyle->Colors[ImGuiCol_ResizeGrip] = ImColor(70, 70, 70, 255);
    pStyle->Colors[ImGuiCol_ResizeGripHovered] = ImColor(5, 250, 191, 200);
    pStyle->Colors[ImGuiCol_ResizeGripActive] = ImColor(5, 250, 191, 255);
    // pStyle->Colors[ImGuiCol_CloseButton]           = ImVec4(0.40f, 0.39f, 0.38f, 0.16f);
    // pStyle->Colors[ImGuiCol_CloseButtonHovered]    = ImVec4(0.40f, 0.39f, 0.38f, 0.39f);
    // pStyle->Colors[ImGuiCol_CloseButtonActive]     = ImVec4(0.40f, 0.39f, 0.38f, 1.00f);
    pStyle->Colors[ImGuiCol_PlotLines] = ImVec4(0.40f, 0.39f, 0.38f, 0.63f);
    pStyle->Colors[ImGuiCol_PlotLinesHovered] = ImVec4(0.02f, 0.98f, 0.75f, 1.00f);
    pStyle->Colors[ImGuiCol_PlotHistogram] = ImVec4(0.40f, 0.39f, 0.38f, 0.63f);
    pStyle->Colors[ImGuiCol_PlotHistogramHovered] = ImVec4(0.02f, 0.98f, 0.75f, 1.00f);
    pStyle->Colors[ImGuiCol_TextSelectedBg] = ImVec4(0.02f, 0.98f, 0.75f, 0.43f);
    pStyle->Colors[ImGuiCol_ModalWindowDimBg] = ImColor(0, 0, 0, 150);
    pStyle->Colors[ImGuiCol_Separator] = ImColor(5, 250, 191, 255);
}

} // namespace WingsOfSteel
