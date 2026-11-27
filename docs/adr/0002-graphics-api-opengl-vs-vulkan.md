# ADR-0002: Graphics Backend Direction (OpenGL 4.x vs. Vulkan)

- **Status:** Proposed (Awaiting Approval)
- **Date:** 2026-11-27
- **Scope:** `src/rendering/GraphicsAPI.h`, `src/rendering/GraphicsAPI.cpp`, `src/rendering/Renderer.cpp`, `src/game/RenderSystem.cpp`, `src/launcher/Launcher.cpp`

## Context

Source inspection confirms that `Archura::GraphicsAPI` defines `Auto`, `OpenGL`, and `Vulkan` options (`src/rendering/GraphicsAPI.h`), with preference persistence, CLI flags (`--graphics=vulkan`, `--no-graphics-fallback`), and launcher selection. However:

- `IsGraphicsAPICompiled(GraphicsAPI::Vulkan)` returns `false` unless `ARCHURA_HAS_VULKAN_BACKEND` is defined, and no Vulkan SDK, device, swapchain, pipeline, or render backend exists anywhere in `src/`.
- `Archura.Startup.UnsupportedBackend` (`tests` / `CMakeLists.txt`) explicitly asserts that launching with `--graphics=vulkan --no-graphics-fallback` fails.
- The active renderer (`src/rendering/`, `src/game/RenderSystem.cpp`, `src/rendering/PostProcess.cpp`) uses OpenGL via GLAD and ImGui's OpenGL3 backend, and still has high-value OpenGL optimization work pending in WS-4 (persistent render batches, true 6-plane frustum culling, GPU timer queries, shared instance buffers, and cascaded shadow maps).

## Options Considered

1. **Stay on OpenGL 4.x as the Sole Production Backend (Recommended):**
   - Pros: Enables immediate focus on WS-4 bottlenecks (draw/upload reduction, frustum culling, GPU telemetry, CSM, async asset decode) with existing tooling and tests. Avoids maintaining two parallel shader/resource pipelines.
   - Cons: No Vulkan compute/explicit-sync benefits on modern drivers or Apple/MoltenVK path.
2. **Build a Parallel Vulkan Backend Now:**
   - Pros: Explicit command buffers, descriptor control, modern API alignment.
   - Cons: Multi-month rewrite across `Mesh`, `Texture`, `Shader`, `PostProcess`, `Skybox`, `Terrain`, `GPUParticleSystem`, `RenderSystem`, and `ImGuiLayer`; delays WS-1/WS-2/WS-3/WS-4 stabilization without a measured GPU bottleneck justifying the cost.

## Proposal

1. **Standardize on OpenGL 4.x** for the 1.x stabilization roadmap until WS-4 telemetry, culling, persistent batching, and cascaded shadow maps are implemented and measured.
2. **Honest Surface Policy:** Keep `IsGraphicsAPICompiled(GraphicsAPI::Vulkan) == false` and update UI/CLI help (`Launcher.cpp`, docs) so Vulkan is not presented as an available runtime backend, or deprecate `GraphicsAPI::Vulkan` until an actual RHI boundary is designed.
3. Revisit Vulkan only after OpenGL GPU timer queries demonstrate driver-side overhead that batching and persistent buffers cannot resolve.
