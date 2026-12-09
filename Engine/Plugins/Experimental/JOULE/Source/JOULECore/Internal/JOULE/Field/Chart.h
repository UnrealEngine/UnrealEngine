// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FFieldLattice;
	struct FJouleCache;

	struct FChart
	{
		/** Value copy sharing the skeleton; the cache and the carried U are dropped */
		FChart Copy() const;

		/** Copy whose cache is deep-copied with the fit reset, for a trial that edits the binding */
		FChart CopyWithCache() const;

		/** The given faces as a chart of their own: decisions carried, carry dropped, frame frozen to this chart's */
		EMeshFeatures Derive(const std::vector<int32>& Faces, FChart& OutChart) const;

		/**
		 * A clipped piece of this chart: carry kept and restamped unless fresh, overrides matched by position and uv,
		 * skeleton rebuilt. Builds this chart's lattice when it has none.
		 */
		EMeshFeatures DeriveClipped(const FBuildContext& Ctx, FMesh&& ClippedMesh, bool bFresh, FChart& OutChart);

		/** A restorable copy, the same as Copy */
		FChart Snapshot() const;

		/** Reinstate a snapshot; the derived state is dropped as a reverted step re-anchors */
		void Restore(FChart&& Saved);

		/** Become another chart wholesale */
		void Replace(FChart&& Other);

		const FFieldLattice& Lattice(const FBuildContext& Ctx)
		{
			return Field.Lattice(Ctx, Mesh, Topology);
		}

		FJouleCache& Cache(const FBuildContext& Ctx)
		{
			return Field.Cache(Ctx, Mesh, Topology);
		}

		/** Depth of the integer lattice the leaves and the cut faces live on */
		int32 LatticeDepth(const FBuildContext& Ctx)
		{
			return std::max(Lattice(Ctx).DeepestLeaf, Topology.Cuts().MaxDepth());
		}

		/** Geometry, connectivity and rest features */
		FMesh Mesh;

		/** Cut decisions */
		FFieldTopology Topology;

		/** Frame, carried tree, lattice handle, derived cache and solver session */
		FChartField Field;
	};

	/** Every connected component of the chart as a chart of its own through Derive; the face groups when asked for */
	EMeshFeatures DeriveComponents(const FChart& Chart, std::vector<FChart>& OutPieces, std::vector<FComponentFaces>* OutFaceGroups = nullptr);
}
