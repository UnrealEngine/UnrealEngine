// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicData/WaterRenderTargetViewArray.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderTargetPool.h"
#include "RHICommandList.h"
#include "Containers/Array.h"
#include "Math/NumericLimits.h"

void FWaterRenderTargetViewArray::Reset()
{
	PublishedStates.Reset();
	PublishedTexture.SafeRelease();
}

void FWaterRenderTargetViewArray::Prepare(const FString& Name, TConstArrayView<FWaterRenderTargetViewOutput> Outputs)
{
	ResourceName = Name;
	PublishedStates.Reset();

	TArray<FWaterRenderTargetViewOutput> SortedOutputs(Outputs);

	// Stable slice assignment keeps bindings independent of map iteration order.
	SortedOutputs.Sort([](const FWaterRenderTargetViewOutput& A, const FWaterRenderTargetViewOutput& B) { return A.ViewKey < B.ViewKey; });

	for (const FWaterRenderTargetViewOutput& Output : SortedOutputs)
	{
		if (Output.State.Texture)
		{
			FWaterPlacedRenderTargetState State = Output.State;
			State.SliceIndex = PublishedStates.Num();
			PublishedStates.Add(Output.ViewKey, MoveTemp(State));
		}
	}

	if (PublishedStates.IsEmpty())
	{
		PublishedTexture.SafeRelease();
		return;
	}

	const FRHITextureDesc& SourceDesc = PublishedStates.CreateConstIterator().Value().Texture->GetDesc();
	for (const TPair<uint32, FWaterPlacedRenderTargetState>& Entry : PublishedStates)
	{
		const FRHITextureDesc& OtherDesc = Entry.Value.Texture->GetDesc();
		check(OtherDesc.Extent == SourceDesc.Extent && OtherDesc.Format == SourceDesc.Format);
	}

	if (!PublishedTexture || PublishedTexture->GetDesc().ArraySize != PublishedStates.Num() ||
		PublishedTexture->GetDesc().Extent != SourceDesc.Extent || PublishedTexture->GetDesc().Format != SourceDesc.Format)
	{
		const FRHITextureCreateDesc TextureDesc = FRHITextureCreateDesc::Create2DArray(
			*ResourceName, SourceDesc.Extent.X, SourceDesc.Extent.Y, PublishedStates.Num(), SourceDesc.Format)
			.SetFlags(ETextureCreateFlags::ShaderResource)
			.SetInitialState(ERHIAccess::SRVMask);
		PublishedTexture = FRHICommandListExecutor::GetImmediateCommandList().CreateTexture(TextureDesc);
	}
}

void FWaterRenderTargetViewArray::Publish(FRDGBuilder& GraphBuilder)
{
	if (!PublishedTexture)
	{
		return;
	}

	// Keep the borrowed RDG name alive even if the stage is removed while graph work is still pending.
	const TCHAR* GraphName = **GraphBuilder.AllocObject<FString>(ResourceName);
	FRDGTextureRef Output = RegisterExternalTexture(GraphBuilder, PublishedTexture, GraphName);
	GraphBuilder.UseInternalAccessMode(Output);

	for (const TPair<uint32, FWaterPlacedRenderTargetState>& Entry : PublishedStates)
	{
		const FWaterPlacedRenderTargetState& State = Entry.Value;
		FRDGTextureRef Source = RegisterExternalTexture(GraphBuilder, State.Texture, GraphName);
		GraphBuilder.UseInternalAccessMode(Source);
		FRHICopyTextureInfo CopyInfo;
		CopyInfo.DestSliceIndex = State.SliceIndex;
		CopyInfo.NumSlices = 1;

		AddCopyTexturePass(GraphBuilder, Source, Output, CopyInfo);
		GraphBuilder.SetTextureAccessFinal(Source, ERHIAccess::SRVMask);
	}

	GraphBuilder.SetTextureAccessFinal(Output, ERHIAccess::SRVMask);
}

const FWaterPlacedRenderTargetState* FWaterRenderTargetViewArray::FindStateForView(uint32 ViewKey, int32 ZoneIndex, const FVector2D& Position) const
{
	if (const FWaterPlacedRenderTargetState* State = PublishedStates.Find(ViewKey); State && State->Placement.ZoneIndex == ZoneIndex)
	{
		return State;
	}

	// Reader-only views borrow the nearest writer in their zone.
	const FWaterPlacedRenderTargetState* Nearest = nullptr;
	double NearestDistanceSquared = TNumericLimits<double>::Max();
	for (const TPair<uint32, FWaterPlacedRenderTargetState>& Entry : PublishedStates)
	{
		const FWaterPlacedRenderTargetState& State = Entry.Value;
		const double DistanceSquared = FVector2D::DistSquared(Position, State.Placement.WorldPosition);
		if (State.Placement.ZoneIndex == ZoneIndex && DistanceSquared < NearestDistanceSquared)
		{
			Nearest = &State;
			NearestDistanceSquared = DistanceSquared;
		}
	}

	return Nearest;
}
