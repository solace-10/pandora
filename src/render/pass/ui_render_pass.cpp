#include "render/pass/ui_render_pass.hpp"

#include "imgui/imgui_system.hpp"
#include "render/debug_render.hpp"
#include "render/rendersystem.hpp"
#include "render/window.hpp"

#include "pandora.hpp"

#if defined(TARGET_PLATFORM_NATIVE)
#include "ui/cef/web_ui.hpp"
#endif

namespace WingsOfSteel
{

UIRenderPass::UIRenderPass()
: Pass("UI render pass")
{
}

void UIRenderPass::Execute(wgpu::CommandEncoder& encoder)
{
    wgpu::SurfaceTexture surfaceTexture;
    GetWindow()->GetSurface().GetCurrentTexture(&surfaceTexture);

    wgpu::RenderPassColorAttachment colorAttachment{
        .view = surfaceTexture.texture.CreateView(),
        .loadOp = wgpu::LoadOp::Load,
        .storeOp = wgpu::StoreOp::Store
    };

    wgpu::RenderPassDescriptor renderpass{
        .colorAttachmentCount = 1,
        .colorAttachments = &colorAttachment
    };

    wgpu::RenderPassEncoder renderPass = encoder.BeginRenderPass(&renderpass);

#if defined(TARGET_PLATFORM_NATIVE)
    // Under the debug draw and ImGui. Before the global uniforms, as it binds a group 0 of its own.
    if (WebUI* pWebUI = GetWebUI())
    {
        pWebUI->Render(renderPass);
    }
#endif

    GetRenderSystem()->BindGlobalUniforms(renderPass);

    GetDebugRender()->Render(renderPass);
    GetImGuiSystem()->Render(renderPass);

    renderPass.End();
}

} // namespace WingsOfSteel