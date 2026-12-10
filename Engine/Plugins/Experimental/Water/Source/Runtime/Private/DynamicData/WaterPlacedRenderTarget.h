// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DynamicData/WaterRenderTargetPlacement.h"
#include "DynamicData/WaterRenderTargetStorage.h"

/** Texture and the world placement represented by its contents; SliceIndex is assigned when publishing view outputs. */
struct FWaterPlacedRenderTargetState
{
	FTextureRHIRef Texture;
	FWaterRenderTargetPlacement Placement;
	uint32 SliceIndex = 0;
};

/** Optional world placement around render-target storage. Keeps history and placement together through resets and updates. */
class FWaterPlacedRenderTarget
{
public:
	bool Configure(const FWaterRenderTargetDesc& Desc);
	void PrepareOutput(FRDGBuilder& GraphBuilder, const FWaterRenderTargetPlacement& Placement, int32 NumUpdates, bool bResetHistory);
	FWaterRenderTargetStorage::FUpdate BeginUpdate(FRDGBuilder& GraphBuilder) { return Storage.BeginUpdate(GraphBuilder); }
	void EndUpdate(FRDGBuilder& GraphBuilder, const FWaterRenderTargetStorage::FUpdate& Update);

	FWaterPlacedRenderTargetState GetOutput() const { return {Storage.GetOutput(), GetOutputPlacement()}; }
	const FWaterRenderTargetPlacement& GetOutputPlacement() const { return Storage.GetNumPendingUpdates() > 0 ? OutputPlacement : PreviousPlacement; }
	const FWaterRenderTargetPlacement& GetPreviousPlacement() const { return PreviousPlacement; }
	uint32 GetResolution() const { return Storage.GetResolution(); }
	int32 GetNumPendingUpdates() const { return Storage.GetNumPendingUpdates(); }

private:
	FWaterRenderTargetStorage Storage;
	FWaterRenderTargetPlacement PreviousPlacement;
	FWaterRenderTargetPlacement OutputPlacement;
};
