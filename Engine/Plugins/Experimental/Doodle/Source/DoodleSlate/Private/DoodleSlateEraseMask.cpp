// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleSlateEraseMask.h"
#include "Algo/AnyOf.h"
#include "Containers/ArrayView.h"
#include "DoodleSlateCanvasDrawerFunctions.h"
#include "RenderGraphBuilder.h"

namespace UE::Doodle
{

void FSlateEraseMask::SetPlacement_RenderThread(const FSlateEraseMaskPlacement& InPlacement)
{
	Placement = InPlacement;
}

void FSlateEraseMask::UpdatePath_RenderThread(int32 InFirstChangedPoint, TConstArrayView<FSlateEraseMaskPoint> InPoints, const FEraserStyle& InStyle)
{
	TriangleCorners.Empty();
	Boxes.Empty();
	BrushPaths.SetNum(1);

	TArray<FSlateEraseMaskPoint>& Path = BrushPaths[0];
	Path.SetNum(FMath::Clamp(InFirstChangedPoint, 0, Path.Num()));
	Path.Append(InPoints);
	Style = InStyle;
}

void FSlateEraseMask::UpdateArea_RenderThread(TArray<FSlateEraseMaskPoint>&& InTriangleCorners, TArray<FSlateEraseMaskPoint>&& InBoxes, TArray<TArray<FSlateEraseMaskPoint>>&& InBrushPaths, const FEraserStyle& InStyle)
{
	TriangleCorners = MoveTemp(InTriangleCorners);
	Boxes = MoveTemp(InBoxes);
	BrushPaths = MoveTemp(InBrushPaths);
	Style = InStyle;
}

void FSlateEraseMask::Clear_RenderThread()
{
	TriangleCorners.Empty();
	Boxes.Empty();
	BrushPaths.Empty();
}

bool FSlateEraseMask::IsSoft_RenderThread() const
{
	return HidesAnything() && !Style.Tip.IsHard();
}

FRDGTexture* FSlateEraseMask::GetTexture_RenderThread(FRDGBuilder& InGraphBuilder, FIntPoint InExtent)
{
	if (!HidesAnything())
	{
		return nullptr;
	}

	// The clear color hides nothing. Red 1 is far outside the fully hidden area, and green 1 is fully visible.
	const FRDGTextureDesc TextureDesc = FRDGTextureDesc::Create2D(InExtent
		, PF_R8G8
		, FClearValueBinding(FLinearColor(1.f, 1.f, 0.f, 0.f))
		, TexCreate_RenderTargetable | TexCreate_ShaderResource);

	FRDGTexture* const MaskTexture = InGraphBuilder.CreateTexture(TextureDesc, TEXT("DoodleEraseMask"));

	AddEraseMaskPass_RenderThread(InGraphBuilder, MaskTexture, TriangleCorners, Boxes, BrushPaths, Placement, Style);

	return MaskTexture;
}

bool FSlateEraseMask::HidesAnything() const
{
	if (!TriangleCorners.IsEmpty() || !Boxes.IsEmpty())
	{
		return true;
	}

	return Algo::AnyOf(BrushPaths,
		[](const TArray<FSlateEraseMaskPoint>& InBrushPath)
		{
			return !InBrushPath.IsEmpty();
		});
}

} // UE::Doodle
