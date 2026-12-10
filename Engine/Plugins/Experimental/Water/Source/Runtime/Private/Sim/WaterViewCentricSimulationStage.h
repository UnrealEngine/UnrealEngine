// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "WaterGeneration.h"
#include "DynamicData/WaterRenderTargetPlacement.h"

/** Camera-following coverage, independent of the simulation's target count and formats. */
struct FWaterSimulationPlacementSettings
{
	/** Domain width in world units at viewer altitudes up to one metre. */
	float WorldExtent = 1600.0f;

	/** Additional extent scale per metre above the first metre of altitude. */
	float AltitudeScale = 0.33f;

	/** Forward offset as a fraction of the domain half extent. */
	float ForwardShift = 0.5f;
};

namespace WaterSimulation
{
	/** Queue reset by stage identity when disabled; the callback receives the live RT stage, never a captured GT instance. */
	void ResetIfDisabled_GameThread(const FWaterStageUpdateContext& Context, bool bEnabled, FWaterStageTypeId StageType, void (*Reset)(IWaterRenderStage&));

	/** Compute altitude-scaled coverage for a perspective view, biased forward and snapped to the simulation's texel spacing in double precision.
	 *  TODO: Support orthographic placement and coverage without relying on the projection origin shifted by near-plane correction. */
	FWaterRenderTargetPlacement ComputePlacement(const FSceneView& View, double WaterLevelZ, int32 ZoneIndex, uint32 Resolution, const FWaterSimulationPlacementSettings& Settings);
}
