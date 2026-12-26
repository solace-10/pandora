#pragma once

#include <nlohmann/json.hpp>

#include "resources/resource.hpp"



namespace WingsOfSteel
{

namespace Json
{
using Data = nlohmann::json;
}

class ResourceDataStore : public Resource
{
public:
    ResourceDataStore();
    ~ResourceDataStore() override;

    void Load(const std::string& path) override;
    ResourceType GetResourceType() const override;

    const Json::Data& Data() const;

    // Replaces the data and writes it to disk, with sorted keys and every value on its own line.
    void Inject(const Json::Data& data);

    // Replaces the data in memory only, for callers which write the file themselves.
    void SetData(const Json::Data& data);

private:
    void LoadInternal(FileReadResult result, FileSharedPtr pFile);
    void Save();

    Json::Data m_Data;
};

inline void ResourceDataStore::SetData(const Json::Data& data)
{
    m_Data = data;
}

inline const Json::Data& ResourceDataStore::Data() const
{
    return m_Data;
}

} // namespace WingsOfSteel