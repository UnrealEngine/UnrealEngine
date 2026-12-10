// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "DynamicData/WaterPlacedRenderTarget.h"

/** One view's render target and placement, copied into a slice of the published texture array. */
struct FWaterRenderTargetViewOutput
{
	uint32 ViewKey = 0;
	FWaterPlacedRenderTargetState State;
};

/** Combines per-view render targets into a texture array and selects the source view for sampling. */
class FWaterRenderTargetViewArray
{
public:
	/** Release the array and discard view assignments. */
	void Reset();

	/** Assign output slices and allocate the texture array. */
	void Prepare(const FString& Name, TConstArrayView<FWaterRenderTargetViewOutput> Outputs);

	/** Schedule copies from the source render targets into the array. */
	void Publish(FRDGBuilder& GraphBuilder);

	/** Return the texture array for sampling. */
	const FTextureRHIRef& GetTexture() const { return PublishedTexture; }

	/** Find the view's output or the nearest writer in its zone; return null if none exists. */
	const FWaterPlacedRenderTargetState* FindStateForView(uint32 ViewKey, int32 ZoneIndex, const FVector2D& Position) const;

private:
	/** Debug name for the texture array. */
	FString ResourceName;

	/** Source textures, world placements and destination slices keyed by writer view. */
	TMap<uint32, FWaterPlacedRenderTargetState> PublishedStates;

	/** Texture array containing the published view outputs. */
	FTextureRHIRef PublishedTexture;
};
