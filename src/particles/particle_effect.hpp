#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/vec4.hpp>

#include "core/serialization.hpp"

namespace WingsOfSteel
{

enum class ParticleBlend
{
    Alpha, // Sorted back to front, and drawn behind every additive particle.
    Additive
};

// Each particle picks its own value. In JSON, either a number or [minimum, maximum].
struct ParticleRange
{
    float minimum{ 0.0f };
    float maximum{ 0.0f };

    float Pick() const;
};

// One kind of particle in an effect, such as its sparks or its smoke.
struct ParticleLayer
{
    // An image sequence played once over each particle's life, left to right and top to bottom.
    // Without one, particles are soft round dots.
    std::string sheet;
    uint32_t columns{ 1 };
    uint32_t rows{ 1 };
    uint32_t firstFrame{ 0 };
    uint32_t lastFrame{ 0 };
    uint32_t sheetIndex{ 0 }; // Filled in by the ParticleSystem.

    ParticleBlend blend{ ParticleBlend::Alpha };
    float delay{ 0.0f }; // Seconds from the start of the effect to the first particle.
    float duration{ 0.0f }; // Seconds over which the particles are spread out. 0 is a burst.
    ParticleRange count;
    ParticleRange lifetime;
    float radius{ 0.0f }; // Particles start inside a sphere of this size, moving away from its centre.
    ParticleRange speed;
    float drag{ 0.0f }; // Fraction of its velocity a particle loses per second, continuously.
    ParticleRange size; // Width in world units.
    ParticleRange rotation; // Initial angle, in degrees.
    ParticleRange spin; // Degrees per second.
    float stretch{ 0.0f }; // Lengthens particles along their path by this many seconds of movement.

    // Evenly spaced keys over a particle's life. The color is linear and multiplies the sheet's, and
    // above 1 it blooms.
    std::vector<float> sizeOverLife{ 1.0f };
    std::vector<glm::vec4> colorOverLife{ glm::vec4(1.0f) };
};

// What an effect file (see ParticleSystem) contains: {"layers": [...]}, with the keys in Deserialize().
struct ParticleEffect
{
    std::vector<ParticleLayer> layers;

    static ParticleEffect Deserialize(const ResourceDataStore* pContext, const Json::Data& data);
};

} // namespace WingsOfSteel
