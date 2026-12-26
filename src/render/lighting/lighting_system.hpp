#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "imgui/idebugui.hpp"
#include "render/rendersystem.hpp"
#include "scene/entity.hpp"

namespace WingsOfSteel
{

enum class Tonemapper : uint32_t
{
    Neutral,
    ACES,
    AgX
};

struct AmbientLight
{
    glm::vec3 Color{ 1.0f, 1.0f, 1.0f };
    float Intensity{ 1.0f };
};

// Ambient light as order 2 spherical harmonics: the 9 coefficients of the real SH basis, in the order
// l = 0, then l = 1 (y, z, x), then l = 2 (xy, yz, 3z^2 - 1, xz, x^2 - y^2). They are already convolved
// with the cosine lobe and divided by pi, so evaluated in a direction they give the light that a white
// Lambertian surface facing that way reflects.
using AmbientSH = std::array<glm::vec3, 9>;

struct DirectionalLight
{
    float Angle{ 0.0f };
    float Pitch{ 0.0f };
    glm::vec3 Direction{ 0.0f, 1.0f, 0.0f };
    glm::vec3 Color{ 1.0f, 1.0f, 1.0f };
    float Intensity{ 1.0f };
};

class LightingSystem : public IDebugUI
{
public:
    LightingSystem();
    ~LightingSystem();

    void DrawDebugUI() override;

    void Update();

    const AmbientLight& GetAmbientLight() const;
    const DirectionalLight& GetDirectionalLight() const;

    // Replaces the ambient color with light that varies with direction, such as a sky's. The
    // ambient intensity still scales it.
    void SetAmbientSH(const AmbientSH& ambientSH);
    void ClearAmbientSH();

    // What shaders receive: the SH set above, or the ambient color as a constant if there is none.
    AmbientSH GetAmbientSH() const;

    // In stops: the scene is scaled by 2^exposure before it is tonemapped.
    void SetExposure(float stops);
    float GetExposure() const;

    // How much of the blurred scene is mixed into it; 0 turns bloom off.
    void SetBloomStrength(float strength);
    float GetBloomStrength() const;

    // How much of the bleach bypass, a high-contrast and desaturated look, is mixed into the tonemapped
    // scene, from 0 to 1; 0 turns it off.
    void SetBleachBypass(float strength);
    float GetBleachBypass() const;

    void SetTonemapper(Tonemapper tonemapper);
    Tonemapper GetTonemapper() const;

    // World to the directional light's shadow map clip space.
    const glm::mat4& GetShadowViewProjection() const;

    // How far, in world units, shadow lookups are pushed off the surface along its normal.
    float GetShadowNormalOffset() const;

    // The radius of the sphere around the camera's target that the shadow map covers.
    // A larger one reaches further, but spreads the same texels over more ground.
    float GetShadowRadius() const;
    void SetShadowRadius(float value);
    static constexpr float kDefaultShadowRadius = 80.0f;

private:
    void DrawDebugGizmo();
    void UpdateShadowViewProjection();

    AmbientLight m_AmbientLight;
    EntityWeakPtr m_pAmbientLightEntity;
    std::optional<AmbientSH> m_AmbientSH;

    DirectionalLight m_DirectionalLight;
    EntityWeakPtr m_pDirectionalLightEntity;

    float m_Exposure{ 1.0f };
    float m_BloomStrength{ 0.2f };
    float m_BleachBypass{ 0.0f };
    Tonemapper m_Tonemapper{ Tonemapper::ACES };

    // The shadow map covers a sphere of this radius around the camera's target.
    float m_ShadowRadius{ kDefaultShadowRadius };
    float m_ShadowNormalOffsetTexels{ 1.5f };
    bool m_ShowShadowMap{ false };
    glm::mat4 m_ShadowViewProjection{ 1.0f };
};

} // namespace WingsOfSteel
