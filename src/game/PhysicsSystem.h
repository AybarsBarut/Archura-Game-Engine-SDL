#pragma once

#include "../ecs/Entity.h"
#include "CollisionEvent.h"

#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace Archura {

class Scene;
class Entity;
struct BoxCollider;
struct RigidBody;
struct Transform;

class PhysicsSystem final {
public:
    struct StepProfile {
        double integrateMs = 0.0;
        double broadphaseMs = 0.0;
        double narrowphaseSolverMs = 0.0;
        double dispatchMs = 0.0;
        std::size_t proxyCount = 0;
        std::size_t pairCandidates = 0;
        std::size_t contactCount = 0;
    };
    struct CharacterMoveResult {
        glm::vec3 position{0.0f};
        glm::vec3 velocity{0.0f};
        bool grounded = false;
        bool hitCeiling = false;
    };
    struct QueryFilter {
        EntityHandle ignoredA{};
        EntityHandle ignoredB{};
        bool includeTriggers = false;
        std::uint32_t layerMask = 0xFFFFFFFFu;
    };
    struct ShapeCastHit {
        EntityHandle entity{};
        glm::vec3 point{0.0f};
        glm::vec3 normal{0.0f};
        float distance = 0.0f;
    };

    void Init(Scene* scene);
    void Update(float deltaTime);
    void Shutdown();
    void ResetRuntimeState() noexcept {
        m_Accumulator = 0.0;
        m_PreviousContacts.clear();
        m_StepContacts.clear();
        m_ExitContacts.clear();
        m_StayFlags.clear();
        m_Proxies.clear();
        m_LastStructureVersion = 0;
        m_HasSkippedInvalidProxy = false;
        m_RenderPoses.clear();
        m_LastStepProfile = {};
    }
    double GetAccumulator() const noexcept { return m_Accumulator; }
    void ResetRenderPoses() noexcept { m_RenderPoses.clear(); }
    std::size_t GetActiveContactCount() const noexcept { return m_PreviousContacts.size(); }
    StepProfile GetLastStepProfile() const noexcept { return m_LastStepProfile; }

    void SetGravity(const glm::vec3& gravity) noexcept;
    const glm::vec3& GetGravity() const noexcept { return m_Gravity; }
    void SetSimulating(bool enabled) noexcept {
        if (m_Simulating != enabled) m_RenderPoses.clear();
        m_Simulating = enabled;
    }
    bool IsSimulating() const noexcept { return m_Simulating; }
    void SetDebugDraw(bool enabled) noexcept { m_DebugDraw = enabled; }
    bool GetDebugDraw() const noexcept { return m_DebugDraw; }

    void SetFixedTimeStep(float seconds) noexcept;
    float GetFixedTimeStep() const noexcept { return m_FixedTimeStep; }
    void SetMaxSubsteps(std::uint32_t count) noexcept;

    void SetOnCollisionEnter(CollisionCallback cb) { m_OnEnter = std::move(cb); }
    void SetOnCollisionStay(CollisionCallback cb) { m_OnStay = std::move(cb); }
    void SetOnCollisionExit(CollisionCallback cb) { m_OnExit = std::move(cb); }

    bool ApplyImpulse(EntityHandle target, const glm::vec3& impulse, const glm::vec3& worldPoint);
    bool GetPullableBodyCenter(EntityHandle target, glm::vec3& center) const;
    bool PullBodyToward(EntityHandle target, const glm::vec3& worldTarget, float deltaTime);
    bool IsBoundTo(const Scene* scene) const noexcept {
        const auto source=m_SceneLifetime.lock();
        return source && *source==scene && m_Scene==scene;
    }
    // Presentation only; never writes interpolated poses into scene transforms.
    glm::mat4 GetRenderWorldTransform(const Entity& entity, float additionalSeconds = 0) const;

    bool Raycast(const glm::vec3& origin, const glm::vec3& direction,
                 float maxDistance, Entity** outEntity = nullptr,
                 glm::vec3* outHitPoint = nullptr) const;

    // Sweeps a sphere against scene box colliders (Minkowski-expanded AABBs).
    bool RaycastSphere(const glm::vec3& origin, const glm::vec3& direction,
                       float maxDistance, float sphereRadius,
                       Entity** outEntity = nullptr,
                       glm::vec3* outHitPoint = nullptr) const;

    // Authoritative continuous scene query. Projectile gameplay excludes its
    // own and owner handles and ignores triggers unless explicitly requested.
    bool SweepSphere(const glm::vec3& origin, const glm::vec3& displacement,
                     float sphereRadius, ShapeCastHit& outHit,
                     const QueryFilter& filter = {}) const;

    // Authoritative kinematic character query used by FPSController. Position
    // is the character AABB center; velocity is projected along hit planes.
    CharacterMoveResult MoveKinematicAABB(const glm::vec3& position,
                                          const glm::vec3& halfExtent,
                                          const glm::vec3& velocity,
                                          float deltaTime,
                                          EntityHandle ignored = {},
                                          bool pushDynamicBodies = false,
                                          float characterMass = 80.0f) const;

private:
    struct RenderPose { glm::vec3 position{0}, rotation{0}, scale{1}; };
    struct RenderPosePair {
        RenderPose previous, current;
        EntityHandle parent{};
        glm::mat4 parentWorld{1};
    };
    std::unordered_map<std::uint64_t, RenderPosePair> m_RenderPoses;
    std::weak_ptr<Scene*> m_SceneLifetime;
    void CaptureRenderPoses(bool beforeStep);
    struct AABB { glm::vec3 min{0.0f}; glm::vec3 max{0.0f}; };
    struct Proxy {
        EntityHandle handle{};
        Entity* entity = nullptr;
        BoxCollider* collider = nullptr;
        RigidBody* body = nullptr;
        Transform* transform = nullptr;
        AABB bounds{};
        float invMass = 0.0f;
        std::uint32_t layer = 1u;
        std::uint32_t mask = 0xFFFFFFFFu;
        bool trigger = false;
    };
    struct Pair {
        EntityHandle a{};
        EntityHandle b{};
        friend bool operator==(const Pair& lhs, const Pair& rhs) noexcept {
            return lhs.a == rhs.a && lhs.b == rhs.b;
        }
    };
    struct Contact {
        Pair pair{};
        glm::vec3 point{0.0f};
        glm::vec3 normal{0.0f};
        float penetration = 0.0f;
        bool trigger = false;
    };

    void Step(float deltaTime);
    void Integrate(float deltaTime);
    void DetectAndResolve();
    void DispatchEvents();
    void UpdateProxies();
    AABB WorldAABB(const Entity& entity, const BoxCollider& collider) const;
    static bool Overlap(const AABB& a, const AABB& b, Contact& contact);
    static bool RayAABB(const glm::vec3& origin, const glm::vec3& direction,
                        const AABB& box, float maxDistance, float& hitTime,
                        glm::vec3* hitNormal = nullptr);
    static bool SweepSphereAABB(const glm::vec3& origin,
                                const glm::vec3& direction,
                                float radius, const AABB& box,
                                float maxDistance, float& hitTime);
    static bool IsFinite(const glm::vec3& value) noexcept;
    static Pair CanonicalPair(EntityHandle a, EntityHandle b) noexcept;

    Scene* m_Scene = nullptr;
    glm::vec3 m_Gravity{0.0f, -9.81f, 0.0f};
    bool m_Simulating = true;
    bool m_DebugDraw = false;
    float m_FixedTimeStep = 1.0f / 60.0f;
    double m_Accumulator = 0.0;
    std::uint32_t m_MaxSubsteps = 8;
    bool m_Updating = false;
    std::vector<Proxy> m_Proxies;
    std::uint64_t m_LastStructureVersion = 0;
    bool m_HasSkippedInvalidProxy = false;
    std::vector<Contact> m_PreviousContacts;
    std::vector<Contact> m_StepContacts;
    std::vector<Contact> m_ExitContacts;
    std::vector<std::uint8_t> m_StayFlags;
    StepProfile m_LastStepProfile{};
    CollisionCallback m_OnEnter;
    CollisionCallback m_OnStay;
    CollisionCallback m_OnExit;
};

} // namespace Archura
