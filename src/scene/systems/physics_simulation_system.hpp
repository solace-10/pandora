#pragma once

#include <memory>
#include <optional>
#include <vector>

#include <glm/vec3.hpp>

#include "scene/systems/system.hpp"

#include "physics/physics_visualization.hpp"

class btCollisionDispatcher;
class btCollisionObject;
class btDefaultCollisionConfiguration;
struct btDbvtBroadphase;
class btSequentialImpulseConstraintSolver;
class btDiscreteDynamicsWorld;

namespace WingsOfSteel
{

DECLARE_SMART_PTR(Entity);
class RigidBodyComponent;

DECLARE_SMART_PTR(PhysicsSimulationSystem);
class PhysicsSimulationSystem : public System
{
public:
    PhysicsSimulationSystem();
    ~PhysicsSimulationSystem();

    // Bullet steps the world in substeps of this length; forces applied in a frame are held for all of them.
    static constexpr float kFixedTimeStep = 1.0f / 60.0f;

    void Initialize(Scene* pScene) override;
    void Update(float delta) override;

    void OnRigidBodyCreated(entt::registry& registry, entt::entity entity);
    void OnRigidBodyDestroyed(entt::registry& registry, entt::entity entity);

    void OnGhostComponentCreated(entt::registry& registry, entt::entity entity);
    void OnGhostComponentDestroyed(entt::registry& registry, entt::entity entity);

    PhysicsVisualization* GetVisualization() { return m_pPhysicsVisualization.get(); }

    struct RaycastResult
    {
        EntitySharedPtr pEntity;
        glm::vec3 position{0.0f};
        float fraction{0.0f}; // Fraction along the raycast's path at which the raycast collided. 
    };

    // Collision groups and masks combine the bits in btBroadphaseProxy::CollisionFilterGroups.
    static constexpr int kAllCollisionGroups = -1;

    // Raycasts only hit bodies whose group is in the mask.
    std::optional<RaycastResult> Raycast(const glm::vec3& from, const glm::vec3& to, int collisionMask = kAllCollisionGroups);
    std::vector<RaycastResult> RaycastAll(const glm::vec3& from, const glm::vec3& to, int collisionMask = kAllCollisionGroups);

    // Two bodies collide if each one's group is in the other's mask, so a mask of 0 collides with nothing,
    // raycasts included. By default, dynamic bodies are in DefaultFilter and collide with everything. Can
    // be called at any time, and again to change it.
    void SetCollisionFilter(EntitySharedPtr pEntity, int group, int mask);
    
    // Enable or disable collision between two specific entities
    void SetCollisionBetween(EntitySharedPtr pEntity1, EntitySharedPtr pEntity2, bool enable);

private:
    EntitySharedPtr CollisionObjectToEntity(const btCollisionObject* pCollisionObject);
    void AddToWorld(RigidBodyComponent& rigidBodyComponent);

    Scene* m_pScene{ nullptr };
    std::unique_ptr<btDefaultCollisionConfiguration> m_pCollisionConfiguration;
    std::unique_ptr<btCollisionDispatcher> m_pDispatcher;
    std::unique_ptr<btDbvtBroadphase> m_pBroadphase;
    std::unique_ptr<btSequentialImpulseConstraintSolver> m_pSolver;
    std::unique_ptr<btDiscreteDynamicsWorld> m_pWorld;
    PhysicsVisualizationUniquePtr m_pPhysicsVisualization;

    struct EntityToAdd
    {
        EntityToAdd(entt::entity _entity) : entity(_entity), added(false) {}

        entt::entity entity;
        bool added;
    };

    std::vector<EntityToAdd> m_EntitiesToAdd;
    std::vector<EntityToAdd> m_GhostEntitiesToAdd;
};

} // namespace WingsOfSteel
