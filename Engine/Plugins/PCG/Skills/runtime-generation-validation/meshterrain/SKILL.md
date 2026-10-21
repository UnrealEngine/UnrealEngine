---
name: pcg-meshterrain-grass-validation
description: Check PCG grid alignment to MeshTerrain tiles and component surface coverage; additional terrain-specific guidance is pending.
---

# MeshTerrain grass validation

This is an initial checklist; the detailed MeshTerrain validation procedure is still to be authored.

- Measure MeshTerrain tile boundaries, dimensions, transforms and world-space origin. Compare actual PCG cell boundaries with that grid, including effective PCG grid scale and offset. A matching nominal cell width alone does not establish alignment.
- Verify component bounds cover the intended terrain horizontally and vertically, including surface height extremes. Use the component or volume brush bounds, not bounds enlarged by generated grass.
- Report rotated, irregular or mismatched grids that need an explicit layout decision. Do not move authored terrain to hide a mismatch.

Apply the shared scheduling and culling checks in [runtime generation validation](../SKILL.md). Report which MeshTerrain-specific checks remain unavailable; these initial checks do not establish full setup correctness.
