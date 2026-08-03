---
name: 'NavCorridor'
purpose: 'Builds a corridor of navigable free space around a navmesh path - a chain of portal segments enclosing convex
  sectors - plus a path re-string-pulled through it for AI path following.'
status: experimental
---

## Purpose

`FNavCorridor::BuildFromPath` turns an `FNavigationPath` into `Portals`: segments whose in-between sectors are convex and clear of
navmesh boundary. Each portal also carries a `Location`, re-string-pulled through the corridor. That polyline of `Portal.Location`
is the path a consumer follows - the input path points are only the seed. The module is geometry only: no ticking, steering or
movement, all of which belong to the consumer.

Corridors are 2D. Portal `Left`/`Right` take their Z by interpolating the source path points - boundary-edge Z is discarded, because
edges are clipped in each sector's bilinear UV space. Nothing here distinguishes stacked floors, and callers first strip
near-coincident points with `RemoveOverlappingPoints(FNavCorridor::OverlappingPointTolerance)` - a tolerance of `(1,1,30)`, tight in
XY but folding together points up to 30 units apart in Z.

## Usage Notes

- **Recast navmesh only.** `ANavigationData::GetPathSegmentBoundaryEdges` is `PURE_VIRTUAL` and `ARecastNavMesh` is the only override
  that returns edges; the others exist only to fail, some quietly and some with an error or `ensure` per path segment. That
  implementation also needs a real `FNavMeshPath` with its `PathCorridor` poly refs intact. `BuildFromPath` ignores the return value
  either way, so a failed query silently yields the raw width band with no walls cut out of it.
- **Boundary edges are capped at 64 per path segment** (`MaxWalls` in `ARecastNavMesh::GetPathSegmentBoundaryEdges`), and the
  underlying search stops expanding after 48 polys; the overflow is dropped without even a status bit for the caller to test. In
  dense geometry a sector can come out wider than the free space actually is, so prefer a modest `Width`.
- **Every build is a full rebuild.** `Portals` is reset first and there is no incremental update, so a consumer pays the whole cost per
  repath. Reuse one `FNavCorridor` across rebuilds - `Reset()` keeps `Portals`' allocation - but the four UV scratch arrays inside the
  build loop heap-allocate per path segment.
- Offset at most once, after building. `OffsetPathLocationsFromWalls` is a corner-only pass layered on the string pull that
  `Params.PathOffsetFromBoundaries` already applied, and it is not idempotent - it offsets from the current locations.
- `Portal.PathPointIndex` is the path point that *starts* that portal's sector, so all portals generated within one sector share it;
  simplification never rewrites it.
- Nothing here pins a thread - no locks, no `IsInGameThread` checks, and no state carried across a build beyond two cvar-backed
  statics it reads. The real constraint is whatever the nav data query imposes, so do not read the absence of checks as permission to
  build off the game thread.
- There is nothing to initialize. `StartupModule` and `ShutdownModule` are empty, the module registers no subsystem or hook of its
  own, and `FNavCorridor` is a plain struct you construct yourself - so nothing needs to be ready before you use it.
- `ai.nav.bUseSimplifyConcavePortalsFix` (on by default) exists to bisect against the pre-fix simplification. Not a knob.

## Testing

No automation tests in tree. `ANavCorridorTestingActor` is the harness: place it in a navmeshed level and point `GoalActor` at another
actor; it rebuilds on move and draws portals, sectors and the string-pulled path, and its `*TimeUs` readouts are informational rather
than budgets. For runtime cases set `ai.nav.EnableNavCorridorVLog` and read the `LogNavCorridorQuads`, `LogNavCorridorEdges` and
`LogNavCorridorPath` channels in the Visual Logger (`ENABLE_VISUAL_LOG` builds only).

## Dependencies

- All five dependencies are public; the two specific to this module are `NavigationSystem` (`ANavigationData`, `FNavigationPath`) and
  `AIModule` (the `UE::AI` 2D helpers in `GeomUtils.h`). Take `NavCorridor` itself privately unless your own public headers name
  `FNavCorridor` - most consumers touch it only in `.cpp`. Mass, StateTree and movement modules are consumers and must stay downstream.
- The plugin is not enabled by default, but MassAI and GameplayInteractions declare it as a plugin dependency, so enabling either
  pulls it in.

## Adding new code

- **Adding a simplification pass?** Match the three existing ones: gate it on a `bool` in `FNavCorridorParams`, skip portals flagged
  `bIsPinnedLocation`, and bail when the merged sector exceeds `LargeSectorThreshold`. Passes run before the final string pull and
  must leave `PathPointIndex` valid on the portals they keep.
- **Adding geometry math?** Corridor-specific helpers go in `UE::NavCorridor::Private` in `NavCorridor.cpp`; anything general belongs
  in `UE::AI` in `AIModule`'s `GeomUtils.h`, beside `IntersectLineLine2D` and `InvBilinear2DClamped`.

## See also

- `Source/NavCorridor/Public/NavCorridor.h` - the whole corridor API in one header; start there.
- `../../AI/MassAI/Source/MassNavMeshNavigation` - the reference consumer, and where the following contracts are written down.
- `../../../Source/Runtime/AIModule/Public/GeomUtils.h` - the `UE::AI` 2D primitives every pass here is built from.
