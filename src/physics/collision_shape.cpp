#include <algorithm>

#include <btBulletCollisionCommon.h>
#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
#include <glm/gtc/type_ptr.hpp>

#include "core/log.hpp"
#include "physics/collision_shape.hpp"

namespace WingsOfSteel
{

/////////////////////////////////////////////////////////////////////
// CollisionShape
/////////////////////////////////////////////////////////////////////

void CollisionShape::SetUserData(void* pUserData)
{
    m_pUserData = pUserData;
}

void* CollisionShape::GetUserData() const
{
    return m_pUserData;
}

/////////////////////////////////////////////////////////////////////
// CollisionShapeBox
/////////////////////////////////////////////////////////////////////

CollisionShapeBox::CollisionShapeBox(float width, float height, float depth)
{
    m_pShape = std::make_unique<btBoxShape>(btVector3(width / 2.0f, height / 2.0f, depth / 2.0f));
    m_pShape->setUserPointer(this);
}

/////////////////////////////////////////////////////////////////////
// CollisionShapeCompound
/////////////////////////////////////////////////////////////////////

CollisionShapeCompound::CollisionShapeCompound()
{
    m_pShape = std::make_unique<btCompoundShape>(true);
    m_pShape->setUserPointer(this);
    m_ChildShapes.reserve(4);
}

void CollisionShapeCompound::AddChildShape(CollisionShapeSharedPtr pShape, const glm::mat4x4& localTransform)
{
    btCompoundShape* pCompoundShape = static_cast<btCompoundShape*>(m_pShape.get());
    btTransform tr;
    tr.setFromOpenGLMatrix(glm::value_ptr(localTransform));
    pCompoundShape->addChildShape(tr, pShape->GetBulletShape());
    m_ChildShapes.push_back(std::pair<CollisionShapeSharedPtr, glm::mat4x4>(pShape, localTransform));
}

uint32_t CollisionShapeCompound::GetChildrenCount() const
{
    return static_cast<uint32_t>(m_ChildShapes.size());
}

// Removes the first instance of pShape from the CollisionShapeCompound's list of children.
void CollisionShapeCompound::RemoveChildShape(CollisionShapeSharedPtr pShape)
{
    const uint32_t numChildShapes = static_cast<uint32_t>(m_ChildShapes.size());
    for (uint32_t idx = 0; idx < numChildShapes; ++idx)
    {
        if (m_ChildShapes[idx].first == pShape)
        {
            RemoveChildShape(idx);
            break;
        }
    }
}

void CollisionShapeCompound::RemoveChildShape(uint32_t index)
{
    btCompoundShape* pCompoundShape = static_cast<btCompoundShape*>(m_pShape.get());
    pCompoundShape->removeChildShapeByIndex(index);

    // This needs to be a swap and pop to match Bullet's underlying implementation,
    // otherwise we end up with mismatched indices.
    std::swap(m_ChildShapes[index], m_ChildShapes[m_ChildShapes.size() - 1]);
    m_ChildShapes.pop_back();
}

CollisionShapeSharedPtr CollisionShapeCompound::GetChildShape(uint32_t index) const
{
    if (index >= m_ChildShapes.size())
    {
        Log::Error() << "Invalid access in CollisionShapeCompound::GetChildShape, accessing index " << index << " out of " << m_ChildShapes.size();
        return nullptr;
    }
    else
    {
        return m_ChildShapes[index].first;
    }
}

glm::mat4x4 CollisionShapeCompound::GetChildTransform(uint32_t index) const
{
    if (index >= m_ChildShapes.size())
    {
        Log::Error() << "Invalid access in CollisionShapeCompound::GetChildTransform, accessing index " << index << " out of " << m_ChildShapes.size();
        return glm::mat4x4(1.0f);
    }
    else
    {
        return m_ChildShapes[index].second;
    }
}

void CollisionShapeCompound::SetChildTransform(uint32_t index, const glm::mat4x4& localTransform)
{
    if (index >= m_ChildShapes.size())
    {
        Log::Error() << "Invalid access in CollisionShapeCompound::SetChildTransform, accessing index " << index << " out of " << m_ChildShapes.size();
        return;
    }

    btTransform tr;
    tr.setFromOpenGLMatrix(glm::value_ptr(localTransform));
    static_cast<btCompoundShape*>(m_pShape.get())->updateChildTransform(static_cast<int>(index), tr);
    m_ChildShapes[index].second = localTransform;
}

/////////////////////////////////////////////////////////////////////
// SphereShape
/////////////////////////////////////////////////////////////////////

CollisionShapeSphere::CollisionShapeSphere(float radius)
{
    m_pShape = std::make_unique<btSphereShape>(radius);
    m_pShape->setUserPointer(this);
}

/////////////////////////////////////////////////////////////////////
// ConvexHullShape
/////////////////////////////////////////////////////////////////////

CollisionShapeConvexHull::CollisionShapeConvexHull(const ConvexHullVertices& vertices)
{
    auto pConvexHullShape = std::make_unique<btConvexHullShape>(reinterpret_cast<const btScalar*>(vertices.data()), static_cast<int>(vertices.size()), static_cast<int>(sizeof(glm::vec3)));
    #if !defined(TARGET_PLATFORM_WEB)
    pConvexHullShape->optimizeConvexHull();
#endif
    pConvexHullShape->initializePolyhedralFeatures();
    pConvexHullShape->setUserPointer(this);
    m_pShape = std::move(pConvexHullShape);
}

/////////////////////////////////////////////////////////////////////
// CylinderShape
/////////////////////////////////////////////////////////////////////

CollisionShapeCylinder::CollisionShapeCylinder(Axis axis, float width, float height, float depth)
{
    btVector3 halfExtents(width / 2.0f, height / 2.0f, depth / 2.0f);
    if (axis == Axis::X)
    {
        m_pShape = std::make_unique<btCylinderShapeX>(halfExtents);
    }
    else if (axis == Axis::Y)
    {
        m_pShape = std::make_unique<btCylinderShape>(halfExtents);
    }
    else if (axis == Axis::Z)
    {
        m_pShape = std::make_unique<btCylinderShapeZ>(halfExtents);
    }
    m_pShape->setUserPointer(this);
}

/////////////////////////////////////////////////////////////////////
// CollisionShapeHeightfield
/////////////////////////////////////////////////////////////////////

CollisionShapeHeightfield::CollisionShapeHeightfield(uint32_t width, uint32_t length, std::vector<float> heights, float cellSize)
    : m_Heights(std::move(heights))
{
    if (m_Heights.size() != static_cast<size_t>(width) * length)
    {
        Log::Error() << "CollisionShapeHeightfield: heights buffer size (" << m_Heights.size() << ") does not match width * length (" << (width * length) << ").";
        m_Heights.resize(static_cast<size_t>(width) * length, 0.0f);
    }

    const auto [minIt, maxIt] = std::minmax_element(m_Heights.begin(), m_Heights.end());
    const float minHeight = m_Heights.empty() ? 0.0f : *minIt;
    const float maxHeight = m_Heights.empty() ? 0.0f : *maxIt;
    m_VerticalOffset = (minHeight + maxHeight) * 0.5f;

    // Height data is float, so the height scale is 1.0 (it only affects integer height types).
    // Up axis is Y (index 1), matching the visual mesh.
    auto pHeightfieldShape = std::make_unique<btHeightfieldTerrainShape>(
        static_cast<int>(width),
        static_cast<int>(length),
        m_Heights.data(),
        1.0f,
        minHeight,
        maxHeight,
        1,
        PHY_FLOAT,
        false);

    // Grid points are one unit apart in local space; scale them out to the cell size so the
    // collision surface spans the same extents as the rendered mesh. Y is left unscaled.
    pHeightfieldShape->setLocalScaling(btVector3(cellSize, 1.0f, cellSize));
    pHeightfieldShape->setUserPointer(this);
    m_pShape = std::move(pHeightfieldShape);
}

} // namespace WingsOfSteel