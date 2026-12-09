// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FMesh;
	struct FWorkMesh;

	struct FInputRepairStats
	{
		/** Coincident vertices fused */
		int32 Welded = 0;

		/** Coincident fusions refused */
		int32 WeldRefused = 0;

		/** Faces the weld collapsed or duplicated */
		int32 WeldDropped = 0;

		/** Vertices split into one copy per fan */
		int32 FanSplits = 0;

		/** Faces flipped into their component's winding */
		int32 Flipped = 0;

		/** Vertices merged across hairline cracks */
		int32 CrackMerged = 0;

		/** Folded twin faces dropped */
		int32 TwinsDropped = 0;
	};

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

	/** Shared with the transfer so both see the same pieces */
	void RepairInputTopology(FWorkMesh& Work, double Diag, FInputRepairStats& OutStats);

	void ReduceMesh(FMesh& Mesh, const FReduceOptions& Options);
}
