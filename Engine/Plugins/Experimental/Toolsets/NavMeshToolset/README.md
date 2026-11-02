# NavMeshToolset in UE 5.9

This folder is `//UE6/Main/Engine/Plugins/Experimental/Toolsets/NavMeshToolset@59938331` with a 5.9 compat layer
(`_UE59/tools/toolsets/compat_navmeshtoolset.py`; `Engine/Extras/UE59/ports/tools.md`). This README is 5.9-only.

## Compiled out in 5.9 (MCP-7, November)

UE6's NavigationSystem has an adaptive (progressive) navmesh build API that 5.8 lacks. Every use is under
`#if UE59_COMPAT` (defined to 1 by both module Build.cs files). The tools still exist and answer; these parts stay empty:

| Tool | Field or behaviour | Missing 5.8 API |
|---|---|---|
| GetNavMeshBuildStatus | `PerNavData[].AdaptiveStats` (`bAvailable` false) | `ARecastNavMesh::GetAdaptiveBuildStats`, `FAdaptiveNavMeshBuildStats` |
| GetNavMeshBuildStatus | `PerNavData[].TotalUpdatedTilesCount` (0) | `ARecastNavMesh::GetTotalUpdatedTilesCount` |
| GetNavMeshBuildStatus | `bHasTileStateGrid`, `GridMin`, `GridMax` (unset) | `ARecastNavMesh::GetTileGridExtent`, `FNavMeshTileGridExtent` |
| GetNavMeshBuildStatus | `PendingDirtyAreas` (empty; `NumDirtyAreas` is still filled) | `UNavigationSystemV1::GetDefaultDirtyAreasController` |
| ListNavInvokers | `Invokers` (empty; `bInvokerOnlyGeneration` and `SeedBounds` are still filled) | `UNavigationSystemV1::ForEachNavigationInvoker` |
| GetTileInfo | `CoordBounds` (unset), `BuildState` (`Unknown`) | `ARecastNavMesh::GetNavMeshTileBoundsFromCoord`, `GetTileBuildState`, `ENavMeshTileBuildState` |

Test left out: "ListNavInvokers lists raw records with the registered invokers" (`SetRawInvokers` is UE6-only).
A real backport of the adaptive-navmesh API is a Should item after m3 (lead, 2026-10-31).
