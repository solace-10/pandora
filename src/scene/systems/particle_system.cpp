#include "scene/systems/particle_system.hpp"

#include <algorithm>
#include <array>
#include <tuple>

#include <glm/geometric.hpp>

#include "pandora.hpp"
#include "render/rendersystem.hpp"
#include "render/window.hpp"
#include "resources/resource_data_store.hpp"
#include "resources/resource_system.hpp"
#include "resources/resource_texture_2d.hpp"
#include "scene/components/camera_component.hpp"
#include "scene/entity.hpp"
#include "scene/scene.hpp"

namespace WingsOfSteel
{

ParticleSystem::ParticleSystem()
{
    wgpu::Device device = GetRenderSystem()->GetDevice();

    wgpu::SamplerDescriptor samplerDescriptor{
        .label = "Particle sampler",
        .magFilter = wgpu::FilterMode::Linear,
        .minFilter = wgpu::FilterMode::Linear,
        .mipmapFilter = wgpu::MipmapFilterMode::Linear
    };
    m_Sampler = device.CreateSampler(&samplerDescriptor);

    std::array<wgpu::BindGroupLayoutEntry, 2> layoutEntries{
        wgpu::BindGroupLayoutEntry{
            .binding = 0,
            .visibility = wgpu::ShaderStage::Fragment,
            .sampler{ .type = wgpu::SamplerBindingType::Filtering } },
        wgpu::BindGroupLayoutEntry{
            .binding = 1,
            .visibility = wgpu::ShaderStage::Fragment,
            .texture{ .sampleType = wgpu::TextureSampleType::Float } }
    };
    wgpu::BindGroupLayoutDescriptor layoutDescriptor{
        .label = "Particle sheet",
        .entryCount = layoutEntries.size(),
        .entries = layoutEntries.data()
    };
    m_SheetBindGroupLayout = device.CreateBindGroupLayout(&layoutDescriptor);

    const std::array<unsigned char, 4> white{ 255, 255, 255, 255 };
    m_Sheets.emplace_back();
    SetSheetTexture(m_Sheets.back(), std::make_shared<ResourceTexture2D>("White particle", ColorSpace::Linear, white.data(), white.size(), 1, 1, 4, MipLevels::None));

    GetResourceSystem()->RequestResource("/shaders/pandora/particles.wgsl", [this](ResourceSharedPtr pResource) {
        m_pShader = std::dynamic_pointer_cast<ResourceShader>(pResource);
        CreateRenderPipeline();

        m_ShaderInjectionSignalId = GetResourceSystem()->GetShaderInjectedSignal().Connect(
            [this](ResourceShader* pResourceShader) {
                if (pResourceShader == m_pShader.get())
                {
                    CreateRenderPipeline();
                }
            });
    });
}

ParticleSystem::~ParticleSystem()
{
    if (GetResourceSystem() && m_ShaderInjectionSignalId.has_value())
    {
        GetResourceSystem()->GetShaderInjectedSignal().Disconnect(m_ShaderInjectionSignalId.value());
    }
}

void ParticleSystem::Update(float delta)
{
    m_Simulation.Update(delta);
}

void ParticleSystem::Preload(const std::string& effectPath)
{
    RequestEffect(effectPath, [](const ParticleEffect& effect) {});
}

void ParticleSystem::Spawn(const std::string& effectPath, const glm::vec3& position, const glm::vec3& velocity, float scale, const glm::vec3& tint)
{
    RequestEffect(effectPath, [this, position, velocity, scale, tint](const ParticleEffect& effect) {
        m_Simulation.Spawn(effect, position, velocity, scale, tint);
    });
}

void ParticleSystem::RequestEffect(const std::string& effectPath, std::function<void(const ParticleEffect&)> onEffectReady)
{
    const auto effectIt = m_Effects.find(effectPath);
    if (effectIt != m_Effects.end())
    {
        onEffectReady(*effectIt->second);
        return;
    }

    GetResourceSystem()->RequestResource(effectPath, [this, effectPath, onEffectReady](ResourceSharedPtr pResource) {
        std::unique_ptr<ParticleEffect>& pEffect = m_Effects[effectPath];
        if (!pEffect) // It may have been requested more than once while it was loading.
        {
            ResourceDataStoreSharedPtr pDataStore = std::dynamic_pointer_cast<ResourceDataStore>(pResource);
            pEffect = std::make_unique<ParticleEffect>(ParticleEffect::Deserialize(pDataStore.get(), pDataStore->Data()));
            for (ParticleLayer& layer : pEffect->layers)
            {
                layer.sheetIndex = layer.sheet.empty() ? 0 : GetSheetIndex(layer.sheet);
            }
        }
        onEffectReady(*pEffect);
    });
}

uint32_t ParticleSystem::GetSheetIndex(const std::string& path)
{
    const auto it = std::find_if(m_Sheets.begin(), m_Sheets.end(), [&path](const Sheet& sheet) { return sheet.path == path; });
    if (it != m_Sheets.end())
    {
        return static_cast<uint32_t>(it - m_Sheets.begin());
    }

    const uint32_t index = static_cast<uint32_t>(m_Sheets.size());
    m_Sheets.push_back({ .path = path });
    GetResourceSystem()->RequestResource(path, [this, index](ResourceSharedPtr pResource) {
        SetSheetTexture(m_Sheets[index], std::dynamic_pointer_cast<ResourceTexture2D>(pResource));
    });
    return index;
}

void ParticleSystem::SetSheetTexture(Sheet& sheet, ResourceTexture2DSharedPtr pTexture)
{
    sheet.pTexture = pTexture;

    std::array<wgpu::BindGroupEntry, 2> entries{
        wgpu::BindGroupEntry{ .binding = 0, .sampler = m_Sampler },
        wgpu::BindGroupEntry{ .binding = 1, .textureView = pTexture->GetTextureView() }
    };
    wgpu::BindGroupDescriptor descriptor{
        .label = "Particle sheet",
        .layout = m_SheetBindGroupLayout,
        .entryCount = entries.size(),
        .entries = entries.data()
    };
    sheet.bindGroup = GetRenderSystem()->GetDevice().CreateBindGroup(&descriptor);
}

void ParticleSystem::CreateRenderPipeline()
{
    // Premultiplied, so one pipeline draws both blend modes: additive particles write no alpha.
    wgpu::BlendState blendState{
        .color{
            .srcFactor = wgpu::BlendFactor::One,
            .dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha },
        .alpha{
            .srcFactor = wgpu::BlendFactor::Zero,
            .dstFactor = wgpu::BlendFactor::One }
    };
    wgpu::ColorTargetState colorTargetState{
        .format = GetWindow()->GetSceneFormat(),
        .blend = &blendState
    };
    wgpu::FragmentState fragmentState{
        .module = m_pShader->GetShaderModule(),
        .targetCount = 1,
        .targets = &colorTargetState
    };

    std::array<wgpu::BindGroupLayout, 2> bindGroupLayouts{ GetRenderSystem()->GetGlobalUniformsLayout(), m_SheetBindGroupLayout };
    wgpu::PipelineLayoutDescriptor pipelineLayoutDescriptor{
        .bindGroupLayoutCount = bindGroupLayouts.size(),
        .bindGroupLayouts = bindGroupLayouts.data()
    };
    wgpu::PipelineLayout pipelineLayout = GetRenderSystem()->GetDevice().CreatePipelineLayout(&pipelineLayoutDescriptor);

    wgpu::DepthStencilState depthState{
        .format = wgpu::TextureFormat::Depth32Float,
        .depthWriteEnabled = false,
        .depthCompare = wgpu::CompareFunction::Less
    };

    std::array<wgpu::VertexAttribute, 4> attributes = {
        wgpu::VertexAttribute{ .format = wgpu::VertexFormat::Float32x4, .offset = offsetof(Instance, position), .shaderLocation = 0 },
        wgpu::VertexAttribute{ .format = wgpu::VertexFormat::Float32x4, .offset = offsetof(Instance, stretch), .shaderLocation = 1 },
        wgpu::VertexAttribute{ .format = wgpu::VertexFormat::Float32x4, .offset = offsetof(Instance, color), .shaderLocation = 2 },
        wgpu::VertexAttribute{ .format = wgpu::VertexFormat::Float32x4, .offset = offsetof(Instance, frame), .shaderLocation = 3 }
    };
    wgpu::VertexBufferLayout instanceLayout{
        .stepMode = wgpu::VertexStepMode::Instance,
        .arrayStride = sizeof(Instance),
        .attributeCount = attributes.size(),
        .attributes = attributes.data()
    };

    wgpu::RenderPipelineDescriptor descriptor{
        .label = "Particle render pipeline",
        .layout = pipelineLayout,
        .vertex = {
            .module = m_pShader->GetShaderModule(),
            .bufferCount = 1,
            .buffers = &instanceLayout },
        .primitive = { .topology = wgpu::PrimitiveTopology::TriangleList, .cullMode = wgpu::CullMode::None },
        .depthStencil = &depthState,
        .multisample = { .count = RenderSystem::MsaaSampleCount },
        .fragment = &fragmentState
    };
    m_RenderPipeline = GetRenderSystem()->GetDevice().CreateRenderPipeline(&descriptor);
}

void ParticleSystem::Render(wgpu::RenderPassEncoder& renderPass)
{
    EntitySharedPtr pCamera = GetActiveScene() ? GetActiveScene()->GetCamera() : nullptr;
    if (!m_RenderPipeline || !pCamera || m_Simulation.GetParticles().empty())
    {
        return;
    }

    // Smoke goes first, furthest away to nearest. Additive particles look the same in any order, so
    // they are only grouped by sheet.
    const Camera& camera = pCamera->GetComponent<CameraComponent>().camera;
    const glm::vec3 cameraPosition = camera.GetPosition();
    const glm::vec3 cameraForward = glm::normalize(camera.GetTarget() - cameraPosition);
    m_SortedParticles.clear();
    for (const Particle& particle : m_Simulation.GetParticles())
    {
        if (m_Sheets[particle.pLayer->sheetIndex].bindGroup)
        {
            const bool isSorted = (particle.pLayer->blend == ParticleBlend::Alpha);
            m_SortedParticles.push_back({ &particle, isSorted ? glm::dot(particle.position - cameraPosition, cameraForward) : 0.0f });
        }
    }
    std::sort(m_SortedParticles.begin(), m_SortedParticles.end(), [](const SortedParticle& a, const SortedParticle& b) {
        const ParticleLayer& layerA = *a.pParticle->pLayer;
        const ParticleLayer& layerB = *b.pParticle->pLayer;
        return std::tuple(layerA.blend, -a.depth, layerA.sheetIndex) < std::tuple(layerB.blend, -b.depth, layerB.sheetIndex);
    });
    if (m_SortedParticles.empty())
    {
        return;
    }

    m_Instances.clear();
    for (const SortedParticle& sortedParticle : m_SortedParticles)
    {
        const Particle& particle = *sortedParticle.pParticle;
        const ParticleLayer& layer = *particle.pLayer;
        const bool hasSheet = (layer.sheetIndex != 0);
        m_Instances.push_back({ .position = particle.position,
            .size = particle.GetCurrentSize(),
            .stretch = particle.velocity * layer.stretch,
            .rotation = particle.rotation,
            .color = particle.GetCurrentColor(),
            .frame = particle.GetCurrentFrame(),
            .columns = hasSheet ? static_cast<float>(layer.columns) : 0.0f,
            .rows = static_cast<float>(layer.rows),
            .additive = (layer.blend == ParticleBlend::Additive) ? 1.0f : 0.0f });
    }

    if (m_Instances.size() > m_InstanceCapacity)
    {
        m_InstanceCapacity = std::max<size_t>(m_Instances.size() * 2, 1024);
        wgpu::BufferDescriptor bufferDescriptor{
            .label = "Particle instance buffer",
            .usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::Vertex,
            .size = m_InstanceCapacity * sizeof(Instance)
        };
        m_InstanceBuffer = GetRenderSystem()->GetDevice().CreateBuffer(&bufferDescriptor);
    }
    GetRenderSystem()->GetDevice().GetQueue().WriteBuffer(m_InstanceBuffer, 0, m_Instances.data(), m_Instances.size() * sizeof(Instance));

    renderPass.SetPipeline(m_RenderPipeline);
    renderPass.SetVertexBuffer(0, m_InstanceBuffer, 0, m_Instances.size() * sizeof(Instance));

    // One draw per run of particles with the same sheet.
    // ponytail: smoke from several sheets in the same place breaks up the runs. If that ever makes for
    // too many draws, put the sheets in a texture array.
    for (size_t first = 0; first < m_SortedParticles.size();)
    {
        const uint32_t sheetIndex = m_SortedParticles[first].pParticle->pLayer->sheetIndex;
        size_t end = first + 1;
        while (end < m_SortedParticles.size() && m_SortedParticles[end].pParticle->pLayer->sheetIndex == sheetIndex)
        {
            end++;
        }
        renderPass.SetBindGroup(1, m_Sheets[sheetIndex].bindGroup);
        renderPass.Draw(6, static_cast<uint32_t>(end - first), 0, static_cast<uint32_t>(first));
        first = end;
    }
}

} // namespace WingsOfSteel
