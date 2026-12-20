#pragma once

#include <optional>
#include <string>

#include <btBulletCollisionCommon.h>
#include <btBulletDynamicsCommon.h>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "core/smart_ptr.hpp"
#include "collision_component.hpp"
#include "component_factory.hpp"
#include "scene/entity.hpp"
#include "resources/resource_model.hpp"

class btRigidBody;
class btMotionState;

namespace WingsOfSteel
{

// Safe wrapper for storing Entity weak_ptr in Bullet's void* user pointer
struct EntityUserData
{
    EntityWeakPtr entity;
    
    EntityUserData(EntityWeakPtr pEntity) : entity(pEntity) {}
};

enum class MotionType
{
    Static,
    Dynamic,
    Kinematic
};

REGISTER_COMPONENT(RigidBodyComponent, "rigid_body")
class RigidBodyComponent : public CollisionComponent
{
public:
    friend class PhysicsSimulationSystem; // For the collision filter, which belongs to the body's place in its world.

    RigidBodyComponent() = default;
    ~RigidBodyComponent();

    btRigidBody* GetBulletRigidBody() { return m_pRigidBody.get(); }
    const btRigidBody* GetBulletRigidBody() const { return m_pRigidBody.get(); }
    glm::mat4x4 GetWorldTransform() const;
    glm::vec3 GetPosition() const;
    glm::vec3 GetLinearVelocity() const;
    glm::vec3 GetAngularVelocity() const;
    const glm::mat3x3& GetInvInertiaTensorWorld() const;
    MotionType GetMotionType() const;
    int GetMass() const;
    const glm::vec3& GetCentreOfMass() const;
    void SetLinearDamping(float value);
    float GetLinearDamping() const;
    void SetAngularDamping(float value);
    float GetAngularDamping() const;

    void SetWorldTransform(const glm::mat4x4& worldTransform);
    void SetLinearVelocity(const glm::vec3& linearVelocity);
    void SetAngularVelocity(const glm::vec3& angularVelocity);
    void SetMotionType(MotionType motionType);

    void ApplyAngularForce(const glm::vec3& force);
    void ApplyLinearForce(const glm::vec3& force);

    void SetLinearFactor(const glm::vec3& linearFactor);
    const glm::vec3& GetLinearFactor() const;
    void SetAngularFactor(const glm::vec3& angularFactor);
    const glm::vec3& GetAngularFactor() const;

    const glm::vec3 GetForwardVector() const;
    const glm::vec3 GetUpVector() const;
    const glm::vec3 GetRightVector() const;

    void Deserialize(const ResourceDataStore* pContext, const Json::Data& jsonData) override;

    // Builds a static (mass 0) rigid body from a programmatically created collision shape,
    // for content that isn't loaded from a prefab (e.g. the procedurally generated landscape).
    void CreateStatic(CollisionShapeSharedPtr pShape, const glm::mat4x4& worldTransform);

    // Builds a dynamic rigid body from a programmatically created collision shape (e.g. a ship assembled
    // from parts at runtime). The shape's origin is the body's centre of mass, so offset its children
    // accordingly. Damping and linear / angular factors can be set afterwards.
    void CreateDynamic(CollisionShapeSharedPtr pShape, const glm::mat4x4& worldTransform, int32_t mass);

    // Updates a dynamic body after its shape's children have changed (e.g. a ship which lost a part).
    // centreOfMassShift is how far the centre of mass moved, in the body's local space: the body's origin
    // moves there, so the caller must move the shape's children by the opposite amount first.
    void UpdateMass(int32_t mass, const glm::vec3& centreOfMassShift);

    void SetOwner(EntitySharedPtr pOwner);
    EntityWeakPtr GetOwner() { return m_pOwner; }
    
    // Static utility function to safely get Entity from rigid body user pointer
    static EntitySharedPtr GetEntityFromRigidBody(const btRigidBody* pRigidBody);

private:
    void BuildRigidBody();
    void CalculateInvInertiaTensorWorld();

    std::unique_ptr<btRigidBody> m_pRigidBody;
    std::unique_ptr<btMotionState> m_pMotionState;
    MotionType m_MotionType{ MotionType::Dynamic };
    int32_t m_Mass{ 1 };
    float m_LinearDamping{ 0.0f };
    float m_AngularDamping{ 0.0f };
    glm::vec3 m_CentreOfMass{ 0.0f, 0.0f, 0.0f };
    glm::vec3 m_LinearFactor{ 1.0f, 1.0f, 1.0f };
    glm::vec3 m_AngularFactor{ 1.0f, 1.0f, 1.0f };
    glm::mat3x3 m_InvInertiaTensorWorld{ 1.0f };
    std::unique_ptr<EntityUserData> m_pUserData;

    struct CollisionFilter
    {
        int group;
        int mask;
    };
    std::optional<CollisionFilter> m_CollisionFilter; // Without one, Bullet picks a group from the motion type.
};

} // namespace WingsOfSteel
