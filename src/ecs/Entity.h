#pragma once

#include "Component.h"

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Archura {

using EntityID = uint32_t;
using EntityGeneration = uint32_t;

class Scene;

namespace Detail {
inline size_t NextComponentTypeID() noexcept {
  static std::atomic<size_t> nextId{0};
  return nextId.fetch_add(1, std::memory_order_relaxed);
}

template <typename T> inline size_t ComponentTypeID() noexcept {
  static const size_t id = NextComponentTypeID();
  return id;
}
} // namespace Detail

// Persistent identities describe the final graph, including entities staged
// with temporary identities. An unspecified sibling position appends the child.
struct EntityParentLink {
  std::string childPersistentID;
  std::string parentPersistentID;
  size_t siblingIndex = std::numeric_limits<size_t>::max();
};

// Ownership is independent of display names. Scene content is authored unless
// the application explicitly marks a bootstrap/runtime service entity.
enum class EntityOwnership : uint8_t { Authored, Engine };

// Generation-checked runtime reference. EntityID remains available to legacy
// call sites, but long-lived live references use this handle. Serialized scene
// references use Entity::GetPersistentID instead; loading never revives handles.
struct EntityHandle final {
  EntityID id = 0;
  EntityGeneration generation = 0;

  constexpr explicit operator bool() const noexcept {
    return id != 0 && generation != 0;
  }
  constexpr uint64_t Value() const noexcept {
    return (static_cast<uint64_t>(generation) << 32U) | id;
  }
  static constexpr EntityHandle FromValue(uint64_t value) noexcept {
    return EntityHandle{static_cast<EntityID>(value),
                        static_cast<EntityGeneration>(value >> 32U)};
  }

  friend constexpr bool operator==(EntityHandle lhs,
                                   EntityHandle rhs) noexcept {
    return lhs.id == rhs.id && lhs.generation == rhs.generation;
  }
  friend constexpr bool operator!=(EntityHandle lhs,
                                   EntityHandle rhs) noexcept {
    return !(lhs == rhs);
  }
};

class Entity final {
public:
  Entity(EntityHandle handle, std::string name = "Entity",
         Scene *owner = nullptr);
  Entity(EntityID id, const std::string &name = "Entity")
      : Entity(EntityHandle{id, 1}, name) {}
  ~Entity() noexcept;

  Entity(const Entity &) = delete;
  Entity &operator=(const Entity &) = delete;
  Entity(Entity &&) = delete;
  Entity &operator=(Entity &&) = delete;

  EntityID GetID() const noexcept { return m_Handle.id; }
  EntityHandle GetHandle() const noexcept { return m_Handle; }
  const std::string& GetPersistentID() const noexcept { return m_PersistentID; }
  static bool IsValidPersistentID(std::string_view value) noexcept;
  Scene* GetScene() noexcept { return m_Owner; }
  const Scene* GetScene() const noexcept { return m_Owner; }
  const std::string &GetName() const noexcept { return m_Name; }
  void SetName(std::string name) { m_Name = std::move(name); }
  EntityOwnership GetOwnership() const noexcept { return m_Ownership; }
  void SetOwnership(EntityOwnership ownership) noexcept { m_Ownership = ownership; }
  bool IsEngineOwned() const noexcept { return m_Ownership == EntityOwnership::Engine; }

  size_t GetComponentCount() const noexcept { return m_ComponentCount; }

  // Hierarchy is non-owning. Cycles, self-parenting and duplicate children are
  // rejected. The Scene owns all Entity lifetimes.
  bool TrySetParent(Entity *parent);
  void SetParent(Entity *parent) { (void)TrySetParent(parent); }
  Entity *GetParent() const noexcept { return m_Parent; }
  const std::vector<Entity *> &GetChildren() const noexcept { return m_Children; }

  glm::mat4 GetWorldTransform() const;

  template <typename T, typename... Args> T *AddComponent(Args &&...args) {
    static_assert(std::is_base_of<Component, T>::value,
                  "ECS components must derive from Archura::Component");
    const size_t id = Detail::ComponentTypeID<T>();
    if (id < m_Components.size() && m_Components[id])
      return static_cast<T *>(m_Components[id].get());

    // Construct and grow storage before mutating component state so allocation
    // failure leaves the entity unchanged (strong exception guarantee).
    auto component = std::make_unique<T>(std::forward<Args>(args)...);
    if (id >= m_Components.size())
      m_Components.resize(id + 1);
    T *result = component.get();
    m_Components[id] = std::move(component);
    ++m_ComponentCount;
    NotifySceneComponentChanged();
    return result;
  }

  template <typename T> T *GetComponent() noexcept {
    static_assert(std::is_base_of<Component, T>::value,
                  "ECS components must derive from Archura::Component");
    const size_t id = Detail::ComponentTypeID<T>();
    return id < m_Components.size() ? static_cast<T *>(m_Components[id].get())
                                    : nullptr;
  }

  template <typename T> const T *GetComponent() const noexcept {
    static_assert(std::is_base_of<Component, T>::value,
                  "ECS components must derive from Archura::Component");
    const size_t id = Detail::ComponentTypeID<T>();
    return id < m_Components.size()
               ? static_cast<const T *>(m_Components[id].get())
               : nullptr;
  }

  template <typename T> bool HasComponent() const noexcept {
    return GetComponent<T>() != nullptr;
  }

  template <typename T> bool RemoveComponent() noexcept {
    static_assert(std::is_base_of<Component, T>::value,
                  "ECS components must derive from Archura::Component");
    const size_t id = Detail::ComponentTypeID<T>();
    if (id >= m_Components.size() || !m_Components[id])
      return false;
    m_Components[id].reset();
    --m_ComponentCount;
    NotifySceneComponentChanged();
    return true;
  }

private:
  friend class Scene;
  bool IsAncestorOf(const Entity *candidate) const noexcept;
  void DetachHierarchy() noexcept;
  void InvalidateWorldTransformCache() noexcept { m_CachedValid = false; }
  void NotifySceneComponentChanged() noexcept;

  EntityHandle m_Handle;
  std::string m_PersistentID;
  Scene *m_Owner = nullptr;
  std::string m_Name;
  EntityOwnership m_Ownership = EntityOwnership::Authored;
  Entity *m_Parent = nullptr;
  std::vector<Entity *> m_Children;
  std::vector<std::unique_ptr<Component>> m_Components;
  size_t m_ComponentCount = 0;

  mutable bool m_CachedValid = false;
  mutable bool m_CachedHasTransform = false;
  mutable glm::vec3 m_CachedPosition{0.0f};
  mutable glm::vec3 m_CachedRotation{0.0f};
  mutable glm::vec3 m_CachedScale{1.0f};
  mutable glm::mat4 m_CachedLocal{1.0f};
  mutable glm::mat4 m_CachedWorld{1.0f};
  mutable uint64_t m_CachedWorldVersion = 0;
  mutable const Entity *m_CachedParent = nullptr;
  mutable uint64_t m_CachedParentVersion = 0;
};

// Scene structural mutation and component access are deliberately main-thread
// affine. Worker systems may operate on their own snapshots, then publish on the
// owner thread. This matches the existing renderer/Mono call graph and avoids
// pretending that returning raw component pointers can be made internally safe.
class Scene final {
public:
  explicit Scene(std::string name = "Default Scene");
  ~Scene() noexcept {
    if (m_LifetimeToken)
      *m_LifetimeToken = nullptr;
  }

  Scene(const Scene &) = delete;
  Scene &operator=(const Scene &) = delete;
  Scene(Scene &&) = delete;
  Scene &operator=(Scene &&) = delete;

  std::weak_ptr<Scene *> GetLifetimeToken() const noexcept {
    return m_LifetimeToken;
  }

  bool OwnsEntityPointer(const Entity *candidate) const noexcept {
    AssertOwnerThread();
    if (!candidate)
      return false;
    for (const auto &entity : m_Entities) {
      if (entity.get() == candidate)
        return !IsPendingDestroy(entity->GetHandle());
    }
    return false;
  }

  Entity *CreateEntity(const std::string &name = "Entity");
  // Prepared replacement commits only after final persistent-ID uniqueness is
  // validated. Empty imported IDs retain generated IDs (legacy migration).
  // Validation may allocate/throw; after deletion begins commit cannot throw.
  bool CommitEntityReplacement(const std::vector<EntityHandle>& replaced,
                               const std::vector<EntityHandle>& staged,
                               const std::vector<std::string>& persistentIDs);
  bool CommitEntityEdit(const std::vector<EntityHandle>& replaced,
                        const std::vector<EntityHandle>& staged,
                        const std::vector<std::string>& persistentIDs,
                        const std::vector<EntityParentLink>& links,
                        const std::vector<std::string>& entityOrder);
  Entity* GetEntityByPersistentID(const std::string& id) noexcept;
  const Entity* GetEntityByPersistentID(const std::string& id) const noexcept;
  bool IsIterating() const noexcept { return m_IterationDepth != 0; }
  bool DestroyEntity(EntityHandle handle);
  bool DestroyEntity(EntityID id);
  Entity *GetEntity(EntityHandle handle) noexcept;
  const Entity *GetEntity(EntityHandle handle) const noexcept;
  Entity *GetEntity(EntityID id) noexcept;
  const Entity *GetEntity(EntityID id) const noexcept;
  bool IsAlive(EntityHandle handle) const noexcept {
    return GetEntity(handle) != nullptr;
  }

  // Snapshot iteration is stable under CreateEntity/DestroyEntity from the
  // callback. New entities are visited next pass and destroyed handles skipped.
  template <typename Fn> void ForEachEntity(Fn &&fn) {
    AssertOwnerThread();
    std::vector<EntityHandle> snapshot;
    snapshot.reserve(m_Entities.size());
    for (const auto &entity : m_Entities)
      snapshot.push_back(entity->GetHandle());
    ++m_IterationDepth;
    try {
      for (const EntityHandle handle : snapshot) {
        if (Entity *entity = GetEntity(handle))
          fn(*entity);
      }
    } catch (...) {
      --m_IterationDepth;
      if (m_IterationDepth == 0)
        FlushPendingDestroy();
      throw;
    }
    --m_IterationDepth;
    if (m_IterationDepth == 0)
      FlushPendingDestroy();
  }

  // Legacy traversal is read-only and invalidated by structural mutation. New
  // systems should prefer ForEachEntity.
  const std::vector<std::unique_ptr<Entity>> &GetEntities() const noexcept {
    AssertOwnerThread();
    return m_Entities;
  }

  const std::string &GetName() const noexcept { return m_Name; }

  bool IsOwnerThread() const noexcept {
    return std::this_thread::get_id() == m_OwnerThread;
  }
  uint64_t GetStructureVersion() const noexcept {
    AssertOwnerThread();
    return m_StructureVersion;
  }

private:
  friend class Entity;
  void BumpStructureVersion() noexcept { ++m_StructureVersion; }
  void AssertOwnerThread() const noexcept {
    assert(IsOwnerThread());
    if (!IsOwnerThread())
      std::terminate();
  }
  bool IsPendingDestroy(EntityHandle handle) const noexcept;
  bool DestroyEntityImmediate(EntityHandle handle) noexcept;
  void FlushPendingDestroy() noexcept;

  std::string m_Name;
  EntityID m_NextEntityID = 1;
  uint64_t m_StructureVersion = 1;
  const std::thread::id m_OwnerThread;
  std::shared_ptr<Scene *> m_LifetimeToken = std::make_shared<Scene *>(this);
  std::vector<std::unique_ptr<Entity>> m_Entities;
  std::unordered_map<EntityID, Entity *> m_EntityIndex;
  std::unordered_map<std::string, Entity *> m_PersistentIndex;
  size_t m_IterationDepth = 0;
  std::vector<EntityHandle> m_PendingDestroy;
};

} // namespace Archura
