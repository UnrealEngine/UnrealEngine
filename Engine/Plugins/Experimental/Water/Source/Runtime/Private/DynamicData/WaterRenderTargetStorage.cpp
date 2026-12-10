// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterRenderTargetStorage.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderTargetPool.h"
#include "RHICommandList.h"
#include "RenderingThread.h"

void FWaterRenderTargetStorage::Reset()
{
	check(IsInRenderingThread());

	Current = FTextureRHIRef();
	Previous = FTextureRHIRef();
	Final = FTextureRHIRef();
	PendingUpdates = 0;
	bNeedsClear = false;
}

bool FWaterRenderTargetStorage::Configure(const FWaterRenderTargetDesc& InDesc)
{
	check(InDesc.Resolution > 0);

	const uint32 Resolution = InDesc.Resolution;
	if (Desc.Resolution != Resolution || Desc.Format != InDesc.Format || Desc.bHistory != InDesc.bHistory ||
		Desc.ClearValue != InDesc.ClearValue || Desc.Name != InDesc.Name)
	{
		Reset();
	}

	Desc = InDesc;
	Desc.Resolution = Resolution;

	if (!Current)
	{
		FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
		const FRHITextureCreateDesc TextureDesc = FRHITextureCreateDesc::Create2DArray(
			*Desc.Name, Desc.Resolution, Desc.Resolution, 1, Desc.Format)
			.SetFlags(ETextureCreateFlags::Dynamic | ETextureCreateFlags::ShaderResource | ETextureCreateFlags::UAV)
			.SetClearValue(FClearValueBinding(Desc.ClearValue));
		Current = RHICmdList.CreateTexture(TextureDesc);
		Previous = Desc.bHistory ? RHICmdList.CreateTexture(TextureDesc) : Current;
		bNeedsClear = true;
	}

	return bNeedsClear;
}

bool FWaterRenderTargetStorage::PrepareOutput(FRDGBuilder& GraphBuilder, int32 NumUpdates, bool bResetHistory)
{
	check(Current && NumUpdates >= 0);

	PendingUpdates = NumUpdates;
	Final = FTextureRHIRef();
	bResetHistory = bResetHistory || bNeedsClear;

	if (NumUpdates == 0 && !bResetHistory)
	{
		return false;
	}

	// Bindings are built before updates run, so predict which ping-pong texture will hold the last result.
	Final = NumUpdates % 2 != 0 ? Current : Previous;

	if (bResetHistory)
	{
		// RDG borrows resource names; its work can outlive this storage.
		const TCHAR* GraphName = **GraphBuilder.AllocObject<FString>(Desc.Name);
		FRDGTextureRef PreviousTexture = RegisterExternalTexture(GraphBuilder, Previous, GraphName);
		GraphBuilder.UseInternalAccessMode(PreviousTexture);

		AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(PreviousTexture), Desc.ClearValue);

		GraphBuilder.SetTextureAccessFinal(PreviousTexture, ERHIAccess::SRVMask);
		bNeedsClear = false;
	}

	return bResetHistory;
}

FWaterRenderTargetStorage::FUpdate FWaterRenderTargetStorage::BeginUpdate(FRDGBuilder& GraphBuilder)
{
	check(PendingUpdates > 0);

	const TCHAR* GraphName = **GraphBuilder.AllocObject<FString>(Desc.Name);

	FUpdate Update;
	Update.OutputTexture = RegisterExternalTexture(GraphBuilder, Current, GraphName);

	GraphBuilder.UseInternalAccessMode(Update.OutputTexture);

	if (Desc.bHistory)
	{
		Update.PreviousTexture = RegisterExternalTexture(GraphBuilder, Previous, GraphName);
		GraphBuilder.UseInternalAccessMode(Update.PreviousTexture);
	}

	return Update;
}

void FWaterRenderTargetStorage::EndUpdate(FRDGBuilder& GraphBuilder, const FUpdate& Update)
{
	// Sampling passes declare their RDG reads; retain a readable final state for subsequent graphs.
	GraphBuilder.SetTextureAccessFinal(Update.OutputTexture, ERHIAccess::SRVMask);

	if (Update.PreviousTexture)
	{
		GraphBuilder.SetTextureAccessFinal(Update.PreviousTexture, ERHIAccess::SRVMask);
	}

	Swap(Current, Previous);

	--PendingUpdates;
}
