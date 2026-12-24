#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <webgpu/webgpu_cpp.h>

#include "core/signal.hpp"
#include "core/smart_ptr.hpp"
#include "particles/particle_simulation.hpp"
#include "resources/resource_shader.hpp"
#include "scene/systems/system.hpp"

namespace WingsOfSteel
{

DECLARE_SMART_PTR(ResourceTexture2D);

// Plays particle effects such as explosions, each described by a JSON file (see ParticleEffect).
// They are simulated on the CPU and drawn as instanced, camera-facing quads by BaseRenderPass, in
// HDR and after the rest of the scene. Particles don't cast shadows or write depth.
class ParticleSystem : public System
{
public:
    ParticleSystem();
    ~ParticleSystem();

    void Initialize(Scene* pScene) override {}
    void Update(float delta) override;

    // Loads an effect and its sheets ahead of time, so the first one to play isn't late.
    void Preload(const std::string& effectPath);

    // Particles start with the given velocity, usually that of whatever is exploding. Scale multiplies
    // the effect's sizes, distances and speeds, and tint its colors.
    void Spawn(const std::string& effectPath, const glm::vec3& position, const glm::vec3& velocity = glm::vec3(0.0f), float scale = 1.0f, const glm::vec3& tint = glm::vec3(1.0f));

    void Render(wgpu::RenderPassEncoder& renderPass);

    const ParticleSimulation& GetSimulation() const { return m_Simulation; }

private:
    // Matches InstanceInput in particles.wgsl.
    struct Instance
    {
        glm::vec3 position;
        float size;
        glm::vec3 stretch;
        float rotation;
        glm::vec4 color;
        float frame;
        float columns; // 0 without a sheet.
        float rows;
        float additive;
    };

    struct Sheet
    {
        std::string path;
        ResourceTexture2DSharedPtr pTexture; // Null until loaded.
        wgpu::BindGroup bindGroup;
    };

    struct SortedParticle
    {
        const Particle* pParticle;
        float depth;
    };

    void RequestEffect(const std::string& effectPath, std::function<void(const ParticleEffect&)> onEffectReady);
    uint32_t GetSheetIndex(const std::string& path);
    void SetSheetTexture(Sheet& sheet, ResourceTexture2DSharedPtr pTexture);
    void CreateRenderPipeline();

    ParticleSimulation m_Simulation;
    std::unordered_map<std::string, std::unique_ptr<ParticleEffect>> m_Effects; // Never unloaded, as particles point into them.
    std::vector<Sheet> m_Sheets; // The first is a white texel, for particles without a sheet.

    ResourceShaderSharedPtr m_pShader;
    std::optional<SignalId> m_ShaderInjectionSignalId;
    wgpu::Sampler m_Sampler;
    wgpu::BindGroupLayout m_SheetBindGroupLayout;
    wgpu::RenderPipeline m_RenderPipeline;
    wgpu::Buffer m_InstanceBuffer;
    size_t m_InstanceCapacity{ 0 };
    std::vector<Instance> m_Instances;
    std::vector<SortedParticle> m_SortedParticles;
};

} // namespace WingsOfSteel
