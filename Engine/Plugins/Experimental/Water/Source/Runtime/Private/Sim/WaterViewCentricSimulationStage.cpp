// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sim/WaterViewCentricSimulationStage.h"

#include "CoreGlobals.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "WaterSceneExtension.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

FWaterRenderTargetPlacement WaterSimulation::ComputePlacement(const FSceneView& View, double WaterLevelZ, int32 ZoneIndex,
	uint32 Resolution, const FWaterSimulationPlacementSettings& Settings)
{
	check(Resolution > 0);
	const float DistanceMeters = static_cast<float>(FMath::Abs(View.ViewMatrices.GetViewOrigin().Z - WaterLevelZ) / 100.0);
	const float ExtentScale = DistanceMeters <= 1.0f ? 1.0f : 1.0f + (DistanceMeters - 1.0f) * Settings.AltitudeScale;
	const float WorldExtent = FMath::Max(1.0f, Settings.WorldExtent * FMath::Max(1.0f, ExtentScale));
	const FVector Forward = View.GetViewDirection();
	const FVector2D Position = FVector2D(View.ViewMatrices.GetViewOrigin()) + FVector2D(Forward.X, Forward.Y) * (Settings.ForwardShift * 0.5 * WorldExtent);
	const double TexelSize = WorldExtent / static_cast<double>(Resolution);
	const FVector2D SnappedPosition(FMath::RoundToDouble(Position.X / TexelSize) * TexelSize, FMath::RoundToDouble(Position.Y / TexelSize) * TexelSize);
	return {SnappedPosition, WorldExtent, ZoneIndex};
}

void WaterSimulation::ResetIfDisabled_GameThread(const FWaterStageUpdateContext& Context, bool bEnabled, FWaterStageTypeId StageType,
	void (*Reset)(IWaterRenderStage&))
{
	check(IsInGameThread());
	if (!bEnabled)
	{
		ENQUEUE_RENDER_COMMAND(ResetWaterSimulations)([SceneInterface = Context.Scene, StageType, Reset](FRHICommandListImmediate&)
		{
			if (FWaterSceneExtension* Extension = FWaterSceneExtension::Get(SceneInterface))
			{
				if (IWaterRenderStage* Stage = Extension->FindStageByType_RT(StageType))
				{
					Reset(*Stage);
				}
			}
		});
	}
}
