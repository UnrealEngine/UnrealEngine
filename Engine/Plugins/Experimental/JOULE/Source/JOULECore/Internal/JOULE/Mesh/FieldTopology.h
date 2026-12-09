// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <map>
#include <vector>

namespace JOULE
{
	/**
	 * The cut decisions of one chart: the lattice faces decoupled by the cuts, the mesh-space cut segments
	 * that sit off the grid, the per-vertex cell overrides on cut lips, and the cells the in-solve refinement
	 * asked for. Only the mutators change it, and every mutation bumps the revision the derived caches key on.
	 */
	class FFieldTopology
	{
	public:
		void AddCut(const FCutFace& Face)
		{
			CutFaces.Add(Face);
			++Rev;
		}

		void AddOffGridSegment(const std::array<Vec3, 2>& Segment)
		{
			OffGrid.push_back(Segment);
			++Rev;
		}

		void SetVoxOverride(int32 Vert, const std::array<int32, 3>& Cell)
		{
			Overrides[Vert] = Cell;
			++Rev;
		}

		/** Append refinement cells, duplicates kept until the export sorts them */
		void AddRefineCells(const std::vector<std::array<int32, 4>>& Cells)
		{
			Refine.insert(Refine.end(), Cells.begin(), Cells.end());
			++Rev;
		}

		void SortUniqueRefineCells()
		{
			std::sort(Refine.begin(), Refine.end());
			Refine.erase(std::unique(Refine.begin(), Refine.end()), Refine.end());
			++Rev;
		}

		void ClearRefineCells()
		{
			Refine.clear();
			++Rev;
		}

		/** Renumber the vertex overrides: new vertex i inherits the override of NewToOld[i]; cuts, segments and cells stay */
		void Remap(const std::vector<int32>& NewToOld);

		const FCutSet& Cuts() const
		{
			return CutFaces;
		}

		const std::vector<std::array<Vec3, 2>>& OffGridSegments() const
		{
			return OffGrid;
		}

		const std::map<int32, std::array<int32, 3>>& VoxOverrides() const
		{
			return Overrides;
		}

		const std::vector<std::array<int32, 4>>& RefineCells() const
		{
			return Refine;
		}

		uint32 Revision() const
		{
			return Rev;
		}

	private:
		/** Decoupled grid faces */
		FCutSet CutFaces;

		/** All mesh-space (non-grid) cuts */
		std::vector<std::array<Vec3, 2>> OffGrid;

		/** Vertex -> voxel ijk (per-vertex grid snap) */
		std::map<int32, std::array<int32, 3>> Overrides;

		/** Map-residual based refinement cells */
		std::vector<std::array<int32, 4>> Refine;

		/** Bumped by every mutation */
		uint32 Rev = 0;
	};
}
