// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"

namespace JOULE
{
	struct FReduceOptions
	{
		/** Envelope radius as a fraction of the bbox diagonal; <= 0 decimates unbounded */
		double MaxError = 0.001;

		/** Emit the per-stage lines as well as the one-line summary */
		bool bVerbose = true;

		/** Max p95 normal deviation per region in degrees */
		double FeatureSpreadDeg = 30.0;

		/** Fine faces per target region before the spread cap */
		double FeatureFacesPerRegion = 169.7275;
	};

	void ReduceMesh(FMesh& Mesh, const FReduceOptions& Options);
}
