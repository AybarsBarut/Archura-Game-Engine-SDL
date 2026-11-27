# Engine audit

Reviewed 2026-10-18. This is a source audit; reproduction steps below are required checks, not claims that interactive scenarios ran. Current build/test evidence belongs in `.gauntlet/METRICS.md`. Historical PASS entries do not validate this checkout. Line references describe the inspected baseline and may move during repairs.

## Verified repair cycle — 2026-10-18

MSVC x64 Debug and Release all-target builds succeeded; both CTest runs passed
21/21 tests, including actual OpenGL 16-frame startup and orderly shutdown.
The freshly built baseline passed 14/14 contracts. Headless server help works;
runtime startup correctly exits 2 because SDL_net is unavailable.

Implemented shared JSON/schema validation, staged replacement with rollback,
atomic saves and backups, supported component/hierarchy persistence, mesh
recipes and original model paths. Unsupported components, assigned shaders,
generated textures and edited geometry reject saving. Exact format limits:
[serialization.md](serialization.md).

Undo resolves scene-owned handles. Project panel scans/sorts run on a worker
with immutable snapshots, navigation/manual invalidation and two-second polling.
Release warnings/errors remain visible; startup/loop exceptions produce failure
status. Build presets, dependency diagnostics and BUILD_TESTING gating work.

Follow-up: `.scene` display-name exclusions are replaced by explicit Entity
ownership. The regression first reproduced lost authored Player/Floor entities;
it now verifies their transforms/hierarchy, renamed engine services, repeated
loads, project ownership metadata and legacy/malformed input policies.

GAUNTLET Loop 1 repaired persistent identity: schema v2 stores independent IDs
and parent references, v1/unversioned files migrate, final index uniqueness is
validated before replacing the live scene. Runtime handles remain fresh.
Debug/Release full 21/21 gates include rollback fault injection and depth bounds.

GAUNTLET Loop 2 added real Weapon configuration persistence and strict component
validation; both full builds passed 22/22 tests.

GAUNTLET Loop 3 repaired editor selection lifetime (`EDIT-01`) and the Play/Stop
authored-state boundary (`EDIT-02`): `EditorSelectionState` validates selection
handles and `Scene` lifetime tokens, `RenderSystem::m_IsolationTarget` validates
handles, Edit mode gates gameplay simulation ticks, and `PlayModeSession`
snapshots and transactionally restores the complete authored scene, camera,
controller, Player identity, selection and undo history on Stop after stopping
runtime scripts/audio/physics/projectiles/particles. Both full builds passed
23/23 tests (Debug 2.61 s, Release 2.37 s).

GAUNTLET Loops 4 & 5 repaired aggregate scene reconstruction budgets, project-root
asset path resolution and `..` traversal rejection, canonical texture identity
and `GameBuilderPanel` `assets/models` fallback (`ASSET-01`), audio path
normalization (`AUD-02`) and runtime MCI alias opening / managed playback routing
(`AUD-01`), world-space distance culling and light positions in
`RenderSystem::Update` (`REND-01`), and `Terrain` missing-heightmap leak,
rectangular heightmap grid dimensions, headless GL guards, and horizontal scale /
bounds checks in `Terrain::GetHeightAt` (`TERR-01`). Both full builds pass 23/23
tests (Debug 2.02 s, Release 1.65 s).

Remaining P0/P1: standalone packaging (`PKG-01`), authoritative server simulation
(`NET-01`), render transform interpolation (`TIME-01`), and retained runtime UI
(`UI-01`). Full interactive reopen, texture rendering, managed callbacks, live
audio output and resource-growth acceptance remain untested.

## Prioritized baseline evidence matrix

The matrix records inspected baseline evidence. SER-01/02/03, EDIT-01/02,
ASSET-01, AUD-01/02, REND-01 and TERR-01 have the bounded repairs above.

| ID / priority | Verified source evidence and cause | Reproduction / verification requirement | Status |
|---|---|---|---|
| SER-01 / P0 | `src/core/ProjectSerializer.cpp`, `SerializeEntity`, writes name, ID, local Transform only; loader reconstructs only name/Transform and ignores persisted IDs. Mesh, hierarchy, script, physics and audio state cannot survive. | Round-trip parent/child entities with duplicate names, non-cube/imported meshes, material, light, body, collider and scripts; compare supported properties and asset references. | Repaired for supported native/weapon/audio/mesh/hierarchy schema |
| SER-02 / P0 | `src/core/GameSaveManager.cpp:228`: renderer forces `mesh_type=cube`; `modelPath` is never assigned. Name-based system filtering also excludes user entities named Floor/Player. | Save sphere, capsule, ramp, stairs and OBJ/FBX; reopen and verify exact mesh descriptor/path. Include a user entity named Floor. | Repaired (mesh source recipes + explicit EntityOwnership) |
| SER-03 / P0 | Both loaders parse selected lines rather than complete JSON. Project loader destroys old entities before allocating replacements; rollback removes only new objects. Both writers truncate the destination directly. | Invalid/truncated/compact JSON, unknown types/versions, failed resource construction and failed disk writes must preserve live scene, config and prior file; test backup recovery. | Repaired (bounded JSON preflight, transactional commit, atomic save + .bak, configurable `SceneReconstructionBudget`) |
| EDIT-01 / P0 | `src/editor/Editor.cpp:1974-2007`: undo stores `Entity*`, ignores supplied Scene and dereferences pointer after destruction. Inspector/gizmo/selection also retain raw pointers. | Gizmo-move selected entity, delete, Ctrl+Z; repeat with script deletion and scene reload. Run address diagnostics where available; resolve handles before any access. | Repaired (`TransformUndoHistory` + `EditorSelectionState` + isolation handle validation; covered by CTest) |
| EDIT-02 / P0 | `src/core/Application.cpp:415-425`: Play/Stop callbacks only change cursor/pause. `UpdateGameLogic:726` gates on pause alone, so physics/scripts also run in Edit; authored scene has no snapshot/restore. | Record authored transforms/components, Play, move/spawn/destroy, Stop; compare to original. Repeat 20 cycles, including pause and selected-object deletion. | Repaired (`PlayModeSession` snapshot/restore + Edit simulation gating; 20-cycle CTest passes) |
| NET-01 / P0 | `src/server/server_main.cpp:45-54` pumps transport only; gameplay, world state, collision and snapshots are TODOs. No authoritative multiplayer simulation exists. | One real SDL_net server plus two processes: identities, spawn/despawn, validated movement, snapshots, disconnect cleanup and invalid input rejection. | Graphical camera/remote meshes +shared static dm_arena collision implemented (Loop9); custom levels/vertical physics/combat/auth/prediction remain |
| PKG-01 / P0-P1 | CMake builds Engine/editor, Server and Launcher; no game-only target/startup-scene flow. `GameBuilderPanel` adds scene content; it does not package a game. `Build.bat` archives an executable and a few DLLs. | Build sample game into clean directory; launch from unrelated CWD with source/build folders unavailable; verify script/assets/runtime dependencies and startup scene. | CLI standalone startup/package workflow implemented (Loop 7); editor export UI and clean-OS deployment remain |
| AUD-01 / P1 | `src/scripting/ScriptGlue.cpp:297` sets legacy `AudioSource::isPlaying` only. MCI `AudioSystem::Update` sends volume to an alias but does not open it. OpenAL uses a separate `AudioSourceComponent`, so this managed call does not start that backend either. | Attach configured audio source, invoke C# Play, confirm actual sound/error and native state. Exercise both backends and missing clips. | Repaired in source/CTest (`AudioSystem::Update` opens `sound_<id>`, `ScriptGlue::AudioSource_Play` triggers both `AudioSource` and `AudioSourceComponent`); live audio hardware untested |
| AUD-02 / P1 | `GameBuilderPanel.cpp:277-280` passes `assets/audio/name` to `AudioSystem::PlayOneShot`, which prefixes `assets/audio/` again. MCI volume/status commands run in fixed ticks. | Preview existing clip; rapid one-shots, stop/reload/delete source, category changes; measure MCI work before optimizing. | Path normalization repaired (`AudioSystem::ResolveAudioPath`, covered by CTest); MCI tick cost unmeasured |
| TIME-01 / P1 | `Application.cpp:589,755` computes alpha then discards it; simulation runs 128 Hz while PhysicsSystem internally accumulates 60 Hz. Five application ticks bound each frame but leftover backlog is retained. | Same scripted input at 30/60/120/144/240 render FPS and frame stalls; compare trajectories, cooldown/jump and bounded recovery. Keep simulation transforms unchanged by rendering. | Network presentation implemented/tested (Loop10); local transform interpolation and physics cadence remain |
| ASSET-01 / P1 | `GameBuilderPanel.cpp:319` scans fallback `assets/models`; spawn path at :177 still uses `assets/objects`. ResourceManager caches by caller-supplied name, not canonical asset identity. | Remove objects folder, add OBJ in models, spawn. Also assign two different texture paths with same stem and verify each material. | Repaired (`GameBuilderPanel::ResolveModelSpawnPath` + `CanonicalAssetKey` in `ResourceManager`/`TextureManager`; covered by CTest) |
| TERR-01 / P1 | `Terrain.cpp`: missing-heightmap fallback leaks the object allocated before `stbi_load`. Rectangular images record min(width,height) as query stride while BuildMesh uses width; GetHeightAt ignores horizontal scale. | Missing image repeated load; asymmetric rectangular heightmap and non-unit X/Z scale: compare sampled heights to rendered mesh. Validate grid dimensions before allocation/division. | Repaired (leak eliminated, `m_Cols`/`m_Rows` stored, headless GL guarded, `GetHeightAt` applies `scale.x`/`scale.z` and bounds check; covered by CTest) |
| REND-01 / P1 | `RenderSystem.cpp:194` distance culling uses local position although draw matrices use world transforms. A parent can move the child into view while its local position is >1000. | Parent at -1500 X, child local +1500 X near camera; child must render and lights must agree with hierarchy. | Repaired in source (`GetWorldTransform()[3]` used for distance culling and light positions) |
| PERF-01 / P1-P2 | `Editor.cpp:1023` enumerates/sorts Project directory every DrawProjectPanel call. Shader hot reload stats files each debug frame; batches rebuild each render frame. | Count directory scans across idle frames; navigation/import/manual refresh invalidate cache. Profile representative scene before changing batches, broadphase, jobs or SoA. | Project panel repaired: worker scans/sorts, immutable cache, navigation/manual invalidation and 2s polling; shader/batch costs unmeasured |
| UI-01 / P2 | `src/ui/RuntimeUI.h` has abstraction only; repository search finds no concrete backend or application integration. `docs/UI_Framework_Direction.txt` is design intent. | Retained UI backend must load a document, receive input, render, resize and emit real events before being advertised. | Not implemented |

## Preserved foundations and stale historical claims

- ECS owns entities/components, validates handles, rejects hierarchy cycles/cross-scene parenting, and defers deletion during `ForEachEntity`. Existing tests cover these contracts; do not replace this with raw ID references.
- Weapon cooldown/reload advances per application tick; firing requires cursor lock. Mouse edges and wheel/FOV handling have focused regression tests. Their presence is coverage, not a fresh test result.
- NetworkManager already has bounded framing/queues, handshake/idle timeouts, owner-thread update calls, and explicit absent-backend failure. Application pumps client/server transport. `.gauntlet/BACKLOG.md` claims that the application never pumps networking are stale.
- Network console routes through transport state/counters. Historical fabricated-ping findings must not be reintroduced without new evidence.
- ProjectSerializer and ServerConfig already parse some input; the historical claim that both unconditionally succeed is stale. Complete schema validation and component persistence remain separate work.
- MCI one-shots now track aliases and clean completed playback; the historical blanket alias-leak claim is stale.
- OpenGL shader reload preserves the previous program on failed compile/link. PostProcess checks framebuffer completeness and restores program/VAO/texture/depth/blend/cull state; resize handles zero dimensions. Visual quality still requires live image comparisons.
- Unsupported graphics backend selection supports explicit failure or logged OpenGL fallback. No Vulkan renderer is claimed.
- Application tears render owners down before context; thread-affinity rules remain main-thread Scene/Mono and render-owner OpenGL.

## Loop 6 — Play/Stop rejection and snapshot lifetime (2026-10-18)

Starting revision: `f2e58ab`. Reproduction in the lifecycle test exposed silent
loss of an unsupported authored component and replacement of an unrelated scene
by Stop (seven failed assertions before the repair).

`EditorModeState` publishes Edit/Play only after the runtime callback succeeds,
rejects reentrant transitions and preserves its mode/guard across a thrown callback.
Application respects failed Play/Stop, including the load-game boundary. Snapshot
preflight rejects components without snapshot support and raw mesh/material assets
without retained shared owners. Stop/tick require the captured Scene lifetime token;
a destroyed source or another Scene cannot consume the snapshot. Shutdown explicitly
releases captured GPU owners before destroying the OpenGL context.

Coverage includes rejected Play/Stop, missing callbacks, reentrancy, exception guard
recovery, foreign/expired Scene rejection, captured asset release and the existing
20-cycle restoration suite. `Archura.Startup.PlayStop` also runs two real Editor /
Application Play/Stop cycles with OpenGL, checking authored transform restoration,
runtime-spawn removal and stale-handle invalidation before 16-frame shutdown.

Limits: arbitrary C# script execution, audio hardware and allocation/runtime-hook
failure recovery are not certified by these checks. Standalone packaging (PKG-01)
remains the next feature gate; this loop repairs data safety before that work.

Final Loop 6 gate: VS2022 x64 all-target Debug and Release builds/staging passed.
Debug CTest 24/24 (3.79 s), Release 24/24 (2.98 s), including real OpenGL startup,
two native Play/Stop cycles and unsupported-backend rejection. OpenAL is OFF;
SDL_net is unavailable. No performance or live-audio claim is made.

## Loop 7 — Standalone runtime startup and packaging

`GameManifest` provides a bounded versioned manifest, explicit persistent player
identity, relative content paths and canonical root containment. The runtime
entry resolves the default manifest relative to the executable, anchors CWD to
that package and initializes a scene without constructing the Editor or demo.
ScriptCore failure and missing script classes fail visibly; normal gameplay uses
the existing 128 Hz loop and runtime systems.

`tools/package_game.py` publishes a new package only after all declared content,
native DLLs, engine shaders, Mono 4.5 and ScriptCore have been copied. Existing
outputs are refused, scene asset references must be declared and portable, and
failed copies remove only private staging. The sample scene includes an imported
OBJ and a persistent Player identity. See BUILD_GUIDE for actual use and limits.

PKG-01 now has a CLI runtime/package path; editor export UI, a separate smaller
runtime binary, automatic arbitrary managed dependencies and clean-OS prerequisite
installation remain future work. The sample certifies startup/relocation, not a
complete authored gameplay or managed-script project.

Loop 7 final gate (VS2022 x64, build/windows-x64): all-target Debug/Release
build and staging PASS; CTest 29/29 each (6.69 s / 6.61 s). Additional final
space-containing package paths and missing-script-class checks passed in both
configs (focused package smoke 3.53 s / 3.58 s). Python contracts contain seven
cases; the Windows symlink-permission case skipped, six ran successfully.
OpenAL OFF; SDL_net unavailable. A retained Release sample under
Documents/Archura_Game_Engine/ArchuraStandaloneSample-20261018-Loop7 also passed
16-frame OpenGL/Mono startup from Temp CWD. No frame-time improvement or custom
managed-script/clean-OS distribution certification is claimed.

## Loop 8 — SDL_net and headless authoritative movement

The real backend exposed an existing Windows transport failure: UpdateServer
called SDLNet_CheckSockets with an empty socket set. Winsock rejected that select
call, CloseAllSockets closed the listener on its first tick and the process kept
running. The first process integration test timed out (2.22s). Empty-peer polling
now skips select, and dedicated runtime detects a failed listener and exits with
a failure status. The repaired actual-process test passes.

Version2 assigns peer identity through the handshake and defines bounded movement
input. Dedicated server binds commands to connections, owns fixed128Hz XZ movement
and publishes canonical full snapshots; ClientWorld and NetworkSceneReplica reject
stale/malformed input and apply transient entity spawn/despawn with handle/lifetime
checks. Legacy client-position relay is refused in dedicated authoritative mode.
Native clients agree at common server ticks, and invalid/forged/replayed frames or
timeouts close the offending connection without killing the listener.

All-target VS2022 x64 Debug/Release compile/link/staging PASS; CTest31/31 each,
17.58s/12.21s. Includes native process networking, standalone OpenGL/Mono package,
Play/Stop and existing shadow/console tests. SDL_net enabled, OpenAL OFF. This is
not a physics/combat/graphical multiplayer acceptance or performance benchmark.
NET-01 remains partial: graphical Application integration, map collision/physics,
authentication and prediction/reconciliation still require separate work.

## Loop9 — Graphical network binding and shared static collision

Application now routes authoritative client input and snapshots through a disposable
GraphicalNetworkSession. Its separate scene/camera/renderer prevents remote actors
from modifying authored state or Play snapshots. Local gameplay simulation is gated
for the entire network session; inactive input is a sequenced zero command. Stop,
disconnect and destructor remove callbacks/resources on the render-owner thread;
failed connections pause or return to Edit. Handshakes reset input/replica history.

NetworkArena defines the single built-in dm_arena geometry for both rendered cubes
and server-side swept XZ footprint collision, with sliding and boundary constraints.
There is no custom scene/map loading or vertical/player/combat collision in this
slice. Version2 packet shapes are unchanged; same-build client/server is required.

The new opt-in test runs two actual OpenGL Applications, compares authoritative
camera/player state at common server ticks, verifies remote mesh binding/render
submission, pause, Stop/rejoin, authored state preservation and server-loss cleanup.
Focused Debug contracts +headless/native graphical integration passed3/3(12.43s).
Full configuration gates are recorded after final build validation below.

Loop9 final gate (VS2022 x64 build/windows-x64,2026-10-19): all-target Debug/
Release builds and staging PASS; full CTest32/32 each (22.15s/17.34s). The actual
two-OpenGL-client network fixture passed5.76s/5.48s, including pause, Stop/rejoin,
authored scene/camera preservation, shared obstacle stopping and server loss.
SDL_net ON, OpenAL OFF. Existing headless hostile-peer, standalone package,
Play/Stop, shadow and console contracts remain green. No visual-quality/FPS,
Internet, custom-level, vertical-physics or combat certification is implied.

## Loop10 — Bounded network presentation (2026-10-19)

Previously GraphicalNetworkSession::Apply assigned each received position directly
to the camera and remote mesh transforms. SnapshotInterpolation now retains at most
32 validated snapshots and samples a monotonic presentation cursor four server ticks
(31.25ms) behind the arrival-anchored timeline. Rendering updates camera/avatar
positions each frame; ClientWorld/NetworkSceneReplica retain latest authority and
the dedicated simulation remains128Hz. Membership/acknowledgements use latest
authority, so despawns are immediate. Stop, handshake and reconnect reset history.

Starvation clamps to the last snapshot with no extrapolation. Tick gaps over32
discard history; per-player displacements exceeding the6u/s speed envelope snap.
Reused peer IDs cannot interpolate across a disappearance. Late/bunched packets
cannot reverse the cursor; malformed/stale/backward-arrival input preserves history.
The fixed delay is a presentation tradeoff, not prediction or Internet jitter control.

All-target VS2022 x64 Debug/Release builds/staging PASS. Full CTest33/33 each:
21.59s/15.26s; actual two-OpenGL-client fixture10.40s/5.43s. Deterministic tests sample
one authoritative trajectory at30/60/120/144/240FPS, including fractional positions,
clock reversal, stalls, jitter, invalid input, bounded memory, large ticks, spawn/
despawn/reuse, teleport and reconnect. Authority bytes remain unchanged. Actual
native camera/mesh checks use presentation separately from common-tick authority.
TIME-01 remains partial: singleplayer transforms, physics cadence, jump/cooldown
cross-FPS acceptance and hierarchical render interpolation are separate work.

## Ramp entrance sticking — RAMP-01 (2026-10-19)

User reported sticking while walking onto a ramp from its low end. Reproduced in
the actual MoveKinematicAABB query with repeated128Hz movement and the controller's
grounded/gravity policy: all40 combinations of five yaw angles, four walking speeds
and two starting heights stalled near the toe. The older one-shot climb test and
continuous-gravity walk both passed, hiding the sustained-contact defect.

RayConvex clamped a negative entry time to zero but retained the historical entry
normal from a side plane behind the character. Near-tangent slope contact could
therefore become a phantom wall. It now selects the nearest current face for
inside/surface origins; coincident entry planes prefer the upward face, preserving
the maximum entry time. Existing tangent/separating-motion filtering then works.

All40 sustained walks now pass, along with direct tangent departure, jump, descent,
side/back blocking and low-ceiling constraints. Simulation rate, collider data,
scene formats and networking are unchanged. This fixes the existing convex ramp
query; it does not introduce arbitrary triangle-mesh collision.

RAMP-01 final gate: all-target VS2022 x64 Debug/Release builds and staging PASS;
full CTest33/33 each (17.96s/15.36s). Physics.Core1.61s/0.07s. Existing real OpenGL,
network two-client, standalone package, Play/Stop and serialization checks remain
passed. Independent read-only physics review found no actionable regression.

## PHYS-BALL — Sphere shapes and player-driven dynamic objects

The Inspector previously offered only Box/Ramp, and the kinematic player query
removed contact velocity without transferring momentum to scene bodies. Existing
RigidBody mass/gravity/material fields were not exposed in the Inspector. A sphere
mesh therefore used a box collider and could not behave as a pushable rolling ball.

Sphere(2) adds a local radius with largest-world-axis scale policy. Broadphase uses
its bounding cube; narrowphase uses sphere/sphere distance, sphere/box closest point
and sphere/ramp closest triangles, including inside depenetration. Ray/sphere casts,
character rounded sweeps/probes, editor picking and debug rendering honor the shape.
Sphere friction uses solid-sphere inertia and contact angular velocity; integration
updates world spin and visible orientation while preserving an offset collider center.
Material bounce now combines using max, so a bouncy sphere rebounds from a static
floor with no body component. Linear mass weighting and gravity remain intact.

FPSController explicitly enables finite-mass contact pushing; pure movement queries
retain a default without pushing. Dynamic objects can opt out; statics/kinematics
remain obstacles. The80kg player transfers a reduced-mass impulse and never teleports
bodies. The Inspector exposes motion/mass/gravity/push/material controls, matching
Sphere defaults, an explicit Ball preset and primitive collider fitting. Scene/
project/clipboard/PlayStop paths retain the new shape, radius, spin and push fields.

Supported geometry is Box/Ramp/Sphere; this is not arbitrary mesh/capsule/stair
collision, general rotating polyhedra or replicated network ball simulation.

PHYS-BALL final VS2022 x64 gate: all-target Debug/Release compile/link/staging
PASS; full33/33 CTest each17.32s/15.45s, Physics.Core1.42s/0.07s. Native startup,
PlayStop, standalone OpenGL/Mono and two-OpenGL-network tests remain green. Final
independent physics/editor review found no actionable defect. Initial all-target
build exposed a stale GameplayScroll physics stub signature; updated the stub and
repeated both complete builds/tests successfully.

## HIT-MOTION — Projectile interaction and dynamic presentation

User reported floating bullet marks, no ball reaction to shots and stepped rolling.
The projectile hit path did not apply impulses; decals were unparented world-space
planes with cardinal-only orientation. RenderFrame discarded interpolation alpha
and RenderSystem drew the latest60Hz physics pose inside the128Hz application.
Source inspection found no TAA/history/motion-blur accumulation: postprocess is
same-frame HDR/bloom. A screenshot alone cannot certify subjective motion quality.

Non-grenade hits now apply a bounded damage-derived gameplay impulse at the actual
surface point through a validated mass/inertia API. Sphere off-center hits can spin
the body; static/kinematic bodies stay fixed. Decals use the true tangent normal,
small curved-surface footprints and local poses parented to generation-checked hit
entities. Orphans are hidden immediately and removed during projectile maintenance.

Physics captures previous/current dynamic local poses around whole simulation steps,
including collision resolution. Render sampling composes the physics accumulator
with the remaining application time, clamps without extrapolation, slerps rotation
and recursively composes parents. Culling, batches/shadows, lights and collider draw
use the same presented transforms; attached decals follow that pose. Physics and
serialized transforms remain unchanged. External edits, reparenting, scene lifetime,
mode/pause transitions and Stop reset or reject stale history. The presentation
delay is up to one60Hz step; no simulation-rate or performance improvement is claimed.

HIT-MOTION final gate: all-target VS2022 x64 Debug/Release builds/staging PASS;
full35/35 CTest each25.98s/15.75s. Presentation0.11s/0.04s; SurfaceAttachment0.02s/
0.04s; actual projectile integration passes in PlayStopLifecycle. Native OpenGL,
standalone package, two-client networking and old ball/ramp checks remain green.
Independent review caught a pause/resume history rewind; presentation-only reset
on local-view transitions and a regression corrected it before the final gate.

## GRAB-01 — Force-driven holding (2026-10-19)

Follow-up inspection of FPSController found E/right-mouse holding bypassed physics:
it accepted any Transform except entities named Player/Floor, zeroed linear velocity
and lerped local position toward a world target. This allowed static/kinematic
objects to move, ignored contacts/mass, mishandled parents and discarded momentum.

Physics now validates a live dynamic, pushable solid body's world collider center
and applies a bounded damped center impulse, including gravity support within a
500N budget. FPSController uses that path without editing Transform or body flags.
Acquisition respects the closest ray hit, and holding releases on lost visibility,
range/input/cursor/eligibility or target lifetime. Weak scene identity and entity
generation prevent a replacement scene/entity from inheriting a previous hold.
ResetRuntimeState used by Play/Stop clears the hold without touching the object.

The existing collision solver remains authoritative; this is a force-driven hold,
not a rigid joint or unlimited-speed continuous collision solver. No schema or
physics/application timing changes are introduced.
Holding uses a trigger-excluding point sweep for visibility and validates the Physics/Scene binding before any acquisition or impulse.

GRAB-01 final VS2022 x64 gate: all-target Debug/Release builds and runtime staging
PASS; full36/36 CTest each30.41s/24.36s. Physics.Grab0.17s/0.07s, real controller
checks in PlayStopLifecycle0.06s/0.06s. Native OpenGL, package, network two-client
and previous physics/decal/interpolation checks remain green. Independent review
found no remaining actionable issue after the trigger/scene-binding edge fixes.


## Source Verification Sync (2026-11-27)

Direct verification against `main` (commit `c979d0a`) confirmed the following changes relative to earlier roadmap/audit claims:

### Verified Already Resolved
- **`MemoryTracker` Release overhead:** `src/core/memory/MemoryTracker.h` compiles all tracking methods to inline no-ops when `ARCHURA_DEBUG` is not defined (verified via `ArchuraAllocatorBenchmark` Release).
- **Networking transport independence from `SDL_net` runtime calls:** `src/network/NativeSocket.cpp` and `src/network/AsyncResolver.cpp` implement Winsock and POSIX sockets directly (`ARCHURA_HAS_SDL_NET=1` enables native transport in `ARCHURA_HEADLESS_ONLY=ON` without `SDL2_net`).
- **Editor split & expanded Undo/Redo:** `Editor.cpp` was split across `EditorInspector.cpp`, `EditorHistory.cpp`, `EditorSceneIO.cpp`, and `EditorProjectIO.cpp` (`f799031`), with hierarchy, component, material, texture, weapon, and skybox undo history (`5ef5961`).
- **Graphics API selection behavior:** `GraphicsAPI::Vulkan` exists as a preference/CLI option (`src/rendering/GraphicsAPI.cpp`), `ARCHURA_HAS_VULKAN_BACKEND` is undefined, and `--graphics=vulkan --no-graphics-fallback` fails explicitly (`Archura.Startup.UnsupportedBackend`).
- **Contract suite scale:** `windows-contracts` registers and passes 48 tests in Debug and Release; `ARCHURA_HEADLESS_ONLY=ON` registers and passes 40 tests in Debug and Release.

### Verified Still Open
- **WS-1 (P0):** TCP-only transport, `std::random_device`-based `NewSessionToken()`, no password/RCON auth, no delta snapshot or client prediction/reconciliation, no vertical or player-player authoritative collision.
- **WS-2 (P1):** `PhysicsSystem` rebuilds/sorts all proxies per substep, calls uncached `GetWorldTransform()` and `Entity::GetComponent<>` per pair, uses `unordered_map` contacts, lacks layers/masks/sleeping/warm-start/OBB/capsule, and runs at 60 Hz inside the 128 Hz application loop. Baseline recorded in `docs/PERFORMANCE.md` (1k: 1.1651 ms, 10k: 42.6551 ms, 50k: 522.1010 ms).
- **WS-3 (P1):** `Entity::GetComponent<>` uses `std::unordered_map<std::type_index, ...>`; `ComponentStorage<Transform>` SoA is not wired into `RenderSystem`/`PhysicsSystem`; `JobSystem` is unused outside tests and `Dispatch` spawns one job per index; `ScriptSystem::Update` allocates an `unordered_set` per tick.
- **WS-4 (P1):** `RenderSystem` rebuilds batches per frame, lacks 6-plane frustum culling, GPU timer queries, async asset decode, and cascaded shadow maps.
- **WS-5/6/7/8:** Dual audio backends (OpenAL OFF by default), ~500 MB Mono staging in packaging, `RuntimeUI.h` without backend, and `ScriptGlue` hardening/domain-leak tests remain open.
