// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleSlateCanvasDrawerBase.h"
#include "Geometry/DoodleGeoScene.h"

namespace UE::Doodle
{

FSlateCanvasDrawerBase::FSlateCanvasDrawerBase()
	: GeometryScene(MakeShared<FGeometryScene>())
	, GeometryErase(MakeShared<FGeometrySceneErase>())
{
}

void FSlateCanvasDrawerBase::SetGeometryErase_RenderThread(TSharedRef<const FGeometrySceneErase> InGeometryErase)
{
	if (!ensureMsgf(!bGeometrySceneGuard, TEXT("Tried to set GeometryErase while it is being processed by another function in this drawer")))
	{
		return;
	}

	GeometryErase = MoveTemp(InGeometryErase);
	GeometryEraseBuffers = FGeometryEraseBuffers();
	bGeometryEraseUploaded = false;
	++DrawChangeId;
}

void FSlateCanvasDrawerBase::SetDrawParams_RenderThread(FSlateSceneDrawParams InDrawParams)
{
	{
		// Avoid redrawing if only global opacity changed
		TGuardValue<float> GlobalOpacityGuard(InDrawParams.GlobalOpacity, DrawParams.GlobalOpacity);
		if (!InDrawParams.Equals(DrawParams))
		{
			++DrawChangeId;
		}
	}

	DrawParams = MoveTemp(InDrawParams);
}

void FSlateCanvasDrawerBase::SetGeometryScene_RenderThread(TSharedRef<const FGeometryScene> InGeometryScene, TArray<FTransform2f> InPrimitiveTransforms)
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

	if (!ensureMsgf(InGeometryScene->VertexColors.Num() == InGeometryScene->Vertices.Num()
		, TEXT("Tried to set a GeometryScene with %d vertices against %d vertex colors")
		, InGeometryScene->Vertices.Num()
		, InGeometryScene->VertexColors.Num()))
	{
		return;
	}

	// Every vertex looks up the transform of its primitive, so fewer transforms than primitives would be read out of bounds
	if (!ensureMsgf(InPrimitiveTransforms.Num() == InGeometryScene->PrimitiveVertexStarts.Num()
		, TEXT("Tried to set a GeometryScene with %d primitives against %d primitive transforms")
		, InGeometryScene->PrimitiveVertexStarts.Num()
		, InPrimitiveTransforms.Num()))
	{
		return;
	}

	GeometryScene = MoveTemp(InGeometryScene);
	GeometrySceneBuffers = FGeometrySceneBuffers();

	PrimitiveTransforms = MoveTemp(InPrimitiveTransforms);
	PrimitiveTransformsBuffer.SafeRelease();
	++DrawChangeId;
}

void FSlateCanvasDrawerBase::SetPrimitiveTransforms_RenderThread(TArray<FTransform2f> InPrimitiveTransforms)
{
	if (!ensureMsgf(!bGeometrySceneGuard, TEXT("Tried to set PrimitiveTransforms while GeometryScene is being processed by another function in this drawer")))
	{
		return;
	}

	if (!ensureMsgf(InPrimitiveTransforms.Num() == GeometryScene->PrimitiveVertexStarts.Num()
		, TEXT("Tried to set %d primitive transforms against a GeometryScene with %d primitives")
		, InPrimitiveTransforms.Num()
		, GeometryScene->PrimitiveVertexStarts.Num()))
	{
		return;
	}

	PrimitiveTransforms = MoveTemp(InPrimitiveTransforms);
	PrimitiveTransformsBuffer.SafeRelease();
	++DrawChangeId;
}

const FGeometrySceneBuffers& FSlateCanvasDrawerBase::GetGeometrySceneBuffers_RenderThread(FRHICommandListBase& InRHICmdList)
{
	if (!GeometrySceneBuffers.IsValid())
	{
		GeometrySceneBuffers = CreateGeometrySceneBuffers(InRHICmdList, GeometryScene.Get());
	}
	return GeometrySceneBuffers;
}

const FGeometryEraseBuffers& FSlateCanvasDrawerBase::GetGeometryEraseBuffers_RenderThread(FRHICommandListBase& InRHICmdList)
{
	// Erase data that erases nothing stays without buffers, so it is only tried once
	if (!bGeometryEraseUploaded)
	{
		GeometryEraseBuffers = CreateGeometryEraseBuffers(InRHICmdList, GeometryErase.Get());
		bGeometryEraseUploaded = true;
	}
	return GeometryEraseBuffers;
}

const FShaderResourceViewRHIRef& FSlateCanvasDrawerBase::GetPrimitiveTransformsBuffer_RenderThread(FRHICommandListBase& InRHICmdList)
{
	if (!PrimitiveTransformsBuffer.IsValid())
	{
		PrimitiveTransformsBuffer = CreatePrimitiveTransformsBuffer(InRHICmdList, PrimitiveTransforms);
	}
	return PrimitiveTransformsBuffer;
}

} // UE::Doodle
