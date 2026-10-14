// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FMesh;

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

		/** Which reducer builds the coarse mesh */
		EJOULEReduceMode Mode = EJOULEReduceMode::Feature;

		/** Grid cells along the longest bbox axis of the cluster reduce */
		int32 ClusterCells = 64;

		/** Coarse components with fewer faces are dropped by the cluster reduce */
		int32 ClusterMinComponentFaces = 20;
	};

	void ReduceMesh(FMesh& Mesh, const FReduceOptions& Options);
}
