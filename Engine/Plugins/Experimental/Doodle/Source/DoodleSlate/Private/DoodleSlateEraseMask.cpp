// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateEraseMask.h"
#include "Containers/ArrayView.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "RenderGraphBuilder.h"

namespace UE::Doodle
{

void FSlateEraseMask::SetPlacement_RenderThread(const FSlateEraseMaskPlacement& InPlacement)
{
	Placement = InPlacement;
}

void FSlateEraseMask::UpdatePath_RenderThread(int32 InFirstChangedPoint, TConstArrayView<FSlateEraseMaskPoint> InPoints)
{
	Points.SetNum(FMath::Clamp(InFirstChangedPoint, 0, Points.Num()));
	Points.Append(InPoints);
}

void FSlateEraseMask::Clear_RenderThread()
{
	Points.Empty();
}

FRDGTexture* FSlateEraseMask::GetTexture_RenderThread(FRDGBuilder& InGraphBuilder, FIntPoint InExtent)
{
	if (Points.IsEmpty())
	{
		return nullptr;
	}

	const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(InExtent
		, PF_G8
		, FClearValueBinding::White
		, TexCreate_RenderTargetable | TexCreate_ShaderResource);

	FRDGTexture* const MaskTexture = InGraphBuilder.CreateTexture(TextureDesc, TEXT("DoodleEraseMask"));

	AddEraseMaskPass_RenderThread(InGraphBuilder, MaskTexture, Points, Placement);

	return MaskTexture;
}

} // UE::Doodle
