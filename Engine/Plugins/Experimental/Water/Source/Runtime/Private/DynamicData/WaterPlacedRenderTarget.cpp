// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterPlacedRenderTarget.h"

bool FWaterPlacedRenderTarget::Configure(const FWaterRenderTargetDesc& Desc)
{
	const bool bNeedsInitialization = Storage.Configure(Desc);

	if (bNeedsInitialization)
	{
		PreviousPlacement = FWaterRenderTargetPlacement();
		OutputPlacement = FWaterRenderTargetPlacement();
	}

	return bNeedsInitialization;
}

void FWaterPlacedRenderTarget::PrepareOutput(FRDGBuilder& GraphBuilder, const FWaterRenderTargetPlacement& Placement, int32 NumUpdates, bool bResetHistory)
{
	check(Placement.WorldExtent > 0.0f);

	// Cleared history can adopt the new placement immediately, even when no update is scheduled.
	if (Storage.PrepareOutput(GraphBuilder, NumUpdates, bResetHistory))
	{
		PreviousPlacement = Placement;
	}

	// With no update or clear, the texture still represents its previous placement.
	OutputPlacement = NumUpdates > 0 ? Placement : PreviousPlacement;
}

void FWaterPlacedRenderTarget::EndUpdate(FRDGBuilder& GraphBuilder, const FWaterRenderTargetStorage::FUpdate& Update)
{
	Storage.EndUpdate(GraphBuilder, Update);

	// A catch-up step reads the preceding step at this placement, not the previous frame's placement.
	PreviousPlacement = OutputPlacement;
}
