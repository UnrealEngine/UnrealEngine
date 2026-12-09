// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeCarry.h"
#include "JOULECore/Internal/JOULE/Lattice/LatticeFrame.h"
#include "HAL/Platform.h"

#include <memory>

namespace JOULE
{
	struct FBuildContext;
	class FFieldTopology;
	struct FMesh;

	enum class EFieldInvalidate : uint8
	{
		CutsChanged,
		CutsWithRefine,
		GridRefined,
		MeshDerived,
		TopologyChanged,
		SnapshotRestored,
	};

	struct FFieldSession
	{
		/** Carried U, co-developed with field */
		MatX UState;

		/** Active blend-schedule K */
		double SchedBlend = -1.0;

		/** Active spring coefficient, negative until a solve installs one */
		double SpringMu = -1.0;

		/** Volumetric terms currently target the map's own frame rather than a conformal one */
		bool bExtension = false;

		/** Refinement attempts consumed this solve (capped by Refine.MaxRounds) */
		int32 RefineRounds = 0;

		/** Per-triangle symmetric Dirichlet the moment the field went live */
		VecX RefSD;
	};

	struct FChartField
	{
		/** The skeleton, built when none exists or its key differs from what the settings and topology ask for */
		const FFieldLattice& Lattice(const FBuildContext& Ctx, const FMesh& Mesh, const FFieldTopology& Topology);

		/** The derived cache, built when none exists or its key differs from the skeleton, geometry and topology revisions */
		FJouleCache& Cache(const FBuildContext& Ctx, const FMesh& Mesh, const FFieldTopology& Topology);

		/** Drop the cache and the carried U; CutsWithRefine also drops the skeleton. The carry, frame and session scalars stay */
		void Invalidate(EFieldInvalidate Reason);

		/** The frame the next build uses: the frozen one, or a fit of the mesh at the config's resolution */
		FLatticeFrame ResolveFrame(const FBuildContext& Ctx, const FMesh& Mesh) const;

		/** Adopt another chart's skeleton as this one's; the export surface shares the solve's when every piece did */
		void ShareLattice(const std::shared_ptr<const FFieldLattice>& Lattice)
		{
			LatticePtr = Lattice;
		}

		/** The skeleton handle as it stands, for identity and sharing; null until built or after CutsWithRefine */
		const std::shared_ptr<const FFieldLattice>& LatticeHandle() const
		{
			return LatticePtr;
		}

		/** The cache handle as it stands, for identity and sharing; null until built or after an invalidation */
		const std::shared_ptr<FJouleCache>& CacheHandle() const
		{
			return CachePtr;
		}

		/** Grid frame of the last build, unset until the first one */
		FLatticeFrame Frame;

		/** Leaf subdivision of the last built tree and its stamp */
		FLatticeCarry Carry;

		/** Solver session */
		FFieldSession Session;

	private:
		friend struct FChart;

		/** The structural lattice, without bindings; written only by Lattice(), Invalidate() and the chart's named operations */
		std::shared_ptr<const FFieldLattice> LatticePtr;

		/** Lazy fit, rebuilt on invalidations; written only by Cache(), Invalidate() and the chart's named operations */
		std::shared_ptr<FJouleCache> CachePtr;
	};

	/** Fill the fit (W, A) of a cache; zeroes the session's U when it does */
	void EnsureFieldStateful(const FBuildContext& Ctx, FJouleCache& Cache, FFieldSession& Session);
}
