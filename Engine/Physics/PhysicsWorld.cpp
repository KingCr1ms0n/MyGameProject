#include "Physics/PhysicsWorld.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#pragma warning(push)
#pragma warning(disable: 4100 4127 4242 4244 4267 4324 4389 4456 4457 4701 4702 4996)
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#pragma warning(pop)

#include "Core/Logging/Log.h"
#include "Core/Math/MathUtils.h"
#include "Scene/Component/PhysicsComponent.h"
#include "Scene/Component/TransformComponent.h"

namespace Aether::Physics
{

namespace
{

using namespace Aether::Math;

constexpr uint32_t kLayerStatic = 0;
constexpr uint32_t kLayerDynamic = 1;
constexpr uint32_t kLayerSensor = 2;
constexpr uint32_t kNumLayers = 3;
constexpr uint32_t kMaxBodies = 4096;
constexpr uint32_t kMaxBodyPairs = 65536;
constexpr uint32_t kMaxContactConstraints = 16384;

std::atomic<int> g_joltInstanceCount{ 0 };

void JoltTrace(const char* format, ...)
{
    char buffer[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    AETHER_LOG_WARNING("Physics", "[Jolt] ", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool JoltAssertFailed(const char* expression, const char* message,
    const char* file, JPH::uint line)
{
    AETHER_LOG_ERROR("Physics", "[Jolt] Assertion failed: ", expression,
        " at ", file, ":", line,
        message ? " (message: " : "", message ? message : "", message ? ")" : "");
    return false; // Report through engine log instead of __debugbreak().
}
#endif

void AcquireJoltTypes()
{
    if (g_joltInstanceCount.fetch_add(1) == 0)
    {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        JPH::Trace = &JoltTrace;
#ifdef JPH_ENABLE_ASSERTS
        JPH::AssertFailed = &JoltAssertFailed;
#endif
    }
}

void ReleaseJoltTypes()
{
    if (g_joltInstanceCount.fetch_sub(1) == 1)
    {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

// Engine coordinates are left-handed Y-up; Jolt is right-handed Y-up.
// Mirroring Z gives J = S * A^T * S with S = diag(1, 1, -1, 1).
JPH::Vec3 ToJoltVec(const Vector3& v) noexcept
{
    return { v.X, v.Y, -v.Z };
}

Vector3 FromJoltVec(JPH::Vec3 v) noexcept
{
    return { v.GetX(), v.GetY(), -v.GetZ() };
}

JPH::Quat ToJoltQuat(const Matrix4x4& engineMatrix) noexcept
{
    JPH::Mat44 joltMatrix = JPH::Mat44::sIdentity();
    for (uint32_t r = 0; r < 4; ++r)
    {
        const float sr = r == 2 ? -1.0f : 1.0f;
        for (uint32_t c = 0; c < 4; ++c)
        {
            const float sc = c == 2 ? -1.0f : 1.0f;
            joltMatrix.GetColumn4(c)[r] = sr * sc * engineMatrix.At(c, r);
        }
    }
    return joltMatrix.GetQuaternion();
}

Matrix4x4 FromJoltQuat(JPH::Quat q) noexcept
{
    const JPH::Mat44 joltMatrix = JPH::Mat44::sRotation(q);
    Matrix4x4 result = Matrix4x4::Identity();
    for (uint32_t row = 0; row < 4; ++row)
    {
        const float sr = row == 2 ? -1.0f : 1.0f;
        for (uint32_t col = 0; col < 4; ++col)
        {
            const float sc = col == 2 ? -1.0f : 1.0f;
            result.At(row, col) = sr * sc * joltMatrix.GetColumn4(row)[col];
        }
    }
    return result;
}

class BroadPhaseLayers : public JPH::BroadPhaseLayerInterfaceTable
{
public:
    BroadPhaseLayers()
        : JPH::BroadPhaseLayerInterfaceTable(kNumLayers, kNumLayers)
    {
        for (uint32_t i = 0; i < kNumLayers; ++i)
        {
            MapObjectToBroadPhaseLayer(
                static_cast<JPH::ObjectLayer>(i),
                JPH::BroadPhaseLayer(static_cast<JPH::BroadPhaseLayer::Type>(i)));
        }
    }
};

class ObjectPairFilter : public JPH::ObjectLayerPairFilterTable
{
public:
    ObjectPairFilter() : JPH::ObjectLayerPairFilterTable(kNumLayers)
    {
        EnableCollision(
            static_cast<JPH::ObjectLayer>(kLayerStatic),
            static_cast<JPH::ObjectLayer>(kLayerDynamic));
        EnableCollision(
            static_cast<JPH::ObjectLayer>(kLayerDynamic),
            static_cast<JPH::ObjectLayer>(kLayerDynamic));
        EnableCollision(
            static_cast<JPH::ObjectLayer>(kLayerDynamic),
            static_cast<JPH::ObjectLayer>(kLayerSensor));
    }
};

struct StaticMeshTriangles
{
    std::vector<Vector3> Vertices;
    std::vector<uint32_t> Indices;
};

struct BodyState
{
    JPH::BodyID BodyId;
    Scene::EntityId Entity;
    Scene::PhysicsComponent::MotionType Motion = Scene::PhysicsComponent::MotionType::Static;
};

struct CharacterStateRecord
{
    std::unique_ptr<JPH::CharacterVirtual> Character;
    CharacterDesc Description;
};

class ContactHandler : public JPH::ContactListener
{
public:
    explicit ContactHandler(std::mutex& mutex, std::vector<PhysicsEvent>& queue,
        const std::unordered_map<uint32_t, Scene::EntityId>& bodyToEntity)
        : m_mutex(mutex), m_queue(queue), m_bodyToEntity(bodyToEntity) {}

    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2,
        const JPH::ContactManifold&, JPH::ContactSettings&) override
    {
        Push(PhysicsEventType::ContactAdded, body1, body2);
    }
    void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2,
        const JPH::ContactManifold&, JPH::ContactSettings&) override
    {
        Push(PhysicsEventType::ContactPersisted, body1, body2);
    }
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push_back({ PhysicsEventType::ContactRemoved,
            Scene::EntityId::Invalid(), Scene::EntityId::Invalid(), pair.GetBody1ID().GetIndex() });
    }

private:
    void Push(PhysicsEventType type, const JPH::Body& a, const JPH::Body& b)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        PhysicsEvent event;
        event.Type = type;
        event.BodyHandle = a.GetID().GetIndex();
        const auto itA = m_bodyToEntity.find(a.GetID().GetIndex());
        const auto itB = m_bodyToEntity.find(b.GetID().GetIndex());
        if (itA != m_bodyToEntity.end()) event.EntityA = itA->second;
        if (itB != m_bodyToEntity.end()) event.EntityB = itB->second;
        m_queue.push_back(event);
    }

    std::mutex& m_mutex;
    std::vector<PhysicsEvent>& m_queue;
    const std::unordered_map<uint32_t, Scene::EntityId>& m_bodyToEntity;
};

class ActivationHandler : public JPH::BodyActivationListener
{
public:
    ActivationHandler(std::mutex& mutex, std::vector<PhysicsEvent>& queue,
        const std::unordered_map<uint32_t, Scene::EntityId>& bodyToEntity)
        : m_mutex(mutex), m_queue(queue), m_bodyToEntity(bodyToEntity) {}

    void OnBodyActivated(const JPH::BodyID& id, JPH::uint64) override
    {
        Push(PhysicsEventType::BodyActivated, id);
    }
    void OnBodyDeactivated(const JPH::BodyID& id, JPH::uint64) override
    {
        Push(PhysicsEventType::BodyDeactivated, id);
    }

private:
    void Push(PhysicsEventType type, const JPH::BodyID& id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        PhysicsEvent event;
        event.Type = type;
        event.BodyHandle = id.GetIndex();
        const auto it = m_bodyToEntity.find(id.GetIndex());
        if (it != m_bodyToEntity.end()) event.EntityA = it->second;
        m_queue.push_back(event);
    }

    std::mutex& m_mutex;
    std::vector<PhysicsEvent>& m_queue;
    const std::unordered_map<uint32_t, Scene::EntityId>& m_bodyToEntity;
};

} // namespace

struct PhysicsWorld::Impl
{
    std::unique_ptr<JPH::TempAllocatorImpl> TempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> JobSystem;
    std::unique_ptr<BroadPhaseLayers> BroadPhaseLayerImpl;
    std::unique_ptr<ObjectPairFilter> PairFilter;
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable>
        ObjectVsBroadPhaseFilter;
    std::unique_ptr<JPH::PhysicsSystem> System;
    std::unique_ptr<ContactHandler> ContactListener;
    std::unique_ptr<ActivationHandler> ActivationListener;

    std::mutex EventMutex;
    std::vector<PhysicsEvent> Events;
    std::unordered_map<uint32_t, Scene::EntityId> BodyToEntity;
    std::unordered_map<uint32_t, BodyState> Bodies; // key = EntityId index
    std::unordered_map<uint32_t, StaticMeshTriangles> StaticMeshes;
    std::unordered_map<uint32_t, CharacterStateRecord> Characters; // key = CharacterHandle
    uint32_t NextCharacterHandle = 1;
    Vector3 Gravity{ 0.0f, -9.81f, 0.0f };
    bool Initialized = false;

    JPH::ShapeRefC CreateShape(const Scene::PhysicsComponent& component, uint32_t entityIndex)
    {
        using ShapeType = Scene::PhysicsComponent::ShapeType;
        switch (component.Shape)
        {
        case ShapeType::Sphere:
            return new JPH::SphereShape(std::max(component.Radius, 0.01f));
        case ShapeType::Capsule:
            return new JPH::CapsuleShape(
                std::max(component.HalfHeight, 0.01f), std::max(component.Radius, 0.01f));
        case ShapeType::Mesh:
        {
            const auto it = StaticMeshes.find(entityIndex);
            if (it != StaticMeshes.end() && !it->second.Vertices.empty())
            {
                JPH::TriangleList triangles;
                triangles.reserve(it->second.Indices.size() / 3);
                for (std::size_t i = 0; i + 2 < it->second.Indices.size(); i += 3)
                {
                    const auto& a = it->second.Vertices[it->second.Indices[i]];
                    const auto& b = it->second.Vertices[it->second.Indices[i + 1]];
                    const auto& c = it->second.Vertices[it->second.Indices[i + 2]];
                    triangles.push_back(JPH::Triangle(
                        ToJoltVec(a), ToJoltVec(b), ToJoltVec(c)));
                }
                if (!triangles.empty())
                {
                    JPH::MeshShapeSettings settings(triangles);
                    return settings.Create().Get();
                }
            }
            return new JPH::BoxShape(JPH::Vec3(
                std::max(component.HalfExtents.X, 0.01f),
                std::max(component.HalfExtents.Y, 0.01f),
                std::max(component.HalfExtents.Z, 0.01f)));
        }
        case ShapeType::Box:
        default:
            return new JPH::BoxShape(JPH::Vec3(
                std::max(component.HalfExtents.X, 0.01f),
                std::max(component.HalfExtents.Y, 0.01f),
                std::max(component.HalfExtents.Z, 0.01f)));
        }
    }
};

PhysicsWorld::PhysicsWorld() : m_impl(std::make_unique<Impl>()) {}

PhysicsWorld::~PhysicsWorld()
{
    Shutdown();
}

bool PhysicsWorld::Initialize()
{
    Shutdown();
    AcquireJoltTypes();

    m_impl->TempAllocator = std::make_unique<JPH::TempAllocatorImpl>(64 * 1024 * 1024);
    const uint32_t threads = std::max(1u, std::thread::hardware_concurrency() > 1
        ? std::thread::hardware_concurrency() - 1 : 1u);
    m_impl->JobSystem = std::make_unique<JPH::JobSystemThreadPool>(
        JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(threads));
    m_impl->BroadPhaseLayerImpl = std::make_unique<BroadPhaseLayers>();
    m_impl->PairFilter = std::make_unique<ObjectPairFilter>();
    m_impl->ObjectVsBroadPhaseFilter =
        std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
            *m_impl->BroadPhaseLayerImpl, kNumLayers, *m_impl->PairFilter, kNumLayers);
    m_impl->System = std::make_unique<JPH::PhysicsSystem>();
    m_impl->System->Init(
        kMaxBodies, 0, kMaxBodyPairs, kMaxContactConstraints,
        *m_impl->BroadPhaseLayerImpl,
        *m_impl->ObjectVsBroadPhaseFilter,
        *m_impl->PairFilter);
    m_impl->System->SetGravity(ToJoltVec(m_impl->Gravity));

    m_impl->ContactListener = std::make_unique<ContactHandler>(
        m_impl->EventMutex, m_impl->Events, m_impl->BodyToEntity);
    m_impl->ActivationListener = std::make_unique<ActivationHandler>(
        m_impl->EventMutex, m_impl->Events, m_impl->BodyToEntity);
    m_impl->System->SetContactListener(m_impl->ContactListener.get());
    m_impl->System->SetBodyActivationListener(m_impl->ActivationListener.get());
    m_impl->Initialized = true;
    AETHER_LOG_INFO("Physics", "Jolt Physics initialized (", kMaxBodies, " max bodies, ",
        threads, " worker threads)");
    return true;
}

void PhysicsWorld::Shutdown()
{
    if (m_impl->Initialized)
    {
        // CharacterVirtual holds a pointer to PhysicsSystem, so destroy it first.
        m_impl->Characters.clear();
        JPH::BodyInterface& bodyInterface = m_impl->System->GetBodyInterface();
        for (const auto& [entityIndex, state] : m_impl->Bodies)
        {
            (void)entityIndex;
            if (!state.BodyId.IsInvalid())
            {
                bodyInterface.RemoveBody(state.BodyId);
                bodyInterface.DestroyBody(state.BodyId);
            }
        }
        m_impl->Bodies.clear();
        m_impl->BodyToEntity.clear();
        m_impl->System->SetContactListener(nullptr);
        m_impl->System->SetBodyActivationListener(nullptr);
        m_impl->System.reset();
        m_impl->ActivationListener.reset();
        m_impl->ContactListener.reset();
        m_impl->ObjectVsBroadPhaseFilter.reset();
        m_impl->PairFilter.reset();
        m_impl->BroadPhaseLayerImpl.reset();
        m_impl->JobSystem.reset();
        m_impl->TempAllocator.reset();
        {
            std::lock_guard<std::mutex> lock(m_impl->EventMutex);
            m_impl->Events.clear();
        }
        m_impl->Initialized = false;
        ReleaseJoltTypes();
    }
    m_impl->StaticMeshes.clear();
}

bool PhysicsWorld::IsInitialized() const noexcept
{
    return m_impl->Initialized;
}

void PhysicsWorld::SetGravity(const Vector3& gravity)
{
    m_impl->Gravity = gravity;
    if (m_impl->Initialized)
    {
        m_impl->System->SetGravity(ToJoltVec(gravity));
    }
}

const Vector3& PhysicsWorld::GetGravity() const noexcept
{
    return m_impl->Gravity;
}

void PhysicsWorld::RegisterStaticMesh(
    Scene::EntityId id,
    const std::vector<Vector3>& vertices,
    const std::vector<uint32_t>& indices)
{
    m_impl->StaticMeshes[id.GetIndex()] = { vertices, indices };
}

bool PhysicsWorld::SyncWorld(Scene::World& world)
{
    if (!m_impl->Initialized)
    {
        return false;
    }
    world.UpdateTransforms();
    JPH::BodyInterface& bodies = m_impl->System->GetBodyInterface();

    // Remove bodies whose entities were destroyed or had physics disabled.
    for (auto it = m_impl->Bodies.begin(); it != m_impl->Bodies.end();)
    {
        bool keep = false;
        for (Scene::EntityId alive : world.GetEntityIds())
        {
            if (alive.GetIndex() == it->first)
            {
                const auto* component = world.GetComponent<Scene::PhysicsComponent>(alive);
                keep = component != nullptr && component->Enabled;
                break;
            }
        }
        if (!keep)
        {
            if (!it->second.BodyId.IsInvalid())
            {
                bodies.RemoveBody(it->second.BodyId);
                bodies.DestroyBody(it->second.BodyId);
            }
            m_impl->BodyToEntity.erase(it->second.BodyId.GetIndex());
            it = m_impl->Bodies.erase(it);
        }
        else
        {
            ++it;
        }
    }

    world.ForEachComponent<Scene::PhysicsComponent>(
        [&](Scene::EntityId id, const Scene::PhysicsComponent& component)
    {
        if (!component.Enabled) return;
        const uint32_t slot = id.GetIndex();
        const auto* transform = world.GetComponent<Scene::TransformComponent>(id);
        const Matrix4x4& worldMatrix = transform ? transform->WorldMatrix
                                                 : Matrix4x4::Identity();
        if (m_impl->Bodies.find(slot) != m_impl->Bodies.end())
        {
            return; // Existing body: dynamic transforms are simulated by Jolt.
        }
        const uint32_t layer = component.IsSensor
            ? kLayerSensor : std::min(component.Layer, kLayerDynamic);
        const JPH::EMotionType motion = component.Motion == Scene::PhysicsComponent::MotionType::Dynamic
            ? JPH::EMotionType::Dynamic
            : (component.Motion == Scene::PhysicsComponent::MotionType::Kinematic
                ? JPH::EMotionType::Kinematic : JPH::EMotionType::Static);

        JPH::BodyCreationSettings settings(
            m_impl->CreateShape(component, slot),
            ToJoltVec({ worldMatrix.At(3, 0), worldMatrix.At(3, 1), worldMatrix.At(3, 2) }),
            ToJoltQuat(worldMatrix),
            motion,
            static_cast<JPH::ObjectLayer>(layer));
        settings.mIsSensor = component.IsSensor;
        settings.mFriction = component.Friction;
        settings.mRestitution = component.Restitution;
        if (motion == JPH::EMotionType::Dynamic && component.Mass > 0.0f)
        {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateMassAndInertia;
            settings.mMassPropertiesOverride.mMass = component.Mass;
        }
        const JPH::BodyID bodyId = bodies.CreateAndAddBody(
            settings, JPH::EActivation::Activate);
        if (bodyId.IsInvalid())
        {
            AETHER_LOG_ERROR("Physics", "Failed to create Jolt body for entity slot ", slot);
            return;
        }
        m_impl->Bodies.emplace(slot, BodyState{
            bodyId, id, component.Motion });
        m_impl->BodyToEntity.emplace(bodyId.GetIndex(), id);
    });
    return true;
}

void PhysicsWorld::Step(float deltaTime, Scene::World& world)
{
    if (!m_impl->Initialized || deltaTime <= 0.0f)
    {
        return;
    }
    m_impl->System->Update(
        std::min(deltaTime, 0.1f), 1,
        m_impl->TempAllocator.get(), m_impl->JobSystem.get());

    const JPH::BodyInterface& bodies = m_impl->System->GetBodyInterface();
    for (const auto& [slot, state] : m_impl->Bodies)
    {
        if (state.Motion != Scene::PhysicsComponent::MotionType::Dynamic)
        {
            continue;
        }
        Scene::EntityId entity = state.Entity;
        for (Scene::EntityId alive : world.GetEntityIds())
        {
            if (alive.GetIndex() == slot)
            {
                entity = alive;
                break;
            }
        }
        auto* transform = world.GetComponent<Scene::TransformComponent>(entity);
        if (!transform) continue;
        const JPH::RVec3 pos = bodies.GetPosition(state.BodyId);
        const JPH::Quat rot = bodies.GetRotation(state.BodyId);
        const Vector3 simulatedPos{
            static_cast<float>(pos.GetX()),
            static_cast<float>(pos.GetY()),
            static_cast<float>(-pos.GetZ())
        };
        Matrix4x4 matrix = FromJoltQuat(rot);
        matrix.At(3, 0) = simulatedPos.X;
        matrix.At(3, 1) = simulatedPos.Y;
        matrix.At(3, 2) = simulatedPos.Z;
        transform->Position = simulatedPos;
        transform->UseCustomLocalMatrix = true;
        transform->CustomLocalMatrix = matrix;
        transform->RefreshLocal();
    }
    world.UpdateTransforms();
}

std::vector<PhysicsEvent> PhysicsWorld::PollEvents()
{
    std::lock_guard<std::mutex> lock(m_impl->EventMutex);
    std::vector<PhysicsEvent> result;
    result.swap(m_impl->Events);
    return result;
}

bool PhysicsWorld::RayCast(
    const Vector3& origin, const Vector3& direction,
    float maxDistance, RayCastHit& out) const
{
    if (!m_impl->Initialized || maxDistance <= 0.0f || direction.LengthSquared() <= 1e-8f)
    {
        return false;
    }
    const Vector3 dir = direction.Normalize();
    const JPH::RRayCast ray(
        JPH::RVec3(ToJoltVec(origin)), ToJoltVec(dir) * maxDistance);
    JPH::RayCastResult result;
    if (!m_impl->System->GetNarrowPhaseQuery().CastRay(ray, result) ||
        result.mFraction > 1.0f)
    {
        return false;
    }
    const auto it = m_impl->BodyToEntity.find(result.mBodyID.GetIndex());
    out.Entity = it == m_impl->BodyToEntity.end()
        ? Scene::EntityId::Invalid() : it->second;
    out.Distance = result.mFraction * maxDistance;
    out.Position = origin + dir * out.Distance;
    out.Normal = -dir;
    return true;
}

bool PhysicsWorld::ApplyImpulse(Scene::EntityId id, const Vector3& impulse)
{
    if (!m_impl->Initialized) return false;
    const auto it = m_impl->Bodies.find(id.GetIndex());
    if (it == m_impl->Bodies.end() ||
        it->second.Motion != Scene::PhysicsComponent::MotionType::Dynamic)
    {
        return false;
    }
    m_impl->System->GetBodyInterface().AddImpulse(it->second.BodyId, ToJoltVec(impulse));
    return true;
}

std::size_t PhysicsWorld::GetBodyCount() const noexcept
{
    return m_impl->Initialized ? m_impl->Bodies.size() : 0;
}

CharacterHandle PhysicsWorld::CreateCharacter(const CharacterDesc& desc)
{
    if (!m_impl->Initialized)
    {
        return 0;
    }
    const float radius = std::max(desc.Radius, 0.05f);
    const float halfHeight = std::max(desc.HalfHeight, 0.1f);
    const float footOffset = halfHeight + radius;

    JPH::CharacterVirtualSettings settings;
    settings.mShape = JPH::RotatedTranslatedShapeSettings(
        JPH::Vec3(0.0f, footOffset, 0.0f), JPH::Quat::sIdentity(),
        new JPH::CapsuleShape(halfHeight, radius)).Create().Get();
    settings.mMass = std::max(desc.Mass, 1.0f);
    settings.mMaxSlopeAngle = JPH::DegreesToRadians(
        std::clamp(desc.MaxSlopeDegrees, 0.0f, 89.0f));
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -radius);

    auto character = std::make_unique<JPH::CharacterVirtual>(
        &settings, ToJoltVec(desc.Position), JPH::Quat::sIdentity(), 0,
        m_impl->System.get());
    character->RefreshContacts(
        m_impl->System->GetDefaultBroadPhaseLayerFilter(kLayerDynamic),
        m_impl->System->GetDefaultLayerFilter(kLayerDynamic),
        { }, { }, *m_impl->TempAllocator);

    const CharacterHandle handle = m_impl->NextCharacterHandle++;
    CharacterDesc stored = desc;
    stored.Radius = radius;
    stored.HalfHeight = halfHeight;
    m_impl->Characters.emplace(handle, CharacterStateRecord{
        std::move(character), std::move(stored) });
    return handle;
}

void PhysicsWorld::DestroyCharacter(CharacterHandle handle) noexcept
{
    m_impl->Characters.erase(handle);
}

bool PhysicsWorld::IsCharacterValid(CharacterHandle handle) const noexcept
{
    return handle != 0 && m_impl->Characters.find(handle) != m_impl->Characters.end();
}

bool PhysicsWorld::SetCharacterPosition(CharacterHandle handle, const Vector3& feetPosition)
{
    const auto it = m_impl->Characters.find(handle);
    if (it == m_impl->Characters.end() || !m_impl->Initialized)
    {
        return false;
    }
    it->second.Character->SetPosition(ToJoltVec(feetPosition));
    it->second.Character->RefreshContacts(
        m_impl->System->GetDefaultBroadPhaseLayerFilter(kLayerDynamic),
        m_impl->System->GetDefaultLayerFilter(kLayerDynamic),
        { }, { }, *m_impl->TempAllocator);
    return true;
}

bool PhysicsWorld::SetCharacterVelocity(CharacterHandle handle, const Vector3& velocity)
{
    const auto it = m_impl->Characters.find(handle);
    if (it == m_impl->Characters.end())
    {
        return false;
    }
    it->second.Character->SetLinearVelocity(ToJoltVec(velocity));
    return true;
}

bool PhysicsWorld::UpdateCharacter(
    CharacterHandle handle, float deltaTime, const Vector3& gravity)
{
    const auto it = m_impl->Characters.find(handle);
    if (it == m_impl->Characters.end() || !m_impl->Initialized || deltaTime <= 0.0f)
    {
        return false;
    }
    JPH::CharacterVirtual::ExtendedUpdateSettings settings;
    settings.mWalkStairsStepUp = JPH::Vec3(
        0.0f, std::max(it->second.Description.MaxStepHeight, 0.0f), 0.0f);
    settings.mStickToFloorStepDown = JPH::Vec3(
        0.0f, -std::max(it->second.Description.StickToFloorDistance, 0.0f), 0.0f);
    it->second.Character->ExtendedUpdate(
        deltaTime, ToJoltVec(gravity), settings,
        m_impl->System->GetDefaultBroadPhaseLayerFilter(kLayerDynamic),
        m_impl->System->GetDefaultLayerFilter(kLayerDynamic),
        { }, { }, *m_impl->TempAllocator);
    return true;
}

CharacterState PhysicsWorld::GetCharacterState(CharacterHandle handle) const
{
    CharacterState result;
    const auto it = m_impl->Characters.find(handle);
    if (it == m_impl->Characters.end())
    {
        return result;
    }
    const JPH::CharacterVirtual& character = *it->second.Character;
    result.Position = FromJoltVec(character.GetPosition());
    result.Velocity = FromJoltVec(character.GetLinearVelocity());
    result.GroundNormal = FromJoltVec(character.GetGroundNormal()).Normalize();
    const JPH::CharacterBase::EGroundState groundState = character.GetGroundState();
    result.Grounded = groundState == JPH::CharacterBase::EGroundState::OnGround;
    result.OnSteepGround = groundState == JPH::CharacterBase::EGroundState::OnSteepGround;
    result.SlopeDegrees = std::acos(Math::Clamp(result.GroundNormal.Y, -1.0f, 1.0f)) *
        (180.0f / Math::kPi);
    return result;
}

std::size_t PhysicsWorld::GetCharacterCount() const noexcept
{
    return m_impl->Initialized ? m_impl->Characters.size() : 0;
}

} // namespace Aether::Physics
