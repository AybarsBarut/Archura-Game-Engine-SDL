# Performance Baseline

Measured baseline recordings for Archura Game Engine SDL. Every number below comes from compiling and running the checked-in benchmark targets on the hardware and commit documented in the run metadata. No FPS or runtime speedups are extrapolated beyond what these isolated benchmarks measure.

## Run Metadata

- **Date:** 2026-11-27
- **Baseline Commit:** `5073a98`
- **OS:** Windows (x64)
- **CPU:** 12th Gen Intel(R) Core(TM) i7-12700H (14 cores, 20 logical processors)
- **Compiler / Configuration:** MSVC 19.44.35225.0 (Visual Studio 17 2022), Release (`/O2 /Ob2 /Oi /Ot /GL`, `/LTCG`)

## Reproduction Commands

```powershell
cmake -S . -B build/benchmarks-release -G "Visual Studio 17 2022" -A x64 `
  -DARCHURA_HEADLESS_ONLY=ON -DARCHURA_BUILD_RUNTIME=OFF -DBUILD_TESTING=OFF `
  -DARCHURA_BUILD_LOOP_BENCHMARK=ON -DARCHURA_BUILD_MEMORY_BENCHMARKS=ON `
  -DARCHURA_BUILD_ECS_BENCHMARKS=ON -DARCHURA_BUILD_PHYSICS_BENCHMARKS=ON
cmake --build build/benchmarks-release --config Release --parallel 4

.\build\benchmarks-release\Release\ArchuraGameLoopBenchmark.exe
.\build\benchmarks-release\bin\Release\ArchuraAllocatorBenchmark.exe
.\build\benchmarks-release\bin\Release\ArchuraECSStorageBenchmark.exe
.\build\benchmarks-release\bin\Release\ArchuraPhysicsBenchmark.exe
```

## 1. Physics System (`ArchuraPhysicsBenchmark`)

Source: [PhysicsBenchmark.cpp](../benchmarks/PhysicsBenchmark.cpp)

Deterministic X-Z grid scenarios with 90% static box colliders and 10% dynamic bodies (alternating spheres and boxes), fixed step `1/60 s`, 1 substep cap, 3 warmup steps before measurement.

| Scenario | Entities | Dynamic Bodies | Measured Steps | Active Contacts (End) | Mean (ms) | P50 (ms) | P95 (ms) | P99 (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `grid_1k` | 1,000 | 100 | 60 | 0 | 1.1651 | 1.1044 | 1.6511 | 1.9919 |
| `grid_10k` | 10,000 | 1,000 | 20 | 0 | 42.6551 | 42.7070 | 44.5697 | 45.0795 |
| `grid_50k` | 50,000 | 5,000 | 10 | 0 | 522.1010 | 512.8887 | 549.6238 | 549.6238 |
| `dense_1k` | 1,000 | 100 | 60 | 180 | 2.3182 | 2.2773 | 2.5742 | 2.9858 |

**Observed Scaling Notes:**
- Stepping from 1,000 to 10,000 entities (10x) increases mean step cost by ~36.6x (`1.1651 ms` to `42.6551 ms`); stepping from 10,000 to 50,000 entities (5x) increases mean step cost by ~12.2x (`42.6551 ms` to `522.1010 ms`).
- Main suspected contributors in `src/game/PhysicsSystem.cpp` (subject to per-phase instrumentation in WS-2): full `BuildProxies()` rebuild and `std::sort` every substep, per-entity `GetWorldTransform()` without hierarchy matrix caching, `Entity::GetComponent<>` hash lookups inside `DetectAndResolve`, and `std::unordered_map<Pair, Contact>` allocations.

## 2. ECS Storage Microbenchmark (`ArchuraECSStorageBenchmark`)

Source: [ECSStorageBenchmark.cpp](../benchmarks/ECSStorageBenchmark.cpp)

250,000 transforms integrated over 128 iterations (`dt = 1/128 s`), comparing AoS `std::vector<AoSTransform>` vs. SSE-vectorized `ComponentStorage<Transform>` SoA layout.

| Benchmark Variant | Measured Time (ms) | Speedup vs. AoS |
| --- | ---: | ---: |
| AoS transform update | 67.892 | 1.000x |
| SoA batch update (SSE) | 20.520 | 3.309x |

*Caveat:* `ComponentStorage<Transform>` is not yet wired into live `RenderSystem` or `PhysicsSystem::Integrate` hot paths; this measures the isolated storage kernel only.

## 3. Memory Allocator Microbenchmark (`ArchuraAllocatorBenchmark`)

Source: [AllocatorBenchmark.cpp](../benchmarks/AllocatorBenchmark.cpp)

1,000,000 sequential create/destroy operations of a 44-byte `ParticleLike` struct in Release (`MemoryTracker` compiled to no-op outside `ARCHURA_DEBUG`).

| Allocator | Measured Time (ms) | Speedup vs. `new`/`delete` |
| --- | ---: | ---: |
| Standard `new`/`delete` | 63.644 | 1.000x |
| `PoolAllocator<ParticleLike, 1000000>` | 11.616 | 5.479x |

## 4. Fixed-Step Game Loop Harness (`ArchuraGameLoopBenchmark`)

Source: [GameLoopBenchmark.cpp](../benchmarks/GameLoopBenchmark.cpp)

Synthetic callback scheduling overhead over 131,072 frames (2,048 batches x 64 frames) with empty `fixedTick`/`render` callbacks. Excludes scene work, GPU submission, socket I/O, and vsync/pacing.

| Simulated FPS | Frames | Fixed Ticks (128 Hz) | Dropped Seconds | P50 (us/frame) | P95 (us/frame) | P99 (us/frame) |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 30 | 131,072 | 559,240 | 0 | 0.0140625 | 0.015625 | 0.015625 |
| 60 | 131,072 | 279,620 | 0 | 0.0125 | 0.0140625 | 0.0140625 |
| 120 | 131,072 | 139,810 | 0 | 0.009375 | 0.0109375 | 0.0109375 |
| 144 | 131,072 | 116,508 | 0 | 0.0078125 | 0.009375 | 0.009375 |
| 240 | 131,072 | 69,905 | 0 | 0.0078125 | 0.009375 | 0.009375 |

## Phase 2 Before / After Comparison (2026-11-27)

Measured on the same machine (`12th Gen Intel(R) Core(TM) i7-12700H`, Windows x64, MSVC 19.44 Release) across each Phase 2 performance commit:

- **Baseline (`5073a98`):** `unordered_map<type_index, ...>` components, uncached recursive `GetWorldTransform()`, full `BuildProxies()` rebuild + `std::sort` per substep, `Scene::GetEntity()` lookups in SAP, `unordered_map` contacts.
- **WU4 (`c80bd3b`):** O(1) compile-time component ID vector + cached `Entity::GetWorldTransform()`.
- **WU5 (`ce1deb8`):** Persistent SAP `m_Proxies` with direct component pointers, temporal-coherence insertion sort, Y/Z early-out, flat sorted contact store, and per-phase `StepProfile`.
- **WU6 (`607560d`):** Added `BoxCollider::layer` / `mask` filtering in broadphase/queries.

### Physics Step Mean & Tail Latency (`ArchuraPhysicsBenchmark` Release)

| Scenario | Baseline Mean (`5073a98`) | After WU4 (`c80bd3b`) | After WU5 (`ce1deb8`) | After WU6 (`607560d`) | Baseline P99 | Final P99 (`607560d`) | Total Mean Speedup |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `grid_1k` (N=1,000) | 1.1651 ms | 0.4777 ms | 0.1097 ms | 0.1273 ms | 1.9919 ms | 0.3060 ms | 9.15x |
| `grid_10k` (N=10,000) | 42.6551 ms | 20.9469 ms | 4.7129 ms | 3.2696 ms | 45.0795 ms | 6.4760 ms | 13.05x |
| `grid_50k` (N=50,000) | 522.1010 ms | 697.2914 ms | 55.7004 ms | 31.5638 ms | 549.6238 ms | 36.0324 ms | 16.54x |
| `dense_1k` (N=1,000, 180 contacts) | 2.3182 ms | 3.0369 ms | 0.2502 ms | 0.2779 ms | 2.9858 ms | 0.4701 ms | 8.34x |

### Final Last-Step Phase Breakdown (`607560d`)

| Scenario | `integrate_ms` | `broadphase_ms` | `narrow_solver_ms` | `dispatch_ms` | `candidates` | `contacts_end` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `grid_1k` | 0.0075 | 0.0617 | 0.0239 | 0.0000 | 0 | 0 |
| `grid_10k` | 0.1854 | 1.5857 | 1.0209 | 0.0006 | 0 | 0 |
| `grid_50k` | 0.9749 | 10.3427 | 13.5684 | 0.0011 | 0 | 0 |
| `dense_1k` | 0.0269 | 0.0594 | 0.1195 | 0.0057 | 344 | 180 |
