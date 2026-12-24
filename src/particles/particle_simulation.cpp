#include "particles/particle_simulation.hpp"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include "core/random.hpp"

namespace WingsOfSteel
{

namespace
{

    // Keys are evenly spaced from the start to the end of a particle's life.
    template <typename T>
    T SampleKeys(const std::vector<T>& keys, float life)
    {
        const float position = life * static_cast<float>(keys.size() - 1);
        const size_t index = std::min(static_cast<size_t>(position), keys.size() - 1);
        const size_t nextIndex = std::min(index + 1, keys.size() - 1);
        const float blend = position - static_cast<float>(index);
        return keys[index] * (1.0f - blend) + keys[nextIndex] * blend;
    }

    glm::vec3 RandomDirection()
    {
        const float y = Random::Get(-1.0f, 1.0f);
        const float angle = Random::Get(glm::radians(360.0f));
        const float r = std::sqrt(1.0f - y * y);
        return glm::vec3(r * std::cos(angle), y, r * std::sin(angle));
    }

    void Age(Particle& particle, float delta)
    {
        particle.age += delta;
        particle.position += particle.velocity * delta;
        particle.velocity *= std::exp(-particle.pLayer->drag * delta);
        particle.rotation += particle.spin * delta;
    }

} // namespace

float Particle::GetCurrentSize() const
{
    return size * SampleKeys(pLayer->sizeOverLife, age / lifetime);
}

glm::vec4 Particle::GetCurrentColor() const
{
    return SampleKeys(pLayer->colorOverLife, age / lifetime) * glm::vec4(tint, 1.0f);
}

float Particle::GetCurrentFrame() const
{
    const float first = static_cast<float>(pLayer->firstFrame);
    return first + (static_cast<float>(pLayer->lastFrame) - first) * age / lifetime;
}

void ParticleSimulation::Spawn(const ParticleEffect& effect, const glm::vec3& position, const glm::vec3& velocity, float scale, const glm::vec3& tint)
{
    for (const ParticleLayer& layer : effect.layers)
    {
        const uint32_t count = static_cast<uint32_t>(std::lround(std::max(0.0f, layer.count.Pick())));
        if (count > 0)
        {
            m_Emitters.push_back({ .pLayer = &layer, .position = position, .velocity = velocity, .scale = scale, .tint = tint, .count = count });
            EmitDue(m_Emitters.back()); // So the effect shows from this frame, whichever order systems update in.
        }
    }
}

void ParticleSimulation::Update(float delta)
{
    for (size_t i = 0; i < m_Particles.size();)
    {
        Age(m_Particles[i], delta);
        if (m_Particles[i].age >= m_Particles[i].lifetime)
        {
            m_Particles[i] = m_Particles.back();
            m_Particles.pop_back();
        }
        else
        {
            i++;
        }
    }

    // After ageing, as a new particle is already given its age. This way a slow frame spreads an
    // effect out just as a fast one does.
    for (Emitter& emitter : m_Emitters)
    {
        emitter.age += delta;
        EmitDue(emitter);
    }
    std::erase_if(m_Emitters, [](const Emitter& emitter) { return emitter.emitted >= emitter.count; });
}

void ParticleSimulation::EmitDue(Emitter& emitter)
{
    const ParticleLayer& layer = *emitter.pLayer;
    while (emitter.emitted < emitter.count)
    {
        const float emissionTime = layer.delay + layer.duration * static_cast<float>(emitter.emitted) / static_cast<float>(emitter.count);
        if (emissionTime > emitter.age)
        {
            break;
        }
        Emit(emitter, emitter.age - emissionTime);
        emitter.emitted++;
    }
}

void ParticleSimulation::Emit(const Emitter& emitter, float age)
{
    if (m_Particles.size() >= kMaxParticles)
    {
        return;
    }

    const ParticleLayer& layer = *emitter.pLayer;
    const glm::vec3 direction = RandomDirection();

    Particle particle;
    particle.pLayer = &layer;
    particle.lifetime = layer.lifetime.Pick();
    particle.size = layer.size.Pick() * emitter.scale;
    particle.rotation = glm::radians(layer.rotation.Pick());
    particle.spin = glm::radians(layer.spin.Pick());
    particle.tint = emitter.tint;
    particle.velocity = emitter.velocity + direction * layer.speed.Pick() * emitter.scale;
    // The emitter keeps up with whatever spawned it. The cube root fills the sphere evenly.
    particle.position = emitter.position + emitter.velocity * (emitter.age - age) + direction * layer.radius * emitter.scale * std::cbrt(Random::Get(1.0f));

    Age(particle, age);
    if (particle.age < particle.lifetime)
    {
        m_Particles.push_back(particle);
    }
}

} // namespace WingsOfSteel
