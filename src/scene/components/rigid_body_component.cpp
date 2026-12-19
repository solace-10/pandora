#include <cassert>

#include <glm/gtc/type_ptr.hpp>

#include "core/serialization.hpp"
#include "pandora.hpp"
#include "physics/collision_shape.hpp"
#include "resources/resource_system.hpp"
#include "scene/components/rigid_body_component.hpp"

namespace WingsOfSteel
{

RigidBodyComponent::~RigidBodyComponent()
{
    if (m_pRigidBody)
    {
        m_pRigidBody->setUserPointer(nullptr);
    }
}

void RigidBodyComponent::Deserialize(const ResourceDataStore* pContext, const Json::Data& jsonData)
{
    m_MotionType = Json::DeserializeEnum<MotionType>(pContext, jsonData, "motion_type", MotionType::Dynamic);
    m_Mass = Json::DeserializeInteger(pContext, jsonData, "mass");
    m_LinearDamping = Json::DeserializeFloat(pContext, jsonData, "linear_damping");
    m_AngularDamping = Json::DeserializeFloat(pContext, jsonData, "angular_damping");
    m_LinearFactor = Json::DeserializeVec3(pContext, jsonData, "linear_factor");
    m_AngularFactor = Json::DeserializeVec3(pContext, jsonData, "angular_factor");

    assert((m_Mass > 0 && m_MotionType == MotionType::Dynamic) || (m_Mass == 0 && m_MotionType == MotionType::Static));

    CollisionComponent::DeserializeShape(pContext, jsonData, [this]() {
        BuildRigidBody();
    });
}

void RigidBodyComponent::CreateStatic(CollisionShapeSharedPtr pShape, const glm::mat4x4& worldTransform)
{
    m_pShape = pShape;
    m_MotionType = MotionType::Static;
    m_Mass = 0;
    m_WorldTransform = worldTransform;
    BuildRigidBody();
}

void RigidBodyComponent::CreateDynamic(CollisionShapeSharedPtr pShape, const glm::mat4x4& worldTransform, int32_t mass)
{
    assert(mass > 0);
    m_pShape = pShape;
    m_MotionType = MotionType::Dynamic;
    m_Mass = mass;
    m_WorldTransform = worldTransform;
    BuildRigidBody();
}

void RigidBodyComponent::UpdateMass(int32_t mass, const glm::vec3& centreOfMassShift)
{
    assert(mass > 0 && m_MotionType == MotionType::Dynamic);
    assert(m_pRigidBody != nullptr);
    m_Mass = mass;

    const btVector3 localShift(centreOfMassShift.x, centreOfMassShift.y, centreOfMassShift.z);
    const auto shiftOrigin = [&localShift](btTransform transform) {
        transform.setOrigin(transform * localShift);
        return transform;
    };

    // The new centre of mass was already moving around the old one if the body was turning.
    const btVector3 worldShift = m_pRigidBody->getWorldTransform().getBasis() * localShift;
    m_pRigidBody->setLinearVelocity(m_pRigidBody->getLinearVelocity() + m_pRigidBody->getAngularVelocity().cross(worldShift));
    m_pRigidBody->setInterpolationLinearVelocity(m_pRigidBody->getLinearVelocity());

    // The motion state and the interpolation transform can be a fraction of a step apart from the body.
    m_pRigidBody->setWorldTransform(shiftOrigin(m_pRigidBody->getWorldTransform()));
    m_pRigidBody->setInterpolationWorldTransform(shiftOrigin(m_pRigidBody->getInterpolationWorldTransform()));
    btTransform motionStateTransform;
    m_pMotionState->getWorldTransform(motionStateTransform);
    m_pMotionState->setWorldTransform(shiftOrigin(motionStateTransform));

    btVector3 localInertia(0.0f, 0.0f, 0.0f);
    m_pShape->GetBulletShape()->calculateLocalInertia(static_cast<btScalar>(m_Mass), localInertia);
    m_pRigidBody->setMassProps(static_cast<btScalar>(m_Mass), localInertia);
    m_pRigidBody->updateInertiaTensor();
    CalculateInvInertiaTensorWorld();
}

void RigidBodyComponent::BuildRigidBody()
{
    if (!m_pShape)
    {
        Log::Error() << "Rigid body can't be built without a shape.";
        return;
    }

    btTransform worldTransform;
    worldTransform.setFromOpenGLMatrix(glm::value_ptr(GetWorldTransform()));
    m_pMotionState = std::make_unique<btDefaultMotionState>(worldTransform);

    btCollisionShape* pCollisionShape = m_pShape->GetBulletShape();
    btVector3 localInertia(0.0f, 0.0f, 0.0f);
    if (m_MotionType == MotionType::Dynamic)
    {
        pCollisionShape->calculateLocalInertia(static_cast<btScalar>(m_Mass), localInertia);
    }

    btRigidBody::btRigidBodyConstructionInfo rbInfo(
        static_cast<btScalar>(m_Mass),
        m_pMotionState.get(),
        m_pShape->GetBulletShape(),
        localInertia);

    rbInfo.m_linearDamping = m_LinearDamping;
    rbInfo.m_angularDamping = m_AngularDamping;

    m_pRigidBody = std::make_unique<btRigidBody>(rbInfo);
    m_pRigidBody->setActivationState(DISABLE_DEACTIVATION);
    m_pRigidBody->setCollisionFlags(m_pRigidBody->getCollisionFlags() | btCollisionObject::CF_CUSTOM_MATERIAL_CALLBACK);
    m_pRigidBody->setLinearFactor(btVector3(m_LinearFactor.x, m_LinearFactor.y, m_LinearFactor.z));
    m_pRigidBody->setAngularFactor(btVector3(m_AngularFactor.x, m_AngularFactor.y, m_AngularFactor.z));
    m_pRigidBody->setUserPointer(this);

    CalculateInvInertiaTensorWorld();
}

glm::vec3 RigidBodyComponent::GetPosition() const
{
    if (m_pMotionState)
    {
        btTransform tr;
        m_pMotionState->getWorldTransform(tr);
        const btVector3& position = tr.getOrigin();
        return glm::vec3(position.x(), position.y(), position.z());
    }
    else
    {
        return glm::vec3(0.0f);
    }
}

glm::vec3 RigidBodyComponent::GetLinearVelocity() const
{
    if (m_pRigidBody)
    {
        const btVector3& linearVelocity = m_pRigidBody->getLinearVelocity();
        return glm::vec3(linearVelocity.x(), linearVelocity.y(), linearVelocity.z());
    }
    else
    {
        return glm::vec3(0.0f);
    }
}

glm::vec3 RigidBodyComponent::GetAngularVelocity() const
{
    if (m_pRigidBody)
    {
        const btVector3& angularVelocity = m_pRigidBody->getAngularVelocity();
        return glm::vec3(angularVelocity.x(), angularVelocity.y(), angularVelocity.z());
    }
    else
    {
        return glm::vec3(0.0f);
    }
}

void RigidBodyComponent::SetLinearDamping(float value)
{
    m_LinearDamping = value;
    m_pRigidBody->setDamping(m_LinearDamping, m_AngularDamping);
}

void RigidBodyComponent::SetAngularDamping(float value)
{
    m_AngularDamping = value;
    m_pRigidBody->setDamping(m_LinearDamping, m_AngularDamping);
}

glm::mat4x4 RigidBodyComponent::GetWorldTransform() const
{
    // It is possible for a component not to have a rigid body between component creation and
    // loading of the ResourceModel which will be used to generate the convex hull.
    // In that case, we return the transform the rigid body will have once it is created.
    if (m_pRigidBody && m_pMotionState)
    {
        btTransform tr;
        m_pMotionState->getWorldTransform(tr);

        float mat[16];
        tr.getOpenGLMatrix(mat);

        return glm::make_mat4x4(mat);
    }
    else
    {
        return m_WorldTransform.value_or(glm::mat4(1.0f));
    }
}

void RigidBodyComponent::SetWorldTransform(const glm::mat4x4& worldTransform)
{
    if (m_pRigidBody && m_pMotionState)
    {
        btTransform tr;
        tr.setFromOpenGLMatrix(glm::value_ptr(worldTransform));
        m_pRigidBody->setWorldTransform(tr);
        m_pMotionState->setWorldTransform(tr);
        m_pRigidBody->clearForces();
    }
    else
    {
        m_WorldTransform = worldTransform;
    }
}

void RigidBodyComponent::SetLinearVelocity(const glm::vec3& linearVelocity)
{
    m_pRigidBody->setLinearVelocity(btVector3(linearVelocity.x, linearVelocity.y, linearVelocity.z));
}

void RigidBodyComponent::SetAngularVelocity(const glm::vec3& angularVelocity)
{
    m_pRigidBody->setAngularVelocity(btVector3(angularVelocity.x, angularVelocity.y, angularVelocity.z));
}

void RigidBodyComponent::SetMotionType(MotionType motionType)
{
    int flags = m_pRigidBody->getCollisionFlags();
    if (motionType == MotionType::Static)
    {
        flags |= btCollisionObject::CF_STATIC_OBJECT;
    }
    else
    {
        flags &= ~btCollisionObject::CF_STATIC_OBJECT;
    }

    if (motionType == MotionType::Kinematic)
    {
        flags |= btCollisionObject::CF_KINEMATIC_OBJECT;
    }
    else
    {
        flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
    }

    m_pRigidBody->setCollisionFlags(flags);
    m_pRigidBody->activate(true);

    m_MotionType = motionType;
}

void RigidBodyComponent::ApplyAngularForce(const glm::vec3& force)
{
    m_pRigidBody->applyTorque(btVector3(force.x, force.y, force.z));
}

void RigidBodyComponent::ApplyLinearForce(const glm::vec3& force)
{
    m_pRigidBody->applyCentralForce(btVector3(force.x, force.y, force.z));
}

void RigidBodyComponent::SetLinearFactor(const glm::vec3& linearFactor)
{
    m_LinearFactor = linearFactor;
    m_pRigidBody->setLinearFactor(btVector3(linearFactor.x, linearFactor.y, linearFactor.z));
}

void RigidBodyComponent::SetAngularFactor(const glm::vec3& angularFactor)
{
    m_AngularFactor = angularFactor;
    m_pRigidBody->setAngularFactor(btVector3(angularFactor.x, angularFactor.y, angularFactor.z));
}

const glm::vec3 RigidBodyComponent::GetForwardVector() const
{
    const btVector3 dir = m_pRigidBody->getWorldTransform().getBasis()[0];
    return glm::vec3(dir[2], dir[1], dir[0]);
}

const glm::vec3 RigidBodyComponent::GetUpVector() const
{
    const btVector3 dir = m_pRigidBody->getWorldTransform().getBasis()[1];
    return glm::vec3(dir[2], dir[1], dir[0]);
}

const glm::vec3 RigidBodyComponent::GetRightVector() const
{
    const btVector3 dir = m_pRigidBody->getWorldTransform().getBasis()[2];
    return glm::vec3(dir[2], dir[1], dir[0]);
}

void RigidBodyComponent::SetOwner(EntitySharedPtr pOwner)
{
    assert(m_pRigidBody != nullptr);
    m_pOwner = pOwner;

    // We cannot set the RigidBody's user pointer to `this`, as components can get moved!
    m_pUserData = std::make_unique<EntityUserData>(pOwner);
    m_pRigidBody->setUserPointer(m_pUserData.get());
}

EntitySharedPtr RigidBodyComponent::GetEntityFromRigidBody(const btRigidBody* pRigidBody)
{
    if (!pRigidBody)
    {
        return nullptr;
    }

    EntityUserData* pUserData = static_cast<EntityUserData*>(pRigidBody->getUserPointer());
    if (!pUserData)
    {
        return nullptr;
    }

    return pUserData->entity.lock();
}

const glm::mat3x3& RigidBodyComponent::GetInvInertiaTensorWorld() const
{
    return m_InvInertiaTensorWorld;
}

void RigidBodyComponent::CalculateInvInertiaTensorWorld()
{
    // We need to transpose Bullet's matrix as bullet uses row major matrices while OpenGL uses
    // column major (note the [j][i] = [i][j]) but in practice this makes no difference for
    // this matrix, as it only has values on the diagonals.
    const btMatrix3x3& invInertiaTensorWorld = m_pRigidBody->getInvInertiaTensorWorld();
    for (int i = 0; i < 3; i++)
    {
        for (int j = 0; j < 3; j++)
        {
            m_InvInertiaTensorWorld[j][i] = invInertiaTensorWorld[i][j];
        }
    }
}

} // namespace WingsOfSteel
