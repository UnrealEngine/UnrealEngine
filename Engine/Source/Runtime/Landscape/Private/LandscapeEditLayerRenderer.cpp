// Copyright Epic Games, Inc. All Rights Reserved.

#include "LandscapeEditLayerRenderer.h"
#include "LandscapeEditLayerMergeRenderContext.h"
#include "LandscapeLayerInfoObject.h"

#if WITH_EDITOR

ILandscapeEditLayerRenderer::FRenderParams::FRenderParams(
	UE::Landscape::EditLayers::FMergeRenderContext* InMergeRenderContext, 
	const TArrayView<FName>& InTargetLayerGroupLayerNames, 
	const TArrayView<ULandscapeLayerInfoObject*>& InTargetLayerGroupLayerInfos, 
	const UE::Landscape::EditLayers::FEditLayerRendererState& InRendererState, 
	const TArrayView<UE::Landscape::EditLayers::FComponentMergeRenderInfo>& InSortedComponentMergeRenderInfos, 
	const FTransform& InRenderAreaWorldTransform, 
	const FIntRect& InRenderAreaSectionRect, 
	int32 InNumSuccessfulRenderLayerStepsUntilBlendLayerStep) 
	: MergeRenderContext(InMergeRenderContext)
	, TargetLayerGroupLayerNames(InTargetLayerGroupLayerNames)
	, TargetLayerGroupLayerInfos(InTargetLayerGroupLayerInfos)
	, RendererState(InRendererState)
	, SortedComponentMergeRenderInfos(InSortedComponentMergeRenderInfos)
	, RenderAreaWorldTransform(InRenderAreaWorldTransform)
	, RenderAreaSectionRect(InRenderAreaSectionRect)
	, NumSuccessfulRenderLayerStepsUntilBlendLayerStep(InNumSuccessfulRenderLayerStepsUntilBlendLayerStep)
{
}

#endif // WITH_EDITOR