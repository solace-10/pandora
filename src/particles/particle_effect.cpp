#include "particles/particle_effect.hpp"

#include <algorithm>
#include <optional>

#include "core/log.hpp"
#include "core/random.hpp"

namespace WingsOfSteel
{

namespace
{

    std::string GetContextPath(const ResourceDataStore* pContext)
    {
        return pContext ? pContext->GetPath() : "<no context>";
    }

    ParticleRange DeserializeRange(const ResourceDataStore* pContext, const Json::Data& data, const std::string& key, std::optional<float> defaultValue = std::nullopt)
    {
        const auto it = data.find(key);
        if (it != data.cend() && it->is_array())
        {
            const glm::vec2 range = Json::DeserializeVec2(pContext, data, key);
            if (range.x > range.y)
            {
                Log::Error() << GetContextPath(pContext) << ": '" << key << "' has a minimum above its maximum.";
            }
            return { range.x, range.y };
        }

        const float value = Json::DeserializeFloat(pContext, data, key, defaultValue);
        return { value, value };
    }

    template <typename T>
    void DeserializeKeys(const ResourceDataStore* pContext, const Json::Data& data, const std::string& key, size_t components, std::vector<T>& keys)
    {
        const auto it = data.find(key);
        if (it == data.cend())
        {
            return;
        }

        const auto isValidKey = [components](const Json::Data& value) {
            return (components == 1) ? value.is_number() : (value.is_array() && value.size() == components && std::all_of(value.begin(), value.end(), [](const Json::Data& v) { return v.is_number(); }));
        };
        if (!it->is_array() || it->empty() || !std::all_of(it->begin(), it->end(), isValidKey))
        {
            Log::Error() << GetContextPath(pContext) << ": '" << key << "' must be an array of keys with " << components << " number(s) each.";
            return;
        }

        keys.clear();
        for (const Json::Data& value : *it)
        {
            if constexpr (std::is_same_v<T, float>)
            {
                keys.push_back(value.get<float>());
            }
            else
            {
                keys.emplace_back(value[0].get<float>(), value[1].get<float>(), value[2].get<float>(), value[3].get<float>());
            }
        }
    }

    ParticleLayer DeserializeLayer(const ResourceDataStore* pContext, const Json::Data& data)
    {
        ParticleLayer layer;
        layer.sheet = Json::DeserializeString(pContext, data, "sheet", "");
        if (!layer.sheet.empty())
        {
            const glm::vec2 grid = Json::DeserializeVec2(pContext, data, "sheet_grid", glm::vec2(1.0f));
            layer.columns = std::max(1u, static_cast<uint32_t>(std::max(grid.x, 1.0f)));
            layer.rows = std::max(1u, static_cast<uint32_t>(std::max(grid.y, 1.0f)));
            const uint32_t lastFrame = layer.columns * layer.rows - 1;
            const glm::vec2 frames = Json::DeserializeVec2(pContext, data, "sheet_frames", glm::vec2(0.0f, static_cast<float>(lastFrame)));
            if (frames.x < 0.0f || frames.x > frames.y || frames.y > static_cast<float>(lastFrame))
            {
                Log::Error() << GetContextPath(pContext) << ": 'sheet_frames' must be between 0 and " << lastFrame << ".";
            }
            layer.firstFrame = static_cast<uint32_t>(frames.x);
            layer.lastFrame = static_cast<uint32_t>(frames.y);
        }

        layer.blend = Json::DeserializeEnum<ParticleBlend>(pContext, data, "blend");
        layer.delay = Json::DeserializeFloat(pContext, data, "delay", 0.0f);
        layer.duration = Json::DeserializeFloat(pContext, data, "duration", 0.0f);
        layer.count = DeserializeRange(pContext, data, "count");
        layer.lifetime = DeserializeRange(pContext, data, "lifetime");
        layer.radius = Json::DeserializeFloat(pContext, data, "radius", 0.0f);
        layer.speed = DeserializeRange(pContext, data, "speed", 0.0f);
        layer.drag = Json::DeserializeFloat(pContext, data, "drag", 0.0f);
        layer.size = DeserializeRange(pContext, data, "size");
        layer.rotation = DeserializeRange(pContext, data, "rotation", 0.0f);
        layer.spin = DeserializeRange(pContext, data, "spin", 0.0f);
        layer.stretch = Json::DeserializeFloat(pContext, data, "stretch", 0.0f);
        DeserializeKeys(pContext, data, "size_over_life", 1, layer.sizeOverLife);
        DeserializeKeys(pContext, data, "color_over_life", 4, layer.colorOverLife);

        if (layer.lifetime.minimum <= 0.0f)
        {
            Log::Error() << GetContextPath(pContext) << ": 'lifetime' must be above 0.";
        }
        return layer;
    }

} // namespace

float ParticleRange::Pick() const
{
    return (minimum < maximum) ? Random::Get(minimum, maximum) : minimum;
}

ParticleEffect ParticleEffect::Deserialize(const ResourceDataStore* pContext, const Json::Data& data)
{
    ParticleEffect effect;
    const auto layersIt = data.find("layers");
    if (layersIt == data.cend() || !layersIt->is_array())
    {
        Log::Error() << GetContextPath(pContext) << ": a particle effect needs a 'layers' array.";
        return effect;
    }

    for (const Json::Data& layerData : *layersIt)
    {
        effect.layers.push_back(DeserializeLayer(pContext, layerData));
    }
    return effect;
}

} // namespace WingsOfSteel
