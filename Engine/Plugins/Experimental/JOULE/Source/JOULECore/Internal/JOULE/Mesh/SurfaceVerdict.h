// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace JOULE
{
	struct FMesh;

	struct FSurfaceVerdict
	{
		/** Single component with any boundary and no handles (counted genus) */
		bool IsDiskWeak() const
		{
			return Comps == 1 && bAnyBoundary && GenusInt <= 0;
		}

		/** Single component, one counted loop, no pinch, no non-manifold edge, genus exactly zero */
		bool IsDiskStrict() const
		{
			return Comps == 1 && LoopsCounted == 1 && Pinch == 0 && NonManifold == 0 && Genus == 0.0;
		}

		/** Single component whose traced boundary is one manifold loop */
		bool IsSingleLoopManifold() const
		{
			return Comps == 1 && bManifoldBoundary && LoopsTraced == 1;
		}

		/** The first strict criterion that fails, "ok" when none */
		const char* Why() const;

		/** Connected component count */
		int32 Comps = 0;

		/** Boundary components, flooded over boundary edges */
		int32 LoopsCounted = 0;

		/** Boundary loops traced along the directed boundary half-edges */
		int32 LoopsTraced = 0;

		/** Euler characteristic */
		int32 Chi = 0;

		/** Number of pinch vertices */
		int32 Pinch = 0;

		/** Number of non-manifold edges */
		int32 NonManifold = 0;

		/** Any edge with a single incident face */
		bool bAnyBoundary = false;

		/** Every vertex has at most one outgoing boundary half-edge */
		bool bManifoldBoundary = false;

		/** Genus of a single connected surface, integer-truncated */
		int32 GenusInt = 0;

		/** Genus over the components; half-integers are kept, not truncated */
		double Genus = 0.0;
	};

	/** Judge a mesh against every disk criterion */
	FSurfaceVerdict SurfaceVerdict(const FMesh& Mesh);
}
