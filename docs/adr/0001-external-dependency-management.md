# ADR-0001: External Dependency Management Strategy

- **Status:** Proposed (Awaiting Approval)
- **Date:** 2026-11-27
- **Scope:** `external/`, `CMakeLists.txt`, `cmake/dependency-pins.json`, `tools/check_build_dependencies.py`

## Context

A direct inventory of `external/` on `main` shows **6,593 tracked/local files totaling 600.16 MB** across 11 directories:

| Directory | Files | Size (MB) | Notes |
| --- | ---: | ---: | --- |
| `mono` | 5,592 | 562.70 | Headers, `.lib`, class libraries (`mscorlib.dll` etc.); `mono-2.0-sgen.dll` is untracked/ignored |
| `SDL2` | 147 | 20.97 | Windows x64 headers, import libs, and `SDL2.dll` (2.30.9) |
| `imgui` | 177 | 5.64 | Upstream source + `ARCHURA_VENDOR.md` |
| `SDL2_ttf` | 17 | 5.32 | Windows x64 headers, import lib, and `SDL2_ttf.dll` (2.22.0) |
| `glm` | 645 | 2.95 | Header-only math library |
| `ufbx` | 2 | 1.34 | Single-translation-unit FBX loader |
| `stb` | 2 | 0.46 | Header-only image loader |
| `dr_wav` | 1 | 0.36 | Header-only WAV decoder |
| `glad` | 3 | 0.32 | Generated OpenGL loader |
| `SDL2_net` | 5 | 0.07 | Windows x64 headers/lib/DLL (2.2.0) |
| `fast_obj` | 2 | 0.03 | Header-only OBJ loader |

Keeping 600+ MB (over 93% of which is Mono) inside the primary Git repository slows cloning, forces Windows-specific prebuilt binaries onto Linux/macOS checkouts, and leaves `external/mono/bin/mono-2.0-sgen.dll` unpinned in Git. At the same time, offline reproducibility and `cmake/dependency-pins.json` SHA-256 verification are valued by this project.

## Options Considered

1. **Status Quo (Full Vendoring in `external/`):**
   - Pros: Zero network dependency during Windows builds; works offline immediately.
   - Cons: 600 MB repo bloat; Windows x64 `.lib`/`.dll` binaries do not support Linux/macOS graphical builds; Mono runtime DLL remains untracked.
2. **CMake `FetchContent` for Everything:**
   - Pros: Clean Git history, explicit version/hash pins in CMake.
   - Cons: Slow clean configures, requires internet or pre-populated cache, complex to build Mono from source on Windows.
3. **Git Submodules:**
   - Pros: Lightweight parent repo.
   - Cons: Poor developer ergonomics (`--recursive` mistakes), still does not provide prebuilt Windows Mono binaries cleanly.
4. **Hybrid Strategy (Recommended):**
   - Keep lightweight, portable C/header-only libraries vendored (`dr_wav`, `fast_obj`, `glad`, `stb`, `ufbx`, `imgui` — ~8.45 MB total across ~187 files).
   - Migrate `SDL2`, `SDL2_ttf`, `SDL2_net`, and `glm` to `vcpkg` manifest mode (`vcpkg.json`) with `find_package(...)` fallback to `external/` during transition.
   - Provision the Mono runtime SDK via a pinned, SHA-256-verified archive fetched by a dedicated setup script (outside Git history), while retaining `tools/check_build_dependencies.py` as the verification gate.

## Decision & Next Steps

No files under `external/` are modified by this ADR. Upon approval:
1. Introduce `vcpkg.json` and dual `find_package` / `external/` discovery in `CMakeLists.txt`.
2. Add a pinned Mono SDK bootstrap script with SHA-256 and provenance checks.
3. Remove heavy binary SDK directories from Git tracking in a dedicated cleanup PR after CI passes on both Windows and Linux.
