#include "PhysicsSystem.h"

#include "../ecs/Component.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>

namespace Archura {
namespace {
constexpr float kEpsilon = 1.0e-6f;
constexpr float kPositionSlop = 1.0e-3f;
constexpr float kCorrectionPercent = 0.8f;
constexpr float kCharacterSkin = 1.0e-3f;
constexpr float kMinWalkableNormalY = 0.6427876f; // cos(50 degrees)

struct ConvexPlane {
    glm::vec3 normal{0.0f}; // outward-facing, normalized
    float distance = 0.0f; // dot(normal, point) <= distance is solid
};

bool WorldSphere(const Entity& entity, const BoxCollider& collider, glm::vec3& center, float& radius) {
    const auto world = entity.GetWorldTransform();
    center = glm::vec3(world*glm::vec4(collider.center, 1));
    radius = collider.radius*std::max({glm::length(glm::vec3(world[0])),
        glm::length(glm::vec3(world[1])), glm::length(glm::vec3(world[2]))});
    return std::isfinite(center.x) && std::isfinite(center.y) && std::isfinite(center.z) &&
           std::isfinite(radius) && radius > kEpsilon;
}

bool RaySphere(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& center,
               float radius, float maximum, float& time, glm::vec3& normal) {
    const auto offset = origin-center;
    const float c = glm::dot(offset,offset)-radius*radius;
    time = 0;
    if (c > 0) {
        const float b = glm::dot(offset,direction), discriminant = b*b-c;
        if (b > 0 || discriminant < 0) return false;
        time = -b-std::sqrt(discriminant);
        if (time > maximum) return false;
    }
    normal = origin+direction*time-center;
    const float length = glm::length(normal);
    normal = length > kEpsilon ? normal/length : -direction;
    return true;
}

// Normal is from box to sphere, including the case where its center is inside.
bool SphereBox(const glm::vec3& center, float radius, const glm::vec3& minimum,
               const glm::vec3& maximum, glm::vec3& point, glm::vec3& normal, float& depth) {
    point = glm::clamp(center, minimum, maximum);
    const glm::vec3 offset = center-point;
    const float distance = glm::length(offset);
    if (distance > radius) return false;
    if (distance > kEpsilon) { normal = offset/distance; depth = radius-distance; return true; }
    float nearest = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) for (float sign : {-1.f, 1.f}) {
        const float clearance = sign < 0 ? center[axis]-minimum[axis] : maximum[axis]-center[axis];
        if (clearance < nearest) {
            nearest = clearance; normal = glm::vec3(0); normal[axis] = sign;
        }
    }
    point = center+normal*nearest; depth = radius+nearest;
    return true;
}

glm::vec3 ClosestTriangle(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const auto ab=b-a, ac=c-a, ap=p-a;
    const float d1=glm::dot(ab,ap), d2=glm::dot(ac,ap);
    if(d1<=0 && d2<=0) return a;
    const auto bp=p-b; const float d3=glm::dot(ab,bp), d4=glm::dot(ac,bp);
    if(d3>=0 && d4<=d3) return b;
    const float vc=d1*d4-d3*d2;
    if(vc<=0 && d1>=0 && d3<=0) return a+ab*(d1/(d1-d3));
    const auto cp=p-c; const float d5=glm::dot(ab,cp), d6=glm::dot(ac,cp);
    if(d6>=0 && d5<=d6) return c;
    const float vb=d5*d2-d1*d6;
    if(vb<=0 && d2>=0 && d6<=0) return a+ac*(d2/(d2-d6));
    const float va=d3*d6-d5*d4;
    if(va<=0 && d4-d3>=0 && d5-d6>=0) return b+(c-b)*((d4-d3)/((d4-d3)+(d5-d6)));
    const float denominator=1/(va+vb+vc);
    return a+ab*(vb*denominator)+ac*(vc*denominator);
}

bool BuildExpandedRampPlanes(const Entity& entity, const BoxCollider& collider,
                             const glm::vec3& extent,
                             std::array<ConvexPlane, 6>& planes) {
    const glm::vec3 half = glm::abs(collider.size) * 0.5f;
    if (half.x <= kEpsilon || half.y <= kEpsilon || half.z <= kEpsilon)
        return false;

    const glm::mat4 world = entity.GetWorldTransform();
    const float determinant = glm::determinant(glm::mat3(world));
    if (!std::isfinite(determinant) || std::abs(determinant) <= kEpsilon)
        return false;
    const glm::mat4 planeTransform = glm::transpose(glm::inverse(world));

    const float minY = collider.center.y - half.y;
    const float minZ = collider.center.z - half.z;
    const float maxZ = collider.center.z + half.z;
    const float riseOverRun = (2.0f * half.y) / (2.0f * half.z);
    const std::array<glm::vec4, 6> localPlanes = {
        glm::vec4( 1,  0,  0, -(collider.center.x + half.x)),
        glm::vec4(-1,  0,  0,  (collider.center.x - half.x)),
        glm::vec4( 0, -1,  0,  minY),
        glm::vec4( 0,  0, -1,  minZ),
        glm::vec4( 0,  0,  1, -maxZ),
        glm::vec4( 0,  1, riseOverRun,
                  -(minY + riseOverRun * maxZ))
    };

    for (std::size_t i = 0; i < localPlanes.size(); ++i) {
        const glm::vec4 equation = planeTransform * localPlanes[i];
        const float normalLength = glm::length(glm::vec3(equation));
        if (!std::isfinite(normalLength) || normalLength <= kEpsilon)
            return false;
        const glm::vec3 normal = glm::vec3(equation) / normalLength;
        const float distance = -equation.w / normalLength;
        const float support = glm::dot(glm::abs(normal), extent);
        if (!std::isfinite(distance) || !std::isfinite(support)) return false;
        planes[i] = ConvexPlane{normal, distance + support};
    }
    return true;
}

bool PointInsideConvex(const glm::vec3& point,
                       const std::array<ConvexPlane, 6>& planes,
                       float& exitDistance, glm::vec3& exitNormal) {
    exitDistance = std::numeric_limits<float>::max();
    bool strictlyInside = true;
    for (const ConvexPlane& plane : planes) {
        const float clearance = plane.distance - glm::dot(plane.normal, point);
        if (clearance <= kEpsilon) strictlyInside = false;
        if (clearance < exitDistance) {
            exitDistance = clearance;
            exitNormal = plane.normal;
        }
    }
    return strictlyInside;
}

bool SphereRamp(const Entity& ramp, const BoxCollider& collider, const glm::vec3& center,
                float radius, glm::vec3& point, glm::vec3& normal, float& depth) {
    std::array<ConvexPlane,6> planes;
    if (!BuildExpandedRampPlanes(ramp,collider,glm::vec3(0),planes)) return false;
    float exitDistance; glm::vec3 exitNormal;
    const bool inside = PointInsideConvex(center,planes,exitDistance,exitNormal);
    const auto half=glm::abs(collider.size)*.5f;
    const auto low=collider.center-half, high=collider.center+half;
    std::array<glm::vec3,6> vertices{{{low.x,low.y,high.z},{high.x,low.y,high.z},
        {low.x,low.y,low.z},{high.x,low.y,low.z},{low.x,high.y,low.z},{high.x,high.y,low.z}}};
    const auto world=ramp.GetWorldTransform();
    for(auto& vertex:vertices) vertex=glm::vec3(world*glm::vec4(vertex,1));
    constexpr int triangles[][3]={{0,1,3},{0,3,2},{0,4,5},{0,5,1},{0,2,4},{1,5,3},{2,3,5},{2,5,4}};
    float closest=std::numeric_limits<float>::max();
    for(const auto& triangle:triangles) {
        const auto candidate=ClosestTriangle(center,vertices[triangle[0]],vertices[triangle[1]],vertices[triangle[2]]);
        const float distance=glm::length(candidate-center);
        if(distance<closest) { closest=distance; point=candidate; }
    }
    if(!inside && closest>radius) return false;
    normal=closest>kEpsilon ? (inside ? point-center : center-point)/closest : exitNormal;
    depth=inside ? radius+closest : radius-closest;
    return true;
}

bool RayConvex(const glm::vec3& origin, const glm::vec3& direction,
               const std::array<ConvexPlane, 6>& planes, float maxDistance,
               float& hitTime, glm::vec3& hitNormal) {
    float enter = -std::numeric_limits<float>::infinity();
    float exit = maxDistance;
    glm::vec3 enterNormal(0.0f);
    float nearestSignedDistance = -std::numeric_limits<float>::infinity();
    glm::vec3 nearestNormal(0.0f);
    bool hasEnteringPlane = false;
    for (const ConvexPlane& plane : planes) {
        const float signedDistance = glm::dot(plane.normal, origin) - plane.distance;
        if (signedDistance > nearestSignedDistance) {
            nearestSignedDistance = signedDistance;
            nearestNormal = plane.normal;
        }
        const float denominator = glm::dot(plane.normal, direction);
        if (std::abs(denominator) <= kEpsilon) {
            if (signedDistance > 0.0f) return false;
            continue;
        }
        const float time = -signedDistance / denominator;
        if (denominator < 0.0f) {
            if (time > enter || (std::abs(time-enter) <= kEpsilon && plane.normal.y > enterNormal.y)) {
                enter = std::max(enter, time);
                enterNormal = plane.normal;
            }
            hasEnteringPlane = true;
        } else {
            exit = std::min(exit, time);
        }
        if (enter > exit) return false;
    }
    if (!hasEnteringPlane || exit < 0.0f || enter > maxDistance)
        return false;
    hitTime = std::max(0.0f, enter);
    // At a surface (or inside), the historical entry plane can be a distant
    // side wall behind the origin. Use the nearest current face so tangent
    // character motion does not acquire a phantom zero-time wall collision.
    hitNormal = enter < 0.0f ? nearestNormal : enterNormal;
    return true;
}

float Clamp01(float value) noexcept {
    return std::max(0.0f, std::min(value, 1.0f));
}

float InverseMass(const RigidBody* body) noexcept {
    if (!body || body->isKinematic || !std::isfinite(body->mass) ||
        body->mass <= kEpsilon)
        return 0.0f;
    return 1.0f / body->mass;
}

void ApplyWorldTranslation(Entity& entity, const glm::vec3& translation) {
    auto* transform = entity.GetComponent<Transform>();
    if (!transform) return;
    const Entity* parent = entity.GetParent();
    if (!parent) {
        transform->position += translation;
        return;
    }
    const glm::mat3 parentBasis(parent->GetWorldTransform());
    const float determinant = glm::determinant(parentBasis);
    if (!std::isfinite(determinant) || std::abs(determinant) <= kEpsilon) return;
    transform->position += glm::inverse(parentBasis) * translation;
}
} // namespace

void PhysicsSystem::Init(Scene* scene) {
    m_Scene = scene;
    m_SceneLifetime = scene ? scene->GetLifetimeToken() : std::weak_ptr<Scene*>{};
    m_RenderPoses.clear();
    m_Accumulator = 0.0;
    m_PreviousContacts.clear();
    m_StepContacts.clear();
    m_ExitContacts.clear();
    m_StayFlags.clear();
    m_Proxies.clear();
    m_LastStructureVersion = 0;
    m_HasSkippedInvalidProxy = false;
    m_LastStepProfile = {};
}

void PhysicsSystem::Shutdown() {
    m_RenderPoses.clear();
    m_SceneLifetime.reset();
    m_PreviousContacts.clear();
    m_StepContacts.clear();
    m_ExitContacts.clear();
    m_StayFlags.clear();
    m_Proxies.clear();
    m_LastStructureVersion = 0;
    m_HasSkippedInvalidProxy = false;
    m_LastStepProfile = {};
    m_Accumulator = 0.0;
    m_Scene = nullptr;
}

void PhysicsSystem::SetGravity(const glm::vec3& gravity) noexcept {
    if (IsFinite(gravity)) m_Gravity = gravity;
}

void PhysicsSystem::SetFixedTimeStep(float seconds) noexcept {
    if (std::isfinite(seconds) && seconds >= 1.0e-4f && seconds <= 0.1f) {
        m_FixedTimeStep = seconds;
        m_RenderPoses.clear();
        m_Accumulator = std::min(m_Accumulator, static_cast<double>(seconds));
    }
}

void PhysicsSystem::SetMaxSubsteps(std::uint32_t count) noexcept {
    m_MaxSubsteps = std::max<std::uint32_t>(1U, std::min<std::uint32_t>(count, 32U));
}

bool PhysicsSystem::IsFinite(const glm::vec3& value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
           std::isfinite(value.z);
}

PhysicsSystem::Pair PhysicsSystem::CanonicalPair(EntityHandle a,
                                                  EntityHandle b) noexcept {
    return a.Value() < b.Value() ? Pair{a, b} : Pair{b, a};
}

void PhysicsSystem::Update(float deltaTime) {
    if (!m_Scene || !m_Simulating || m_Updating ||
        !std::isfinite(deltaTime) || deltaTime <= 0.0f)
        return;

    struct UpdateGuard final {
        bool& flag;
        explicit UpdateGuard(bool& value) noexcept : flag(value) { flag = true; }
        ~UpdateGuard() { flag = false; }
    } guard(m_Updating);

    // Bounded catch-up prevents a debugger pause from causing a spiral of death.
    m_Accumulator += static_cast<double>(std::min(deltaTime, 0.25f));
    std::uint32_t steps = 0;
    while (m_Accumulator >= static_cast<double>(m_FixedTimeStep) &&
           steps < m_MaxSubsteps) {
        Step(m_FixedTimeStep);
        m_Accumulator -= static_cast<double>(m_FixedTimeStep);
        ++steps;
    }
    if (steps == m_MaxSubsteps &&
        m_Accumulator >= static_cast<double>(m_FixedTimeStep))
        m_Accumulator = std::fmod(m_Accumulator,
                                  static_cast<double>(m_FixedTimeStep));
}

void PhysicsSystem::Step(float deltaTime) {
    CaptureRenderPoses(true);
    std::uint32_t motionSubsteps = 1;
    for (const auto& entityPtr : m_Scene->GetEntities()) {
        const auto* body = entityPtr->GetComponent<RigidBody>();
        const auto* collider = entityPtr->GetComponent<BoxCollider>();
        const auto* transform = entityPtr->GetComponent<Transform>();
        if (!body || !body->continuous || body->isKinematic || !collider || !transform)
            continue;
        if (!IsFinite(body->velocity)) continue;
        const AABB worldBounds = WorldAABB(*entityPtr, *collider);
        if (!IsFinite(worldBounds.min) || !IsFinite(worldBounds.max)) continue;
        const glm::vec3 extent = worldBounds.max - worldBounds.min;
        const float minExtent = std::max(kEpsilon, std::min(extent.x, std::min(extent.y, extent.z)));
        const float travel = glm::length(body->velocity) * deltaTime;
        if (!std::isfinite(travel)) continue;
        const float requiredFloat = std::ceil(travel / (minExtent * 0.5f));
        const auto required = static_cast<std::uint32_t>(
            std::max(1.0f, std::min(requiredFloat, static_cast<float>(m_MaxSubsteps))));
        motionSubsteps = std::max(motionSubsteps, std::min(required, m_MaxSubsteps));
    }

    using Clock = std::chrono::steady_clock;
    m_LastStepProfile = {};
    const float subDelta = deltaTime / static_cast<float>(motionSubsteps);
    m_StepContacts.clear();
    for (std::uint32_t i = 0; i < motionSubsteps; ++i) {
        const auto integrateStart = Clock::now();
        Integrate(subDelta);
        const auto integrateEnd = Clock::now();
        m_LastStepProfile.integrateMs +=
            std::chrono::duration<double, std::milli>(integrateEnd - integrateStart).count();
        DetectAndResolve();
    }
    for (const auto& entityPtr : m_Scene->GetEntities()) {
        if (auto* body = entityPtr->GetComponent<RigidBody>())
            body->force = glm::vec3(0.0f);
    }
    CaptureRenderPoses(false);
    const auto dispatchStart = Clock::now();
    DispatchEvents();
    const auto dispatchEnd = Clock::now();
    m_LastStepProfile.dispatchMs =
        std::chrono::duration<double, std::milli>(dispatchEnd - dispatchStart).count();
    m_LastStepProfile.proxyCount = m_Proxies.size();
    m_LastStepProfile.contactCount = m_PreviousContacts.size();
}

void PhysicsSystem::CaptureRenderPoses(bool beforeStep) {
    if (beforeStep) {
        for (auto it=m_RenderPoses.begin();it!=m_RenderPoses.end();) {
            const auto* entity=m_Scene->GetEntity(EntityHandle::FromValue(it->first));
            if (!entity || InverseMass(entity->GetComponent<RigidBody>())<=0)
                it=m_RenderPoses.erase(it);
            else ++it;
        }
    }
    for (const auto& entity : m_Scene->GetEntities()) {
        const auto* transform=entity->GetComponent<Transform>();
        if (!transform || InverseMass(entity->GetComponent<RigidBody>())<=0) continue;
        const RenderPose pose{transform->position,transform->rotation,transform->scale};
        auto& pair=m_RenderPoses[entity->GetHandle().Value()];
        if (beforeStep) pair.previous=pose;
        pair.current=pose;
        const auto* parent=entity->GetParent();
        pair.parent=parent ? parent->GetHandle() : EntityHandle{};
        pair.parentWorld=parent ? parent->GetWorldTransform() : glm::mat4(1);
    }
}

glm::mat4 PhysicsSystem::GetRenderWorldTransform(const Entity& entity, float additionalSeconds) const {
    const auto lifetime=m_SceneLifetime.lock();
    if (!m_Simulating || !lifetime || !*lifetime || entity.GetScene()!=m_Scene)
        return entity.GetWorldTransform();
    const auto* transform=entity.GetComponent<Transform>();
    if (!transform) return entity.GetWorldTransform();
    glm::mat4 local=transform->GetModelMatrix();
    const auto* parent=entity.GetParent();
    const auto found=m_RenderPoses.find(entity.GetHandle().Value());
    if (found!=m_RenderPoses.end() && InverseMass(entity.GetComponent<RigidBody>())>0) {
        const auto& pair=found->second;
        const auto parentHandle=parent ? parent->GetHandle() : EntityHandle{};
        const auto parentWorld=parent ? parent->GetWorldTransform() : glm::mat4(1);
        if (transform->position==pair.current.position && transform->rotation==pair.current.rotation &&
            transform->scale==pair.current.scale && parentHandle==pair.parent && parentWorld==pair.parentWorld &&
            IsFinite(pair.previous.position) && IsFinite(pair.previous.rotation) && IsFinite(pair.previous.scale)) {
            const double extra=std::isfinite(additionalSeconds) ? std::max(0.f,additionalSeconds) : 0;
            const float alpha=static_cast<float>(std::clamp((m_Accumulator+extra)/m_FixedTimeStep,0.0,1.0));
            const auto position=glm::mix(pair.previous.position,pair.current.position,alpha);
            const auto rotation=glm::slerp(glm::quat(glm::radians(pair.previous.rotation)),
                glm::quat(glm::radians(pair.current.rotation)),alpha);
            const auto scale=glm::mix(pair.previous.scale,pair.current.scale,alpha);
            local=glm::translate(glm::mat4(1),position)*glm::mat4_cast(rotation)*glm::scale(glm::mat4(1),scale);
        }
    }
    return parent ? GetRenderWorldTransform(*parent,additionalSeconds)*local : local;
}

bool PhysicsSystem::ApplyImpulse(EntityHandle target, const glm::vec3& impulse, const glm::vec3& worldPoint) {
    const auto lifetime=m_SceneLifetime.lock();
    if (!lifetime || !*lifetime || !IsFinite(impulse) || !IsFinite(worldPoint)) return false;
    auto* entity=m_Scene->GetEntity(target);
    auto* body=entity ? entity->GetComponent<RigidBody>() : nullptr;
    const float inverse=InverseMass(body);
    if (inverse<=0 || !IsFinite(body->velocity)) return false;
    const auto velocity=body->velocity+impulse*inverse;
    if (!IsFinite(velocity)) return false;
    glm::vec3 angular=IsFinite(body->angularVelocity) ? body->angularVelocity : glm::vec3(0);
    const auto* collider=entity->GetComponent<BoxCollider>();
    if (collider && collider->shape==BoxCollider::Shape::Sphere) {
        glm::vec3 center; float radius;
        if (!WorldSphere(*entity,*collider,center,radius)) return false;
        angular+=glm::cross(worldPoint-center,impulse)*(2.5f*inverse/(radius*radius));
        if (!IsFinite(angular)) return false;
    }
    body->velocity=velocity; body->angularVelocity=angular;
    return true;
}

bool PhysicsSystem::GetPullableBodyCenter(EntityHandle target, glm::vec3& center) const {
    const auto lifetime=m_SceneLifetime.lock();
    if (!lifetime || !*lifetime) return false;
    const auto* entity=m_Scene->GetEntity(target);
    const auto* body=entity ? entity->GetComponent<RigidBody>() : nullptr;
    const auto* collider=entity ? entity->GetComponent<BoxCollider>() : nullptr;
    if (InverseMass(body)<=0 || !body->canBePushed || !collider || collider->isTrigger ||
        !IsFinite(body->velocity)) return false;
    glm::vec3 result;
    if (collider->shape==BoxCollider::Shape::Sphere) {
        float radius;
        if (!WorldSphere(*entity,*collider,result,radius)) return false;
    } else {
        const auto bounds=WorldAABB(*entity,*collider);
        if (!IsFinite(bounds.min) || !IsFinite(bounds.max)) return false;
        result=(bounds.min+bounds.max)*.5f;
    }
    if (!IsFinite(result)) return false;
    center=result;
    return true;
}

bool PhysicsSystem::PullBodyToward(EntityHandle target, const glm::vec3& worldTarget, float deltaTime) {
    glm::vec3 center;
    if (!m_Simulating || !IsFinite(worldTarget) || !std::isfinite(deltaTime) ||
        deltaTime<=0 || deltaTime>.05f || !GetPullableBodyCenter(target,center)) return false;
    const auto* body=m_Scene->GetEntity(target)->GetComponent<RigidBody>();
    glm::vec3 desired=(worldTarget-center)*6.f;
    const float desiredSpeed=glm::length(desired);
    if (!std::isfinite(desiredSpeed)) return false;
    if (desiredSpeed>8) desired*=8/desiredSpeed;
    glm::vec3 acceleration=(desired-body->velocity)*12.f;
    const float accelerationLength=glm::length(acceleration);
    if (!std::isfinite(accelerationLength)) return false;
    if (accelerationLength>80) acceleration*=80/accelerationLength;
    glm::vec3 force=(acceleration-(body->useGravity ? m_Gravity : glm::vec3(0)))*body->mass;
    const float forceLength=glm::length(force);
    if (!std::isfinite(forceLength)) return false;
    if (forceLength>500) force*=500/forceLength;
    // Contact solver owns positions. Releasing simply stops these impulses;
    // velocity, angular velocity and authored body settings remain intact.
    return ApplyImpulse(target,force*deltaTime,center);
}

void PhysicsSystem::Integrate(float deltaTime) {
    for (const auto& entityPtr : m_Scene->GetEntities()) {
        auto* body = entityPtr->GetComponent<RigidBody>();
        auto* transform = entityPtr->GetComponent<Transform>();
        const float inverseMass = InverseMass(body);
        if (!body || !transform || inverseMass <= 0.0f)
            continue;

        if (!IsFinite(body->velocity)) body->velocity = glm::vec3(0.0f);
        if (!IsFinite(body->force)) body->force = glm::vec3(0.0f);
        glm::vec3 acceleration = body->force * inverseMass;
        if (body->useGravity) acceleration += m_Gravity;
        body->velocity += acceleration * deltaTime;

        // exp damping is stable for arbitrarily large non-negative drag.
        const float drag = std::isfinite(body->drag) ? std::max(0.0f, body->drag) : 0.0f;
        body->velocity *= std::exp(-drag * deltaTime);
        ApplyWorldTranslation(*entityPtr, body->velocity * deltaTime);
        const auto* collider = entityPtr->GetComponent<BoxCollider>();
        if (collider && collider->shape == BoxCollider::Shape::Sphere) {
            if (!IsFinite(body->angularVelocity)) body->angularVelocity = glm::vec3(0);
            const float angularDrag = std::isfinite(body->angularDrag) ? std::max(0.f,body->angularDrag) : 0;
            body->angularVelocity *= std::exp(-angularDrag*deltaTime);
            const float speed=glm::length(body->angularVelocity);
            if (speed>kEpsilon) {
                glm::vec3 oldCenter; float radius;
                if (!WorldSphere(*entityPtr,*collider,oldCenter,radius)) continue;
                glm::quat parentRotation(1,0,0,0);
                if (const auto* parent=entityPtr->GetParent()) {
                    glm::vec3 scale, translation, skew; glm::vec4 perspective;
                    if (!glm::decompose(parent->GetWorldTransform(),scale,parentRotation,translation,skew,perspective)) continue;
                    parentRotation=glm::normalize(parentRotation);
                }
                const auto delta=glm::angleAxis(speed*deltaTime,body->angularVelocity/speed);
                const auto rotation=glm::normalize(glm::conjugate(parentRotation)*delta*parentRotation*
                    glm::quat(glm::radians(transform->rotation)));
                transform->rotation=glm::degrees(glm::eulerAngles(rotation));
                glm::vec3 newCenter;
                if (WorldSphere(*entityPtr,*collider,newCenter,radius))
                    ApplyWorldTranslation(*entityPtr,oldCenter-newCenter);
            }
        }
    }
}

PhysicsSystem::AABB PhysicsSystem::WorldAABB(const Entity& entity,
                                             const BoxCollider& collider) const {
    const glm::mat4 world = entity.GetWorldTransform();
    if (collider.shape == BoxCollider::Shape::Sphere) {
        glm::vec3 center; float radius;
        if (!WorldSphere(entity,collider,center,radius))
            return {glm::vec3(std::numeric_limits<float>::quiet_NaN()),glm::vec3(0)};
        return {center-glm::vec3(radius),center+glm::vec3(radius)};
    }
    const glm::vec3 localHalf = glm::abs(collider.size) * 0.5f;
    AABB result{glm::vec3(std::numeric_limits<float>::max()),
                glm::vec3(std::numeric_limits<float>::lowest())};
    for (int x : {-1, 1}) for (int y : {-1, 1}) for (int z : {-1, 1}) {
        const glm::vec3 local = collider.center + localHalf * glm::vec3(x, y, z);
        const glm::vec3 point = glm::vec3(world * glm::vec4(local, 1.0f));
        result.min = glm::min(result.min, point);
        result.max = glm::max(result.max, point);
    }
    return result;
}

void PhysicsSystem::UpdateProxies() {
    auto proxyLess = [](const Proxy& lhs, const Proxy& rhs) noexcept {
        if (lhs.bounds.min.x != rhs.bounds.min.x)
            return lhs.bounds.min.x < rhs.bounds.min.x;
        return lhs.handle.Value() < rhs.handle.Value();
    };

    const std::uint64_t currentVersion = m_Scene->GetStructureVersion();
    if (currentVersion != m_LastStructureVersion || m_HasSkippedInvalidProxy) {
        m_Proxies.clear();
        m_Proxies.reserve(m_Scene->GetEntities().size());
        m_HasSkippedInvalidProxy = false;
        for (const auto& entityPtr : m_Scene->GetEntities()) {
            auto* collider = entityPtr->GetComponent<BoxCollider>();
            auto* transform = entityPtr->GetComponent<Transform>();
            if (!collider || !transform) continue;
            const AABB bounds = WorldAABB(*entityPtr, *collider);
            if (!IsFinite(bounds.min) || !IsFinite(bounds.max)) {
                m_HasSkippedInvalidProxy = true;
                continue;
            }
            auto* body = entityPtr->GetComponent<RigidBody>();
            m_Proxies.push_back(Proxy{
                entityPtr->GetHandle(),
                entityPtr.get(),
                collider,
                body,
                transform,
                bounds,
                InverseMass(body),
                collider->layer,
                collider->mask,
                collider->isTrigger
            });
        }
        std::sort(m_Proxies.begin(), m_Proxies.end(), proxyLess);
        m_LastStructureVersion = currentVersion;
        return;
    }

    // Temporal coherence path: refresh bounds/flags in-place and insertion-sort.
    std::size_t write = 0;
    for (std::size_t read = 0; read < m_Proxies.size(); ++read) {
        Proxy proxy = m_Proxies[read];
        const AABB bounds = WorldAABB(*proxy.entity, *proxy.collider);
        if (!IsFinite(bounds.min) || !IsFinite(bounds.max)) {
            m_HasSkippedInvalidProxy = true;
            continue;
        }
        proxy.bounds = bounds;
        proxy.invMass = InverseMass(proxy.body);
        proxy.layer = proxy.collider->layer;
        proxy.mask = proxy.collider->mask;
        proxy.trigger = proxy.collider->isTrigger;
        m_Proxies[write++] = proxy;
    }
    m_Proxies.resize(write);

    for (std::size_t i = 1; i < m_Proxies.size(); ++i) {
        Proxy key = m_Proxies[i];
        std::size_t j = i;
        while (j > 0 && proxyLess(key, m_Proxies[j - 1])) {
            m_Proxies[j] = m_Proxies[j - 1];
            --j;
        }
        m_Proxies[j] = key;
    }
}

bool PhysicsSystem::Overlap(const AABB& a, const AABB& b, Contact& contact) {
    const glm::vec3 overlap = glm::min(a.max, b.max) - glm::max(a.min, b.min);
    if (overlap.x < 0.0f || overlap.y < 0.0f || overlap.z < 0.0f) return false;
    const glm::vec3 centerA = (a.min + a.max) * 0.5f;
    const glm::vec3 centerB = (b.min + b.max) * 0.5f;
    int axis = 0;
    if (overlap.y < overlap.x) axis = 1;
    if (overlap.z < overlap[axis]) axis = 2;
    contact.penetration = overlap[axis];
    contact.normal = glm::vec3(0.0f);
    contact.normal[axis] = centerB[axis] >= centerA[axis] ? 1.0f : -1.0f;
    contact.point = glm::clamp((centerA + centerB) * 0.5f,
                               glm::max(a.min, b.min), glm::min(a.max, b.max));
    return true;
}

void PhysicsSystem::DetectAndResolve() {
    using Clock = std::chrono::steady_clock;
    const auto broadStart = Clock::now();
    UpdateProxies();
    const auto broadEnd = Clock::now();
    m_LastStepProfile.broadphaseMs +=
        std::chrono::duration<double, std::milli>(broadEnd - broadStart).count();

    const auto narrowStart = Clock::now();
    const std::size_t count = m_Proxies.size();

    // Sweep-and-prune on X; static-static non-triggers and Y/Z misses reject early.
    for (std::size_t i = 0; i < count; ++i) {
        const Proxy& proxyA = m_Proxies[i];
        for (std::size_t j = i + 1; j < count; ++j) {
            const Proxy& proxyB = m_Proxies[j];
            if (proxyB.bounds.min.x > proxyA.bounds.max.x) break;

            const float invA = proxyA.invMass;
            const float invB = proxyB.invMass;
            const bool trigger = proxyA.trigger || proxyB.trigger;
            if (!trigger && invA + invB <= 0.0f) continue;
            if ((proxyA.layer & proxyB.mask) == 0u || (proxyB.layer & proxyA.mask) == 0u) continue;

            if (proxyA.bounds.max.y < proxyB.bounds.min.y ||
                proxyA.bounds.min.y > proxyB.bounds.max.y ||
                proxyA.bounds.max.z < proxyB.bounds.min.z ||
                proxyA.bounds.min.z > proxyB.bounds.max.z) {
                continue;
            }

            ++m_LastStepProfile.pairCandidates;

            Entity* entityA = proxyA.entity;
            Entity* entityB = proxyB.entity;
            auto* bodyA = proxyA.body;
            auto* bodyB = proxyB.body;
            const auto* colliderA = proxyA.collider;
            const auto* colliderB = proxyB.collider;

            Contact contact;
            const bool rampA = colliderA->shape == BoxCollider::Shape::Ramp;
            const bool rampB = colliderB->shape == BoxCollider::Shape::Ramp;
            const bool sphereA = colliderA->shape == BoxCollider::Shape::Sphere;
            const bool sphereB = colliderB->shape == BoxCollider::Shape::Sphere;
            glm::vec3 centerA(0),centerB(0); float radiusA=0,radiusB=0;
            if (sphereA && !WorldSphere(*entityA,*colliderA,centerA,radiusA)) continue;
            if (sphereB && !WorldSphere(*entityB,*colliderB,centerB,radiusB)) continue;
            if (sphereA && sphereB) {
                const auto separation=centerB-centerA;
                const float distance=glm::length(separation);
                if(distance>radiusA+radiusB) continue;
                contact.normal=distance>kEpsilon ? separation/distance : glm::vec3(1,0,0);
                contact.penetration=radiusA+radiusB-distance;
                contact.point=centerA+contact.normal*radiusA;
            } else if (sphereA || sphereB) {
                const auto& otherBounds=sphereA ? proxyB.bounds : proxyA.bounds;
                glm::vec3 normal;
                const bool otherRamp=sphereA ? rampB : rampA;
                const auto center=sphereA ? centerA : centerB;
                const float radius=sphereA ? radiusA : radiusB;
                const bool overlap=otherRamp ? SphereRamp(*(sphereA ? entityB : entityA),
                    *(sphereA ? colliderB : colliderA),center,radius,contact.point,normal,contact.penetration) :
                    SphereBox(center,radius,otherBounds.min,otherBounds.max,contact.point,normal,contact.penetration);
                if(!overlap) continue;
                contact.normal=sphereA ? -normal : normal;
            } else if (rampA != rampB) {
                Entity* rampEntity = rampA ? entityA : entityB;
                const BoxCollider* rampCollider = rampA ? colliderA : colliderB;
                const AABB& otherBounds = rampA ? proxyB.bounds : proxyA.bounds;
                const glm::vec3 otherCenter = (otherBounds.min + otherBounds.max) * 0.5f;
                const glm::vec3 otherExtent = (otherBounds.max - otherBounds.min) * 0.5f;
                std::array<ConvexPlane, 6> planes;
                if (!BuildExpandedRampPlanes(*rampEntity, *rampCollider,
                                             otherExtent, planes))
                    continue;
                float penetration = std::numeric_limits<float>::max();
                glm::vec3 outwardNormal(0.0f);
                bool overlapping = true;
                for (const ConvexPlane& plane : planes) {
                    const float clearance = plane.distance -
                                            glm::dot(plane.normal, otherCenter);
                    if (clearance < -kEpsilon) {
                        overlapping = false;
                        break;
                    }
                    if (clearance < penetration) {
                        penetration = std::max(0.0f, clearance);
                        outwardNormal = plane.normal;
                    }
                }
                if (!overlapping) continue;
                const float support = glm::dot(glm::abs(outwardNormal), otherExtent);
                contact.penetration = penetration;
                contact.normal = rampA ? outwardNormal : -outwardNormal;
                contact.point = otherCenter - outwardNormal * (penetration + support);
            } else if (!Overlap(proxyA.bounds, proxyB.bounds, contact)) {
                continue;
            }
            const glm::vec3 solverNormal = contact.normal;
            contact.pair = CanonicalPair(proxyA.handle, proxyB.handle);
            if (contact.pair.a != proxyA.handle) contact.normal = -contact.normal;
            contact.trigger = trigger;
            m_StepContacts.push_back(contact);
            if (trigger) continue;

            auto* transformA = proxyA.transform;
            auto* transformB = proxyB.transform;
            const float inverseMassSum = invA + invB;
            if (!transformA || !transformB || inverseMassSum <= 0.0f) continue;

            const float correctionMagnitude =
                std::max(contact.penetration - kPositionSlop, 0.0f) *
                kCorrectionPercent / inverseMassSum;
            const glm::vec3 correction = correctionMagnitude * solverNormal;
            ApplyWorldTranslation(*entityA, -correction * invA);
            ApplyWorldTranslation(*entityB, correction * invB);

            // Invalid/non-positive-mass bodies are defensive statics, not moving
            // kinematics. Only dynamic and explicitly kinematic bodies contribute
            // surface velocity to the contact solve.
            const glm::vec3 velocityA = bodyA && (invA > 0.0f || bodyA->isKinematic) &&
                                                IsFinite(bodyA->velocity)
                                            ? bodyA->velocity : glm::vec3(0.0f);
            const glm::vec3 velocityB = bodyB && (invB > 0.0f || bodyB->isKinematic) &&
                                                IsFinite(bodyB->velocity)
                                            ? bodyB->velocity : glm::vec3(0.0f);
            const glm::vec3 armA = sphereA ? solverNormal*radiusA : glm::vec3(0);
            const glm::vec3 armB = sphereB ? -solverNormal*radiusB : glm::vec3(0);
            const float inertiaA = sphereA ? 2.5f*invA/(radiusA*radiusA) : 0;
            const float inertiaB = sphereB ? 2.5f*invB/(radiusB*radiusB) : 0;
            auto spin = [&](const RigidBody* body, const glm::vec3& arm, bool sphere) {
                return body && sphere && (InverseMass(body)>0 || body->isKinematic) && IsFinite(body->angularVelocity) ?
                    glm::cross(body->angularVelocity,arm) : glm::vec3(0);
            };
            glm::vec3 relativeVelocity = velocityB + spin(bodyB,armB,sphereB) -
                velocityA - spin(bodyA,armA,sphereA);
            const float normalSpeed = glm::dot(relativeVelocity, solverNormal);
            if (normalSpeed >= 0.0f) continue;

            const float restitutionA = bodyA ? Clamp01(bodyA->restitution) : 0.0f;
            const float restitutionB = bodyB ? Clamp01(bodyB->restitution) : 0.0f;
            // A bouncy ball must bounce on a static floor without a RigidBody.
            const float restitution = std::max(restitutionA, restitutionB);
            const float normalImpulseMagnitude =
                -(1.0f + restitution) * normalSpeed / inverseMassSum;
            const glm::vec3 normalImpulse = normalImpulseMagnitude * solverNormal;
            if (bodyA) bodyA->velocity -= normalImpulse * invA;
            if (bodyB) bodyB->velocity += normalImpulse * invB;

            relativeVelocity =
                (bodyB && (invB > 0.0f || bodyB->isKinematic) && IsFinite(bodyB->velocity)
                     ? bodyB->velocity : glm::vec3(0.0f)) -
                (bodyA && (invA > 0.0f || bodyA->isKinematic) && IsFinite(bodyA->velocity)
                     ? bodyA->velocity : glm::vec3(0.0f)) +
                spin(bodyB,armB,sphereB) - spin(bodyA,armA,sphereA);
            glm::vec3 tangent = relativeVelocity -
                                glm::dot(relativeVelocity, solverNormal) * solverNormal;
            const float tangentLength = glm::length(tangent);
            if (tangentLength <= kEpsilon) continue;
            tangent /= tangentLength;
            const float tangentMass = inverseMassSum + inertiaA*glm::dot(glm::cross(armA,tangent),glm::cross(armA,tangent)) +
                inertiaB*glm::dot(glm::cross(armB,tangent),glm::cross(armB,tangent));
            float tangentImpulseMagnitude = -glm::dot(relativeVelocity, tangent) / tangentMass;
            const float frictionA = bodyA && std::isfinite(bodyA->friction)
                                        ? std::max(0.0f, bodyA->friction) : 0.6f;
            const float frictionB = bodyB && std::isfinite(bodyB->friction)
                                        ? std::max(0.0f, bodyB->friction) : 0.6f;
            const float friction = std::sqrt(frictionA * frictionB);
            const float maxFriction = normalImpulseMagnitude * friction;
            tangentImpulseMagnitude = std::max(-maxFriction,
                                               std::min(tangentImpulseMagnitude, maxFriction));
            const glm::vec3 tangentImpulse = tangentImpulseMagnitude * tangent;
            if (bodyA) bodyA->velocity -= tangentImpulse * invA;
            if (bodyB) bodyB->velocity += tangentImpulse * invB;
            if (bodyA && inertiaA > 0) bodyA->angularVelocity -= inertiaA*glm::cross(armA,tangentImpulse);
            if (bodyB && inertiaB > 0) bodyB->angularVelocity += inertiaB*glm::cross(armB,tangentImpulse);
        }
    }
    const auto narrowEnd = Clock::now();
    m_LastStepProfile.narrowphaseSolverMs +=
        std::chrono::duration<double, std::milli>(narrowEnd - narrowStart).count();
}

void PhysicsSystem::DispatchEvents() {
    auto pairLess = [](const Contact& lhs, const Contact& rhs) noexcept {
        if (lhs.pair.a.Value() != rhs.pair.a.Value())
            return lhs.pair.a.Value() < rhs.pair.a.Value();
        return lhs.pair.b.Value() < rhs.pair.b.Value();
    };
    auto pairEqual = [](const Contact& lhs, const Contact& rhs) noexcept {
        return lhs.pair == rhs.pair;
    };

    std::stable_sort(m_StepContacts.begin(), m_StepContacts.end(), pairLess);
    m_StepContacts.erase(
        std::unique(m_StepContacts.begin(), m_StepContacts.end(), pairEqual),
        m_StepContacts.end());

    m_StayFlags.assign(m_StepContacts.size(), 0);
    m_ExitContacts.clear();

    std::size_t currIdx = 0;
    std::size_t prevIdx = 0;
    while (currIdx < m_StepContacts.size() && prevIdx < m_PreviousContacts.size()) {
        const Contact& curr = m_StepContacts[currIdx];
        const Contact& prev = m_PreviousContacts[prevIdx];
        if (pairLess(curr, prev)) {
            ++currIdx;
        } else if (pairLess(prev, curr)) {
            m_ExitContacts.push_back(prev);
            ++prevIdx;
        } else {
            m_StayFlags[currIdx] = 1;
            ++currIdx;
            ++prevIdx;
        }
    }
    while (prevIdx < m_PreviousContacts.size()) {
        m_ExitContacts.push_back(m_PreviousContacts[prevIdx++]);
    }

    for (std::size_t i = 0; i < m_StepContacts.size(); ++i) {
        const Contact& contact = m_StepContacts[i];
        const bool existed = m_StayFlags[i] != 0;
        CollisionEvent event{contact.pair.a, contact.pair.b, contact.point,
                             contact.normal, contact.penetration,
                             existed ? CollisionPhase::Stay : CollisionPhase::Enter,
                             contact.trigger};
        if (existed) {
            const CollisionCallback callback = m_OnStay;
            if (callback) callback(event);
        } else {
            const CollisionCallback callback = m_OnEnter;
            if (callback) callback(event);
        }
    }

    for (const Contact& contact : m_ExitContacts) {
        CollisionEvent event{contact.pair.a, contact.pair.b, contact.point,
                             contact.normal, 0.0f, CollisionPhase::Exit,
                             contact.trigger};
        const CollisionCallback callback = m_OnExit;
        if (callback) callback(event);
    }
    m_PreviousContacts.swap(m_StepContacts);
}

bool PhysicsSystem::RayAABB(const glm::vec3& origin, const glm::vec3& direction,
                            const AABB& box, float maxDistance, float& hitTime,
                            glm::vec3* hitNormal) {
    float nearTime = 0.0f;
    float farTime = maxDistance;
    glm::vec3 nearNormal(0.0f);
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) <= kEpsilon) {
            if (origin[axis] < box.min[axis] || origin[axis] > box.max[axis]) return false;
            continue;
        }
        float t1 = (box.min[axis] - origin[axis]) / direction[axis];
        float t2 = (box.max[axis] - origin[axis]) / direction[axis];
        float sign = -1.0f;
        if (t1 > t2) { std::swap(t1, t2); sign = 1.0f; }
        if (t1 >= nearTime) {
            nearTime = t1;
            nearNormal = glm::vec3(0.0f);
            nearNormal[axis] = sign;
        }
        farTime = std::min(farTime, t2);
        if (nearTime > farTime) return false;
    }
    if (farTime < 0.0f || nearTime > maxDistance) return false;
    hitTime = std::max(0.0f, nearTime);
    if (hitNormal) *hitNormal = nearNormal;
    return true;
}

bool PhysicsSystem::SweepSphereAABB(const glm::vec3& origin,
                                    const glm::vec3& direction, float radius,
                                    const AABB& box, float maxDistance,
                                    float& hitTime) {
    // Squared distance from a moving point to an AABB is piecewise quadratic.
    // Split at slab crossings, then solve the exact quadratic on each interval.
    std::array<float, 8> breaks{};
    std::size_t count = 0;
    breaks[count++] = 0.0f;
    breaks[count++] = maxDistance;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) <= kEpsilon) continue;
        for (float plane : {box.min[axis], box.max[axis]}) {
            const float time = (plane - origin[axis]) / direction[axis];
            if (time > 0.0f && time < maxDistance) breaks[count++] = time;
        }
    }
    std::sort(breaks.begin(), breaks.begin() + count);
    count = static_cast<std::size_t>(std::unique(breaks.begin(), breaks.begin() + count,
        [](float lhs, float rhs) { return std::abs(lhs - rhs) <= kEpsilon; }) - breaks.begin());
    const float radiusSquared = radius * radius;
    for (std::size_t interval = 0; interval + 1 < count; ++interval) {
        const float begin = breaks[interval];
        const float end = breaks[interval + 1];
        const float sample = (begin + end) * 0.5f;
        float quadratic = 0.0f;
        float linear = 0.0f;
        float constant = -radiusSquared;
        for (int axis = 0; axis < 3; ++axis) {
            const float samplePosition = origin[axis] + direction[axis] * sample;
            float boundary = 0.0f;
            bool outside = false;
            if (samplePosition < box.min[axis]) { boundary = box.min[axis]; outside = true; }
            else if (samplePosition > box.max[axis]) { boundary = box.max[axis]; outside = true; }
            if (!outside) continue;
            const float offset = origin[axis] - boundary;
            quadratic += direction[axis] * direction[axis];
            linear += 2.0f * offset * direction[axis];
            constant += offset * offset;
        }
        const auto evaluate = [&](float time) {
            return (quadratic * time + linear) * time + constant;
        };
        if (evaluate(begin) <= kEpsilon) { hitTime = begin; return true; }
        if (quadratic <= kEpsilon) continue;
        const float discriminant = linear * linear - 4.0f * quadratic * constant;
        if (discriminant < 0.0f) continue;
        const float root = (-linear - std::sqrt(std::max(0.0f, discriminant))) /
                           (2.0f * quadratic);
        if (root >= begin - kEpsilon && root <= end + kEpsilon) {
            hitTime = std::max(0.0f, root);
            return true;
        }
    }
    // Handles maxDistance == 0 and contact exactly at the final endpoint.
    glm::vec3 closest = glm::clamp(origin + direction * maxDistance, box.min, box.max);
    if (glm::dot(origin + direction * maxDistance - closest,
                 origin + direction * maxDistance - closest) <= radiusSquared + kEpsilon) {
        hitTime = maxDistance;
        return true;
    }
    return false;
}

bool PhysicsSystem::Raycast(const glm::vec3& origin, const glm::vec3& direction,
                            float maxDistance, Entity** outEntity,
                            glm::vec3* outHitPoint) const {
    if (outEntity) *outEntity = nullptr;
    if (outHitPoint) *outHitPoint = glm::vec3(0.0f);
    if (!m_Scene || !IsFinite(origin) || !IsFinite(direction) ||
        !std::isfinite(maxDistance) || maxDistance < 0.0f) return false;
    const float length = glm::length(direction);
    if (!std::isfinite(length) || length <= kEpsilon) return false;
    const glm::vec3 rayDirection = direction / length;
    float closest = maxDistance;
    Entity* hit = nullptr;
    for (const auto& entityPtr : m_Scene->GetEntities()) {
        const auto* collider = entityPtr->GetComponent<BoxCollider>();
        if (!collider) continue;
        if (collider->shape == BoxCollider::Shape::Sphere) {
            glm::vec3 center, normal; float radius, time;
            if (WorldSphere(*entityPtr,*collider,center,radius) &&
                RaySphere(origin,rayDirection,center,radius,closest,time,normal) &&
                (!hit || time<closest || (time==closest && entityPtr->GetID()<hit->GetID()))) {
                closest=time; hit=entityPtr.get();
            }
            continue;
        }
        if (collider->shape == BoxCollider::Shape::Ramp) {
            std::array<ConvexPlane, 6> planes;
            if (!BuildExpandedRampPlanes(*entityPtr, *collider,
                                         glm::vec3(0.0f), planes))
                continue;
            float time = 0.0f;
            glm::vec3 normal(0.0f);
            if (RayConvex(origin, rayDirection, planes, closest, time, normal) &&
                (!hit || time < closest ||
                 (time == closest && entityPtr->GetID() < hit->GetID()))) {
                closest = time;
                hit = entityPtr.get();
            }
            continue;
        }
        const AABB bounds = WorldAABB(*entityPtr, *collider);
        if (!IsFinite(bounds.min) || !IsFinite(bounds.max)) continue;
        float time = 0.0f;
        if (RayAABB(origin, rayDirection, bounds,
                    closest, time) && (!hit || time < closest ||
                    (time == closest && entityPtr->GetID() < hit->GetID()))) {
            closest = time;
            hit = entityPtr.get();
        }
    }
    if (!hit) return false;
    if (outEntity) *outEntity = hit;
    if (outHitPoint) *outHitPoint = origin + rayDirection * closest;
    return true;
}

bool PhysicsSystem::RaycastSphere(const glm::vec3& origin,
                                  const glm::vec3& direction,
                                  float maxDistance, float sphereRadius,
                                  Entity** outEntity,
                                  glm::vec3* outHitPoint) const {
    if (outEntity) *outEntity = nullptr;
    if (outHitPoint) *outHitPoint = glm::vec3(0.0f);
    if (!m_Scene || !IsFinite(origin) || !IsFinite(direction) ||
        !std::isfinite(maxDistance) || maxDistance < 0.0f ||
        !std::isfinite(sphereRadius) || sphereRadius < 0.0f) return false;
    const float length = glm::length(direction);
    if (!std::isfinite(length) || length <= kEpsilon) return false;
    ShapeCastHit hit;
    QueryFilter filter;
    filter.includeTriggers = true; // preserve legacy query semantics
    if (!SweepSphere(origin, direction / length * maxDistance, sphereRadius,
                     hit, filter)) return false;
    Entity* entity = m_Scene->GetEntity(hit.entity);
    if (!entity) return false;
    if (outEntity) *outEntity = entity;
    // This is the sphere center at time of impact, the conventional sweep result.
    if (outHitPoint) *outHitPoint = origin + direction / length * hit.distance;
    return true;
}

bool PhysicsSystem::SweepSphere(const glm::vec3& origin,
                                const glm::vec3& displacement,
                                float sphereRadius, ShapeCastHit& outHit,
                                const QueryFilter& filter) const {
    outHit = ShapeCastHit{};
    if (!m_Scene || !IsFinite(origin) || !IsFinite(displacement) ||
        !std::isfinite(sphereRadius) || sphereRadius < 0.0f) return false;
    const float maxDistance = glm::length(displacement);
    if (!std::isfinite(maxDistance) || maxDistance <= kEpsilon) return false;
    const glm::vec3 direction = displacement / maxDistance;
    float closest = maxDistance;
    Entity* hit = nullptr;
    AABB hitBounds{};
    glm::vec3 hitNormal(0.0f);
    bool hitRamp = false;
    for (const auto& entityPtr : m_Scene->GetEntities()) {
        const EntityHandle handle = entityPtr->GetHandle();
        if (handle == filter.ignoredA || handle == filter.ignoredB) continue;
        const auto* collider = entityPtr->GetComponent<BoxCollider>();
        if (!collider || (collider->isTrigger && !filter.includeTriggers)) continue;
        if ((collider->layer & filter.layerMask) == 0u) continue;
        if (collider->shape == BoxCollider::Shape::Sphere) {
            glm::vec3 center, normal; float radius, time;
            if (WorldSphere(*entityPtr,*collider,center,radius) &&
                RaySphere(origin,direction,center,radius+sphereRadius,closest,time,normal) &&
                (!hit || time<closest || (time==closest && handle.Value()<hit->GetHandle().Value()))) {
                closest=time; hit=entityPtr.get(); hitNormal=normal; hitRamp=true;
            }
            continue;
        }
        if (collider->shape == BoxCollider::Shape::Ramp) {
            std::array<ConvexPlane, 6> planes;
            if (!BuildExpandedRampPlanes(*entityPtr, *collider,
                                         glm::vec3(0.0f), planes))
                continue;
            for (ConvexPlane& plane : planes) plane.distance += sphereRadius;
            float time = 0.0f;
            glm::vec3 normal(0.0f);
            if (RayConvex(origin, direction, planes, closest, time, normal) &&
                (!hit || time < closest ||
                 (time == closest &&
                  handle.Value() < hit->GetHandle().Value()))) {
                closest = time;
                hit = entityPtr.get();
                hitNormal = normal;
                hitRamp = true;
            }
            continue;
        }
        const AABB bounds = WorldAABB(*entityPtr, *collider);
        if (!IsFinite(bounds.min) || !IsFinite(bounds.max)) continue;
        float time = 0.0f;
        if (SweepSphereAABB(origin, direction, sphereRadius, bounds,
                            closest, time) &&
            (!hit || time < closest ||
             (time == closest && handle.Value() < hit->GetHandle().Value()))) {
            closest = time;
            hit = entityPtr.get();
            hitBounds = bounds;
            hitRamp = false;
        }
    }
    if (!hit) return false;
    const glm::vec3 centerAtImpact = origin + direction * closest;
    if (hitRamp) {
        outHit = ShapeCastHit{hit->GetHandle(),
                              centerAtImpact - hitNormal * sphereRadius,
                              hitNormal, closest};
        return true;
    }
    const glm::vec3 point = glm::clamp(centerAtImpact, hitBounds.min, hitBounds.max);
    glm::vec3 normal = centerAtImpact - point;
    const float normalLength = glm::length(normal);
    normal = normalLength > kEpsilon ? normal / normalLength : -direction;
    outHit = ShapeCastHit{hit->GetHandle(), point, normal, closest};
    return true;
}

PhysicsSystem::CharacterMoveResult PhysicsSystem::MoveKinematicAABB(
    const glm::vec3& position, const glm::vec3& halfExtent,
    const glm::vec3& velocity, float deltaTime, EntityHandle ignored,
    bool pushDynamicBodies, float characterMass) const {
    CharacterMoveResult result{position, velocity, false, false};
    if (!m_Scene || !IsFinite(position) || !IsFinite(halfExtent) ||
        !IsFinite(velocity) || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
        return result;
    const glm::vec3 extent = glm::max(glm::abs(halfExtent), glm::vec3(kCharacterSkin));
    // Resolve an initial overlap before sweeping. A point ray that starts in a
    // Minkowski-expanded obstacle has no unique entry normal and would otherwise
    // consume every slide iteration without moving.
    constexpr int kMaxDepenetrationIterations = 8;
    for (int iteration = 0; iteration < kMaxDepenetrationIterations; ++iteration) {
        float bestDistance = std::numeric_limits<float>::max();
        glm::vec3 bestNormal(0.0f);
        EntityID bestID = std::numeric_limits<EntityID>::max();
        bool foundOverlap = false;
        for (const auto& entityPtr : m_Scene->GetEntities()) {
            if (entityPtr->GetHandle() == ignored) continue;
            const auto* collider = entityPtr->GetComponent<BoxCollider>();
            if (!collider || collider->isTrigger) continue;
            if (collider->shape == BoxCollider::Shape::Sphere) {
                glm::vec3 center, point, normal; float radius, depth;
                if (WorldSphere(*entityPtr,*collider,center,radius) &&
                    SphereBox(center,radius,result.position-extent,result.position+extent,point,normal,depth) &&
                    depth>kEpsilon && (depth<bestDistance || (depth==bestDistance && entityPtr->GetID()<bestID))) {
                    bestDistance=depth; bestNormal=-normal; bestID=entityPtr->GetID(); foundOverlap=true;
                }
                continue;
            }
            if (collider->shape == BoxCollider::Shape::Ramp) {
                std::array<ConvexPlane, 6> planes;
                if (!BuildExpandedRampPlanes(*entityPtr, *collider, extent, planes))
                    continue;
                float distance = 0.0f;
                glm::vec3 normal(0.0f);
                if (!PointInsideConvex(result.position, planes, distance, normal))
                    continue;
                if (distance < bestDistance ||
                    (distance == bestDistance && entityPtr->GetID() < bestID)) {
                    bestDistance = distance;
                    bestNormal = normal;
                    bestID = entityPtr->GetID();
                    foundOverlap = true;
                }
                continue;
            }
            AABB expanded = WorldAABB(*entityPtr, *collider);
            if (!IsFinite(expanded.min) || !IsFinite(expanded.max)) continue;
            expanded.min -= extent;
            expanded.max += extent;
            bool strictlyInside = true;
            for (int axis = 0; axis < 3; ++axis)
                strictlyInside = strictlyInside && result.position[axis] > expanded.min[axis] &&
                                 result.position[axis] < expanded.max[axis];
            if (!strictlyInside) continue;

            for (int axis = 0; axis < 3; ++axis) {
                const float toMin = result.position[axis] - expanded.min[axis];
                const float toMax = expanded.max[axis] - result.position[axis];
                const float distance = std::min(toMin, toMax);
                const glm::vec3 normal = axis == 0
                    ? glm::vec3(toMin <= toMax ? -1.0f : 1.0f, 0.0f, 0.0f)
                    : axis == 1
                        ? glm::vec3(0.0f, toMin <= toMax ? -1.0f : 1.0f, 0.0f)
                        : glm::vec3(0.0f, 0.0f, toMin <= toMax ? -1.0f : 1.0f);
                if (distance < bestDistance ||
                    (distance == bestDistance && entityPtr->GetID() < bestID)) {
                    bestDistance = distance;
                    bestNormal = normal;
                    bestID = entityPtr->GetID();
                    foundOverlap = true;
                }
            }
        }
        if (!foundOverlap) break;
        result.position += bestNormal * (bestDistance + kCharacterSkin);
        const float intoSurface = glm::dot(result.velocity, bestNormal);
        if (intoSurface < 0.0f) result.velocity -= bestNormal * intoSurface;
        if (bestNormal.y > 0.5f) result.grounded = true;
        if (bestNormal.y < -0.5f) result.hitCeiling = true;
    }
    glm::vec3 remaining = result.velocity * deltaTime;
    constexpr int kMaxSlideIterations = 4;
    for (int iteration = 0; iteration < kMaxSlideIterations; ++iteration) {
        const float distance = glm::length(remaining);
        if (distance <= kEpsilon) break;
        const glm::vec3 direction = remaining / distance;
        float closest = distance;
        glm::vec3 hitNormal(0.0f);
        EntityID hitID = std::numeric_limits<EntityID>::max();
        Entity* hitEntity = nullptr;
        bool found = false;
        for (const auto& entityPtr : m_Scene->GetEntities()) {
            if (entityPtr->GetHandle() == ignored) continue;
            const auto* collider = entityPtr->GetComponent<BoxCollider>();
            if (!collider || collider->isTrigger) continue;
            if (collider->shape == BoxCollider::Shape::Sphere) {
                glm::vec3 center; float radius, time;
                const AABB character{result.position-extent,result.position+extent};
                if (!WorldSphere(*entityPtr,*collider,center,radius) ||
                    !SweepSphereAABB(center,-direction,radius,character,closest,time)) continue;
                const auto impact=result.position+direction*time;
                const auto point=glm::clamp(center,impact-extent,impact+extent);
                glm::vec3 normal=point-center;
                const float length=glm::length(normal);
                if(length>kEpsilon) normal/=length;
                else { float depth; glm::vec3 unused; SphereBox(center,radius,impact-extent,impact+extent,unused,normal,depth); normal=-normal; }
                if (!(time<=kEpsilon && glm::dot(direction,normal)>=-kEpsilon) &&
                    (time<closest || (!found && time==closest) || (time==closest && entityPtr->GetID()<hitID))) {
                    closest=time; hitNormal=normal; hitID=entityPtr->GetID(); hitEntity=entityPtr.get(); found=true;
                }
                continue;
            }
            if (collider->shape == BoxCollider::Shape::Ramp) {
                std::array<ConvexPlane, 6> planes;
                if (!BuildExpandedRampPlanes(*entityPtr, *collider, extent, planes))
                    continue;
                float time = 0.0f;
                glm::vec3 normal(0.0f);
                if (RayConvex(result.position, direction, planes, closest,
                              time, normal) &&
                    !(time <= kEpsilon &&
                      glm::dot(direction, normal) >= -kEpsilon) &&
                    (time < closest || (!found && time == closest) ||
                     (time == closest && entityPtr->GetID() < hitID))) {
                    closest = time;
                    hitNormal = normal;
                    hitID = entityPtr->GetID();
                    hitEntity = entityPtr.get();
                    found = true;
                }
                continue;
            }
            AABB expanded = WorldAABB(*entityPtr, *collider);
            if (!IsFinite(expanded.min) || !IsFinite(expanded.max)) continue;
            expanded.min -= extent;
            expanded.max += extent;
            float time = 0.0f;
            glm::vec3 normal(0.0f);
            if (RayAABB(result.position, direction, expanded, closest, time, &normal) &&
                !(time <= kEpsilon && glm::dot(direction, normal) >= -kEpsilon) &&
                (time < closest || (!found && time == closest) ||
                 (time == closest && entityPtr->GetID() < hitID))) {
                closest = time;
                hitNormal = normal;
                hitID = entityPtr->GetID();
                hitEntity = entityPtr.get();
                found = true;
            }
        }
        if (!found) { result.position += remaining; break; }
        // A finite-mass player transfers a bounded contact impulse, never
        // teleports objects through walls. Static/kinematic/opt-out bodies block.
        if (pushDynamicBodies && hitEntity && std::isfinite(characterMass) && characterMass>0 && std::abs(hitNormal.y)<0.7f) {
            auto* body=hitEntity->GetComponent<RigidBody>();
            const float inverse=InverseMass(body);
            if(body && body->canBePushed && inverse>0 && IsFinite(body->velocity)) {
                const float closing=std::max(0.f,-glm::dot(result.velocity-body->velocity,hitNormal));
                const auto impulse=-hitNormal*(closing/(inverse+1/characterMass));
                body->velocity+=impulse*inverse;
            }
        }
        if (hitNormal.y > 0.0f && hitNormal.y < kMinWalkableNormalY) {
            const glm::vec2 horizontal(hitNormal.x, hitNormal.z);
            const float horizontalLength = glm::length(horizontal);
            if (horizontalLength > kEpsilon)
                hitNormal = glm::vec3(horizontal.x / horizontalLength, 0.0f,
                                      horizontal.y / horizontalLength);
        }
        const float safeDistance = std::max(0.0f, closest - kCharacterSkin);
        result.position += direction * safeDistance;
        const glm::vec3 untraveled = direction * (distance - safeDistance);
        if (hitNormal.y > 0.5f) result.grounded = true;
        if (hitNormal.y < -0.5f) result.hitCeiling = true;
        const float intoSurface = glm::dot(result.velocity, hitNormal);
        if (intoSurface < 0.0f) result.velocity -= hitNormal * intoSurface;
        remaining = untraveled - hitNormal * std::min(0.0f, glm::dot(untraveled, hitNormal));
    }

    // Stable ground probe allows zero-horizontal-motion frames to remain grounded.
    if (!result.grounded) {
        const glm::vec3 down(0.0f, -1.0f, 0.0f);
        for (const auto& entityPtr : m_Scene->GetEntities()) {
            if (entityPtr->GetHandle() == ignored) continue;
            const auto* collider = entityPtr->GetComponent<BoxCollider>();
            if (!collider || collider->isTrigger) continue;
            if (collider->shape == BoxCollider::Shape::Sphere) {
                glm::vec3 center; float radius,time;
                const AABB character{result.position-extent,result.position+extent};
                if (WorldSphere(*entityPtr,*collider,center,radius) &&
                    SweepSphereAABB(center,-down,radius,character,2*kCharacterSkin,time)) {
                    const auto impact=result.position+down*time;
                    const auto point=glm::clamp(center,impact-extent,impact+extent);
                    const float length=glm::length(point-center);
                    if (length>kEpsilon && (point.y-center.y)/length>=kMinWalkableNormalY) {
                        result.grounded=true; break;
                    }
                }
                continue;
            }
            if (collider->shape == BoxCollider::Shape::Ramp) {
                std::array<ConvexPlane, 6> planes;
                if (!BuildExpandedRampPlanes(*entityPtr, *collider, extent, planes))
                    continue;
                float time = 0.0f;
                glm::vec3 normal(0.0f);
                if (RayConvex(result.position, down, planes,
                              2.0f * kCharacterSkin, time, normal) &&
                    normal.y >= kMinWalkableNormalY) {
                    result.grounded = true;
                    break;
                }
                continue;
            }
            AABB expanded = WorldAABB(*entityPtr, *collider);
            if (!IsFinite(expanded.min) || !IsFinite(expanded.max)) continue;
            expanded.min -= extent;
            expanded.max += extent;
            float time = 0.0f;
            glm::vec3 normal(0.0f);
            if (RayAABB(result.position, down, expanded, 2.0f * kCharacterSkin,
                        time, &normal) && normal.y > 0.5f) {
                result.grounded = true;
                break;
            }
        }
    }
    return result;
}

} // namespace Archura
