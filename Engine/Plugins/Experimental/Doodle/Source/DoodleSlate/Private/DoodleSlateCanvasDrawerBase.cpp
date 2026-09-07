// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawerBase.h"
#include "Geometry/DoodleGeoScene.h"

namespace UE::Doodle
{

FSlateCanvasDrawerBase::FSlateCanvasDrawerBase()
	: GeometryScene(MakeShared<FGeometryScene>())
{
}

void FSlateCanvasDrawerBase::SetDrawParams_RenderThread(FSlateSceneDrawParams InDrawParams)
{
	DrawParams = MoveTemp(InDrawParams);
}

void FSlateCanvasDrawerBase::SetGeometryScene_RenderThread(TSharedRef<const FGeometryScene> InGeometryScene)
{
	// Guard against unexpected re-entry when using the GeometryScene. bGeometrySceneGuard is expected to always return false here.
	if (!ensureMsgf(!bGeometrySceneGuard, TEXT("Tried to set GeometryScene while it is being processed by another function in this drawer")))
	{
		return;
	}

	// Drawing bounds every per-primitive array with a single primitive count, so ranges that disagree would be indexed out of bounds
	if (!ensureMsgf(InGeometryScene->PrimitiveVertexStarts.Num() == InGeometryScene->PrimitiveTriangleStarts.Num()
		, TEXT("Tried to set a GeometryScene with %d vertex ranges against %d triangle ranges")
		, InGeometryScene->PrimitiveVertexStarts.Num()
		, InGeometryScene->PrimitiveTriangleStarts.Num()))
	{
		return;
	}

	if (!ensureMsgf(InGeometryScene->PrimitiveFillVertexStarts.Num() == InGeometryScene->PrimitiveVertexStarts.Num()
		&& InGeometryScene->PrimitiveVertexColors.Num() == InGeometryScene->PrimitiveVertexStarts.Num()
		, TEXT("Tried to set a GeometryScene with %d vertex ranges against %d fill ranges and %d vertex colors")
		, InGeometryScene->PrimitiveVertexStarts.Num()
		, InGeometryScene->PrimitiveFillVertexStarts.Num()
		, InGeometryScene->PrimitiveVertexColors.Num()))
	{
		return;
	}

	GeometryScene = MoveTemp(InGeometryScene);
}

} // UE::Doodle
