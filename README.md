# Archura Game Engine SDL

A C++17 game engine, scene editor, dedicated server, and Mono C# scripting runtime built on SDL2, OpenGL 4.x, ImGui, and an ECS-style scene architecture.

## Feature & Subsystem Status

| Subsystem | Current Verified State | Notes / Open Work |
| --- | --- | --- |
| **Core Loop & Timing** | 128 Hz fixed application step via `GameLoopHarness` (5-tick cap on client, backlog-preserving on server) | Physics runs a separate 60 Hz accumulator; dynamic-body presentation interpolation implemented |
| **ECS & Scene Ownership** | Generation-checked `EntityHandle`, persistent v2 IDs, hierarchy cycle guards, deferred `ForEachEntity` deletion | Components stored in `unordered_map<type_index, unique_ptr<Component>>`; SoA `ComponentStorage<Transform>` exists in parallel |
| **Physics** | Box, Ramp, and Sphere colliders; sweep-and-prune broadphase; 60 Hz step; force-driven object grab; kinematic character query | Uncached `GetWorldTransform()`, no sleeping/warm-start/layers/OBB/capsule collider yet ([baseline](docs/PERFORMANCE.md)) |
| **Rendering** | OpenGL 4.x forward renderer, directional shadow map, HDR/bloom post-process, skybox, terrain | Per-frame batch rebuild, distance culling, no GPU timer queries or CSM yet; `GraphicsAPI::Vulkan` is unimplemented |
| **Networking & Server** | Non-blocking TCP (`NativeSocket` Winsock/POSIX + `StreamFrameParser` v2), 128 Hz `ArchuraServer`, `dm_arena` swept XZ collision, 4-tick snapshot interpolation | No UDP unreliable channel, client prediction, vertical/player collision, combat, or password/RCON auth ([ADR-0003](docs/adr/0003-network-transport-udp-and-control-channel.md)) |
| **Audio** | Windows MCI (`AudioSystem.cpp`) and optional OpenAL Soft (`ARCHURA_OPENAL=OFF`) | Dual backend; OpenAL off by default |
| **Editor & Serialization** | Split editor modules, Play/Stop scene snapshots, atomic saves with `.bak`, transform/hierarchy/component/material undo | `RuntimeUI.h` has no concrete backend yet |
| **Scripting** | Mono 6.12 (`ScriptCore.dll`) lifecycle integrated with Play/Stop | Per-tick `unordered_set` entity scan; API versioning/leak hardening pending |
| **Packaging** | CLI packager (`tools/package_game.py`) + standalone `GameManifest` launcher flow | Stages ~500 MB Mono class library; no editor export UI yet |

## Architecture Overview

```mermaid
flowchart TD
    App["Application (Composition Root, 128 Hz Loop)"] --> Scene["Scene & Entity (EntityHandle, Persistent IDs)"]
    App --> Editor["Editor (Inspector, History, Scene/Project IO)"]
    App --> Physics["PhysicsSystem (60 Hz Accumulator, SAP Broadphase)"]
    App --> Render["RenderSystem & Renderer (OpenGL 4.x, Shadow, PostProcess)"]
    App --> Script["ScriptSystem & ScriptEngine (Mono 4.5 / ScriptCore)"]
    App --> NetClient["GraphicalNetworkSession / NetworkManager (TCP)"]
    Server["ArchuraServer (128 Hz AuthoritativeWorld)"] <-->|StreamFrameParser v2| NetClient
```

## Build Matrix & Quick Start

| Target Scope | Windows x64 (VS 2022) | Linux (Ninja / GCC or Clang) | macOS (Clang) |
| --- | --- | --- | --- |
| Full Editor + OpenGL Runtime (`ArchuraEngine`) | Supported (`windows-x64`, `windows-validation`) | Not supported (bundled `external/` libs target Win64) | Not supported |
| Headless Server, Net Client & Contracts (`ARCHURA_HEADLESS_ONLY=ON`) | Supported | Supported (`linux-headless-debug`, `linux-headless-release`) | Configured in CI (`macos-headless`) |
| SDK-Free Loop Contracts (`ARCHURA_LOOP_TESTS_ONLY=ON`) | Supported (`loop-only`) | Supported | Supported |

### Windows (Full Runtime or Contracts)

Prerequisites: Visual Studio 2022 C++ tools, CMake 3.21+, Python 3.9+, and locally provisioned `external/mono/bin/mono-2.0-sgen.dll` (see [build guide](docs/BUILD_GUIDE.md)).

```powershell
# Build Release engine, server, and launcher via unified entrypoint
.\Build.bat -Configuration Release
.\StartGame_Dev.bat
.\StartGame_Release.bat

# Run auditable local validation
python tools/validate_local.py
python tools/validate_local.py --profile contracts
python tools/validate_local.py --profile loop
```

### Linux (Headless Server & Native Contracts)

```bash
cmake --preset linux-headless-release
cmake --build --preset linux-headless-release
ctest --preset linux-headless-release --output-on-failure
```

## Package a Standalone Game

```powershell
.\Publish_Release.bat -Manifest .\samples\standalone\game.json -Output .\build\packages\MyGame
```

Packaging validates the manifest and asset containment using [package_game.py](tools/package_game.py) and refuses to overwrite existing output directories. See [samples/standalone/game.json](samples/standalone/game.json) and [build guide](docs/BUILD_GUIDE.md).

## Repository Layout

| Directory | Responsibility |
| --- | --- |
| `src/core` | Application composition, loop harness, serialization, memory tracking, job system |
| `src/ecs` | `Entity`, `EntityHandle`, `Component`, `Scene`, `ComponentStorage` (SoA) |
| `src/editor` | Editor UI (`Editor.cpp`, `EditorInspector.cpp`, `EditorHistory.cpp`, `EditorSceneIO.cpp`, `EditorProjectIO.cpp`) |
| `src/game`, `src/network` | Physics, FPS controller, weapons/projectiles, authoritative server world, sockets |
| `src/rendering`, `src/audio`, `src/input`, `src/scripting` | OpenGL rendering, MCI/OpenAL audio, SDL input, Mono C# bridge |
| `src/server`, `src/launcher` | Dedicated server (`ArchuraServer`), headless net client (`ArchuraNetClient`), launcher |
| `tests`, `tests/support/editor` | Native contract tests, Python process tests, opt-in startup smoke fixtures |
| `benchmarks` | Opt-in Release microbenchmarks (`PhysicsBenchmark`, `ECSStorageBenchmark`, `AllocatorBenchmark`, `GameLoopBenchmark`) |
| `cmake`, `tools` | Dependency inventory (`dependency-pins.json`), validation (`validate_local.py`), packaging |
| `docs`, `docs/adr` | Architecture, performance baselines, audit history, and Architecture Decision Records |

## Further Documentation

- [Architecture & Maintenance Boundaries](docs/ARCHITECTURE.md)
- [Build Guide](docs/BUILD_GUIDE.md)
- [Dedicated Server Guide](README_SERVER.md)
- [Performance Baseline](docs/PERFORMANCE.md)
- [Engine Audit](docs/ENGINE_AUDIT.md) and [Stabilization Roadmap](docs/ENGINE_ROADMAP.md)
- [Test Plan](docs/TEST_PLAN.md) and [Editor Readiness](docs/EDITOR_READINESS.md)
- Architecture Decision Records: [ADR-0001 Dependencies](docs/adr/0001-external-dependency-management.md) | [ADR-0002 Graphics API](docs/adr/0002-graphics-api-opengl-vs-vulkan.md) | [ADR-0003 Network Transport](docs/adr/0003-network-transport-udp-and-control-channel.md)
