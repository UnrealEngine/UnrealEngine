// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "PixelFormat.h"
#include "RenderGraphFwd.h"
#include "RHIResources.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"

/** One square render target, optionally double-buffered for updates that read history. */
struct FWaterRenderTargetDesc
{
	FString Name;
	uint32 Resolution = 512;
	EPixelFormat Format = PF_R8;
	FLinearColor ClearValue = FLinearColor::Black;
	bool bHistory = false;
};

/** Owns textures and their update lifecycle, independent of world placement and views. */
class FWaterRenderTargetStorage
{
public:
	struct FUpdate
	{
		FRDGTextureRef PreviousTexture = nullptr;
		FRDGTextureRef OutputTexture = nullptr;
	};

	/** Allocate or reconfigure resources; returns true when their contents need initialization. */
	bool Configure(const FWaterRenderTargetDesc& InDesc);
	void Reset();
	uint32 GetResolution() const { return Desc.Resolution; }

	/** Select the final texture before scene bindings are built. Returns true if history was cleared, including on zero-update frames. */
	bool PrepareOutput(FRDGBuilder& GraphBuilder, int32 NumUpdates, bool bResetHistory);
	FUpdate BeginUpdate(FRDGBuilder& GraphBuilder);
	void EndUpdate(FRDGBuilder& GraphBuilder, const FUpdate& Update);

	const FTextureRHIRef& GetOutput() const { return PendingUpdates > 0 ? Final : Previous; }
	int32 GetNumPendingUpdates() const { return PendingUpdates; }

private:
	FWaterRenderTargetDesc Desc;
	FTextureRHIRef Current;
	FTextureRHIRef Previous;
	FTextureRHIRef Final;
	int32 PendingUpdates = 0;
	bool bNeedsClear = false;
};
