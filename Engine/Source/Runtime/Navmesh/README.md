---
name: 'Navmesh'
purpose: 'Epic''s fork of the Recast/Detour navigation library: navmesh build (Recast), runtime navmesh and pathfinding (Detour), tile caching, crowd simulation, and Epic''s own automatic jump-link generation.'
status: production
status_remark: 'heavily diverged fork of an unidentified ~2014 upstream snapshot; no regular sync with upstream recastnavigation'
---

## Purpose

A heavily modified fork of Recast & Detour, split into `Recast/`, `DetourTileCache/`, `Detour/`, `DetourCrowd/` and `DebugUtils/`. Two of those are misnamed for what they do here. `DetourTileCache/` is not merely a dynamic-obstacle cache: `dtBuildTileCache*` builds the regions, contours and poly mesh of every navmesh the engine produces. `Recast/` is used only as the voxel front end, because its own region/contour/poly-mesh back end is dead code - still exported, but with zero call sites in the branch, leaving `RecastContour.cpp`, `RecastMesh.cpp` and `RecastMeshDetail.cpp` unreachable in-engine. Do not read those as documentation of what the engine does. They are retained deliberately, to keep the fork comparable to the base repo for triage by diff.

**Not all of it is forked.** Eleven of the 65 files are Epic-original with no upstream counterpart, and most of that is one feature: the automatic jump-link generator (`DetourNavLinkBuilder.*`, `DetourNavLinkBuilderConfig.*`, `DetourNavLinkDebugDraw.*`), plus `DetourSharedBoundary.*` for crowds. Epic-original types also live *inside* forked headers - `dtCluster` / `dtClusterLink` (cluster links), `dtOffMeshSegmentConnection` (segment links), `dtQueryResult` / `dtChunkArray`, and the `dtAllocHint` categories - and about 11% of the 42k lines in forked files sit inside `//@UE` blocks. Which of the two regimes a file belongs to decides which rules apply to it; see *Adding new code*.

The module is deliberately UE-unaware: `Core` only, no reflection, no `Engine`. Everything that makes a navmesh a UE feature lives one layer up in `NavigationSystem`, which is where gameplay code belongs.

## Status

Production and shipping, but three things a reader will otherwise assume wrongly:

- **Both link flags are on by default, and a target can turn off either one.** `TargetRules.bCompileNavmeshSegmentLinks` and `bCompileNavmeshClusterLinks` default to `true` and editor targets take that default. The only targets that set both to `false` are Program targets such as `UnrealPak` and `SubmitTool`. `dtMeshHeader` and `dtMeshTile` therefore have a different in-memory layout in the editor than in a target that turns a flag off; the serialized tile format does not (see *Adding new code*). Neither property has `[ConfigFile]` or `[XmlConfigFile]`, so they are settable from `Target.cs` code alone, and flipping one forces a non-installed engine build.
- **Segment links are experimental; cluster links are not.** `Navmesh.Build.cs` calls segment links "an unsupported feature and has not been finished to production quality", repeated on `dtOffMeshSegmentConnection` and `FOffMeshSegment`. Cluster links carry no such warning and back a real feature, `dtNavMeshQuery::testClusterPath` via `EPathFindingMode::Hierarchical`. Read the experimental label as dormant, not abandoned: segment links are intended to be finished and are close to working but not yet fully validated, so treat the code as on hold rather than as a deletion candidate.

## Usage Notes

- **This module installs nothing at startup.** `NavmeshModule.cpp` is a bare `IMPLEMENT_MODULE(FDefaultModuleImpl, Navmesh)`. Until a consumer calls `dtAllocSetCustom` / `rcAllocSetCustom`, every allocation goes to raw `malloc`/`free` with no LLM tag and no stats. `NavigationSystem` installs those, and the `dtStatsSetCustom` tile-memory hooks, from a file-scope static `FRecastInitialSetup` in `PImplRecastNavMesh.cpp`. Anything that links Navmesh without NavigationSystem silently loses all memory accounting.
- **One `dtNavMeshQuery` per thread. Never share an instance.** The upstream class comment in `DetourNavMeshQuery.cpp` ("Constant member functions can be used by multiple clients without side effects") is false in this fork: `const` search methods clear `m_nodePool` / `m_openList` / `m_tinyNodePool` and bump the `mutable m_queryNodes`. N *separate* queries against one shared `dtNavMesh` is safe and is what `INITIALIZE_NAVQUERY` relies on. There is no pool and no lock.
- **Tile mutation is not synchronized against queries.** `addTile`/`removeTile` take no lock, and `removeTile` `dtFree`s the tile data and nulls the header. Safety rests on game-thread frame ordering, and two independent paths depend on it: the generator (`UNavigationSystemV1::Tick` runs `TickAsyncBuild` before `TriggerAsyncQueries`) and level streaming (`URecastNavMeshDataChunk::AttachTiles`/`DetachTiles`, which mutate outside `Tick` entirely). Detour's only defence against a ref outliving its tile is the per-tile salt bump, which makes stale `dtPolyRef`s fail `isValidPolyRef`. Caching a raw `dtMeshTile*` or `dtPoly*` across a frame boundary is a bug.
- **`dtReal`, `rcReal` and `duReal` are always `double`.** The three `*_LARGE_WORLD_COORDINATES_DISABLED` macros are hard `#define ... 0`, not `#ifndef`-guarded, so the float path cannot be selected. Use `dtReal` for any coordinate crossing this API.
- `USE_64BIT_ADDRESS` defaults to 1 but *is* `#ifndef`-guarded, unlike the LWC macros, so the 32-bit `dtPolyRef` path still compiles. No target overrides it.
- `dtQueryFilter` is virtual by default (`dtQueryFilter(bool inIsVirtual = true)`); pass `false` for the inlined non-virtual implementations where the indirect call shows up in profiles.

## Testing

- **There are no tests in this module and none should be added here** - with only `Core` there is no reachable test harness.
- The coverage that matters is `Engine/Source/Developer/NavigationTestSuite`, force-loaded by `NavigationSystem`. Its `System.Navigation.NavMesh.*` tests spin up a temporary editor world, run a real Recast build, then exercise pathfinding, projection, raycast, random-point and area-cost through `ARecastNavMesh`. The other `System.Navigation.*` tiers are worldless and do not touch this module.
- Content-driven coverage lives in EngineTest: `Project.Functional Tests.Tests.AI.{Navigation,NavProperties,AutoNavLink,MoveTo}.*`.
- Run both with `Group:AI`. Note `Group:System` explicitly *excludes* `.Navigation.`, and there is no `Group:Navigation`.
- No test reaches Detour directly - everything goes through `NavigationSystem`'s public API, so a Detour-layer regression surfaces as a NavigationSystem-level failure. Expect to bisect.

## Dependencies

- `Core`, private, and nothing else. Keeping it that way matters: `NavigationSystem`, `AIModule`, `UnrealEd` and `NavigationTestSuite` all take Navmesh as a private dependency gated on `bCompileRecast`, and anything added here becomes a hard cost for all of them.
- The dependency direction is one-way and must stay that way: Navmesh must never depend on `NavigationSystem`, `AIModule`, or any Mass/AI plugin.
- **Take `Navmesh` as a private dependency yourself.** A public dependency re-exports the Detour and Recast headers to everything downstream for no benefit. A few game modules do expose it publicly; those are not the example to follow.

## Adding new code

- **Editing an upstream-derived file?** The 54 files carrying `// Modified version of Recast/Detour's source file` on line 2 are upstream-derived. That line satisfies the zlib licence's "altered source versions must be plainly marked as such" clause and must not be removed. Mark edits with `//@UE BEGIN` / `//@UE END`, or a trailing `//@UE` for single lines. A new Epic-authored file gets an Epic copyright header, no "Modified version" line and no markers, and the minimal-diff rule below does not apply to it - the eleven existing Epic-original files are ordinary UE code, free to use UE containers and idioms.
- **Keep the diff against upstream as small as the change allows.** There is no regular sync with the base repo, but it is still diffed against ad hoc when triaging a defect, to establish whether a bug is inherited from upstream or was introduced here. That comparison is why the `//@UE` markers exist, why `NAVMESH_API` is applied per member rather than per class, and why the dead Recast back end is retained. Gratuitous reformatting or restructuring of upstream-derived code destroys it.
- **Allocate through `dtAlloc`/`rcAlloc` with an accurate `dtAllocHint`**, never `new`/`malloc`/`FMemory`. The hint routes the allocation into the right `STAT_Detour*` bucket in `PImplRecastNavMesh.cpp`; a new long-lived category needs a new hint value and a matching case there.
- **New code must be re-entrant.** The upper bound is `2 x NumWorkerThreads` concurrent `FRecastTileGenerator` tasks. Per-build state goes on the caller-supplied `rcContext`, never a file-scope static; the existing globals are set-once function pointers plus one cvar.
- **Adding a flag-gated field to `dtMeshHeader` or `dtMeshTile`?** The serialized tile format is deliberately independent of `WITH_NAVMESH_SEGMENT_LINKS` / `WITH_NAVMESH_CLUSTER_LINKS`: `FPImplRecastNavMesh::SerializeRecastMeshTile` reads and writes the gated payloads through dummy locals when the flag is off, so editor-built data loads into a client compiled without them. Handle a new gated field on both sides of that `#if` or you silently break that.
- **New automatic off-mesh link generation belongs in `dtNavLinkBuilder`**, driven from `FRecastTileGenerator::BuildTileCacheLinks`. Author-placed links are a NavigationSystem concern and must not leak in here.
- **Instrumentation:** no stat groups are reachable, so `QUICK_SCOPE_CYCLE_COUNTER` or `TRACE_CPUPROFILER_EVENT_SCOPE` is the ceiling. Real accounting goes in the NavigationSystem wrapper.
- Keep UE containers out of upstream-derived files: it complicates diffing and mixes two allocation policies per translation unit. UE logging, assert and string facilities are already used there and are fine.

## Deviations

- Large-world coordinates are forced on via a hard `#define DT_LARGE_WORLD_COORDINATES_DISABLED 0` (and the `RC_`/`DU_` equivalents) rather than by deleting the float typedef. Reason: keeps the diff against upstream shaped like an upstream `#if`, at the cost of an unreachable float path in the headers.
- `NAVMESH_API` is applied per function and per member, never at class or struct scope. Reason: decorating individual upstream declarations keeps the textual diff minimal (see *Adding new code*). The consequence is that eleven public headers export nothing at all, some with out-of-line definitions - `dtSharedBoundary` is reachable only through inline `dtCrowd` accessors. Add `NAVMESH_API` when you need a symbol out of the module; a public header is not enough.
- Epic-authored code sits *inside* the upstream directory layout (`Detour/DetourNavLinkBuilder.*`, `DetourCrowd/DetourSharedBoundary.*`) rather than in an `Epic/` subdirectory. Reason: these extensions are called from the middle of upstream algorithms and share their headers.
- `RecastDemo/` ships prebuilt binaries and a `Source.zip` of the *demo application only*, with no compilable source, so UBT skips it implicitly. Reason: it is kept as an occasional debugging tool - `RecastNavMeshGenerator.cpp` can export tile geometry as `.obj` annotated "RecastDemo specific data", which the demo loads, letting you run the upstream algorithm on the same input to see whether a bug reproduces outside the fork. Rarely used, but not cruft - do not delete it.
- `Public/Recast/RecastLargeWorldCoordinates.h` carries the "Modified version" line despite being a pure UE construct with no upstream ancestry, unlike its two sibling shims. Reason: unknown, no history was checked. Treat it as an inconsistency to fix.

## Performance Expectations

- **Generation speed is a requirement, not a nice-to-have. Nothing on the build path may get slower.** Navmesh is rebuilt at runtime, not baked: any geometry change dirties tiles and the build reruns on the server while play continues, so a millisecond added to one tile build is paid again for every dirty tile and on every rebuild. Because the generator is time-sliced, a regression does not show up as a hitch - it shows up as a navmesh that takes longer to catch up, with AI pathing on stale data until it does. Profile any change to the `rc*` front end or the `dtBuildTileCache*` back end against a real rebuild before landing it, and do not trade build speed for cleaner code.
- **The Recast build is worker-thread work and is expected to stay that way.** `FRecastTileGeneratorWrapper` runs the whole build off the game thread; `FRecastNavMeshGenerator::TickAsyncBuild` then applies the result with `addTile`/`removeTile` on the game thread. Neither function asserts its thread, and one caller can run off the game thread: `FPImplRecastNavMesh::Serialize` calls `addTile` while loading, which can happen on an async-loading worker. `GNavmeshSynchronousTileGeneration` forces the synchronous path for debugging only. Time-slicing budgets live in the NavigationSystem generator, and so does any useful profiling - this module is near-entirely uninstrumented by design.
- The crowd budget in `DetourCrowd.h` ("25 agents for 0.5 ms per frame", "target never more than 256 polygons away") is upstream prose from circa 2010 and is the only quantified number in the module. Nothing has re-measured it for this fork or for current hardware; treat it as an order-of-magnitude hint, not a contract.
- The steady-state crowd path is mostly preallocated at `dtCrowd::init`, but two per-tick allocations remain: `dtLocalBoundary::update` builds an unreserved `TSet<dtPolyRef>` per agent per update, and `dtSharedBoundary::CacheData` deep-copies into the sparse array on every cache miss. New crowd code should not add to that.
- `dtChunkArray`, which backs `dtQueryResult` where every pathfind result lands, grows by `TChunkSize` elements at a time (32 by default; cluster links use `DT_CLUSTER_LINK_CHUNK_SIZE` = 4 because a tile layer holds few of them) with a full alloc-copy-free per growth. Call `reserve()` when the result size is roughly known.

## See also

- `../NavigationSystem` - the UE wrapper and the only module most callers should touch. Owns `ARecastNavMesh`, `FRecastNavMeshGenerator`, serialization, and this module's allocator/stat hookup.
- `../NavigationSystem/Private/NavMesh/RecastNavMeshGenerator.cpp` - `GenerateCompressedLayers` drives the `rc*` front end, `GenerateNavigationDataLayer` the `dtBuildTileCache*` back end. Between them, the definitive list of live entry points here.
- `../NavigationSystem/DevDocs/How To Optimize Navmesh Generation.md` - which generation parameters drive build cost.
- `../../Developer/NavigationTestSuite` - the automation tests that exercise this module end to end.
- `../AIModule/Classes/Navigation/CrowdManager.h` - `UCrowdManager`, the only wrapper over `dtCrowd`.
- `Recast-License.txt` / `Recast.tps` - the zlib licence whose "mark altered sources" clause drives the per-file modification headers.
