#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "particles/particle_effect.hpp"

namespace WingsOfSteel
{

struct Particle
{
    const ParticleLayer* pLayer{ nullptr };
    glm::vec3 position{ 0.0f };
    glm::vec3 velocity{ 0.0f };
    float age{ 0.0f };
    float lifetime{ 1.0f };
    float size{ 1.0f };
    float rotation{ 0.0f }; // Radians.
    float spin{ 0.0f };
    glm::vec3 tint{ 1.0f };

    float GetCurrentSize() const;
    glm::vec4 GetCurrentColor() const;
    float GetCurrentFrame() const; // The fraction is how far it has blended into the next frame.
};

// Moves and ages particles on the CPU. Knows nothing about drawing them: see ParticleSystem.
class ParticleSimulation
{
public:
    // New particles are dropped beyond this, so a pile-up of effects can't slow the game to a halt.
    static constexpr size_t kMaxParticles = 16384;

    // The effect must outlive its particles. Scale multiplies its sizes, distances and
    // speeds, and tint its colors.
    void Spawn(const ParticleEffect& effect, const glm::vec3& position, const glm::vec3& velocity, float scale, const glm::vec3& tint = glm::vec3(1.0f));
    void Update(float delta);

    const std::vector<Particle>& GetParticles() const { return m_Particles; }
    bool IsIdle() const { return m_Particles.empty() && m_Emitters.empty(); }

private:
    // A layer of an effect which still has particles to add.
    struct Emitter
    {
        const ParticleLayer* pLayer{ nullptr };
        glm::vec3 position{ 0.0f };
        glm::vec3 velocity{ 0.0f };
        float scale{ 1.0f };
        glm::vec3 tint{ 1.0f };
        float age{ 0.0f };
        uint32_t count{ 0 };
        uint32_t emitted{ 0 };
    };

    void EmitDue(Emitter& emitter);
    void Emit(const Emitter& emitter, float age);

    std::vector<Emitter> m_Emitters;
    std::vector<Particle> m_Particles;
};

} // namespace WingsOfSteel
