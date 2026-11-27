#include "ecs/Component.h"
#include "ecs/Entity.h"
#include "game/PhysicsSystem.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

namespace {

struct ScenarioResult {
    std::string name;
    std::size_t entities = 0;
    std::size_t dynamicBodies = 0;
    int steps = 0;
    std::size_t contactsEnd = 0;
    double meanMs = 0.0;
    double p50Ms = 0.0;
    double p95Ms = 0.0;
    double p99Ms = 0.0;
    Archura::PhysicsSystem::StepProfile lastProfile{};
};

double PercentileSorted(const std::vector<double>& sorted, double fraction) {
    if (sorted.empty()) {
        return 0.0;
    }
    const std::size_t index = static_cast<std::size_t>(
        std::ceil(fraction * static_cast<double>(sorted.size())));
    const std::size_t clamped = std::min(sorted.size() - 1, index == 0 ? 0 : index - 1);
    return sorted[clamped];
}

ScenarioResult RunGridScenario(const std::string& name,
                               std::size_t totalEntities,
                               int measuredSteps,
                               bool denseContacts) {
    Archura::Scene scene(name);
    const std::size_t cols = static_cast<std::size_t>(
        std::ceil(std::sqrt(static_cast<double>(totalEntities))));
    const float spacing = denseContacts ? 1.05f : 2.5f;

    std::size_t dynamicCount = 0;
    for (std::size_t i = 0; i < totalEntities; ++i) {
        const std::size_t row = i / cols;
        const std::size_t col = i % cols;
        const float staggerX = static_cast<float>(row) * 0.013f;
        const float x = static_cast<float>(col) * spacing + staggerX;
        const float z = static_cast<float>(row) * spacing;

        auto* entity = scene.CreateEntity(name + "_" + std::to_string(i));
        auto* transform = entity->GetComponent<Archura::Transform>();
        auto* collider = entity->AddComponent<Archura::BoxCollider>();

        const bool isDynamic = (i % 10 == 0);
        if (isDynamic) {
            ++dynamicCount;
            transform->position = glm::vec3(x, denseContacts ? 0.55f : 0.95f, z);
            if ((i / 10) % 2 == 0) {
                collider->shape = Archura::BoxCollider::Shape::Sphere;
                collider->radius = 0.5f;
            } else {
                collider->shape = Archura::BoxCollider::Shape::Box;
                collider->size = glm::vec3(1.0f);
            }
            auto* body = entity->AddComponent<Archura::RigidBody>();
            body->mass = 1.0f;
            body->useGravity = true;
            body->restitution = 0.2f;
            body->friction = 0.6f;
            body->velocity = glm::vec3(0.25f, -0.5f, -0.15f);
        } else {
            transform->position = glm::vec3(x, -0.5f, z);
            collider->shape = Archura::BoxCollider::Shape::Box;
            collider->size = denseContacts ? glm::vec3(1.2f, 1.0f, 1.2f)
                                           : glm::vec3(2.0f, 1.0f, 2.0f);
        }
    }

    Archura::PhysicsSystem physics;
    physics.Init(&scene);
    physics.SetFixedTimeStep(1.0f / 60.0f);
    physics.SetMaxSubsteps(1);

    constexpr float kStepDt = 1.0f / 60.0f;
    constexpr int kWarmupSteps = 3;
    for (int i = 0; i < kWarmupSteps; ++i) {
        physics.Update(kStepDt);
    }

    std::vector<double> samplesMs;
    samplesMs.reserve(static_cast<std::size_t>(measuredSteps));
    for (int i = 0; i < measuredSteps; ++i) {
        const auto start = std::chrono::steady_clock::now();
        physics.Update(kStepDt);
        const auto end = std::chrono::steady_clock::now();
        samplesMs.push_back(
            std::chrono::duration<double, std::milli>(end - start).count());
    }

    const std::size_t contactsEnd = physics.GetActiveContactCount();
    const auto lastProfile = physics.GetLastStepProfile();
    physics.Shutdown();

    const double totalMs = std::accumulate(samplesMs.begin(), samplesMs.end(), 0.0);
    std::sort(samplesMs.begin(), samplesMs.end());

    ScenarioResult result;
    result.name = name;
    result.entities = totalEntities;
    result.dynamicBodies = dynamicCount;
    result.steps = measuredSteps;
    result.contactsEnd = contactsEnd;
    result.meanMs = totalMs / static_cast<double>(measuredSteps);
    result.p50Ms = PercentileSorted(samplesMs, 0.50);
    result.p95Ms = PercentileSorted(samplesMs, 0.95);
    result.p99Ms = PercentileSorted(samplesMs, 0.99);
    result.lastProfile = lastProfile;
    return result;
}

} // namespace

int main() {
    const std::vector<ScenarioResult> results = {
        RunGridScenario("grid_1k", 1000, 60, false),
        RunGridScenario("grid_10k", 10000, 20, false),
        RunGridScenario("grid_50k", 50000, 10, false),
        RunGridScenario("dense_1k", 1000, 60, true),
    };

    std::cout << std::fixed << std::setprecision(4);
    for (const auto& r : results) {
        std::cout << "scenario=" << r.name
                  << " entities=" << r.entities
                  << " dynamic=" << r.dynamicBodies
                  << " steps=" << r.steps
                  << " contacts_end=" << r.contactsEnd
                  << " mean_ms=" << r.meanMs
                  << " p50_ms=" << r.p50Ms
                  << " p95_ms=" << r.p95Ms
                  << " p99_ms=" << r.p99Ms
                  << " integrate_ms=" << r.lastProfile.integrateMs
                  << " broadphase_ms=" << r.lastProfile.broadphaseMs
                  << " narrow_solver_ms=" << r.lastProfile.narrowphaseSolverMs
                  << " dispatch_ms=" << r.lastProfile.dispatchMs
                  << " candidates=" << r.lastProfile.pairCandidates << '\n';
    }
    return 0;
}
