// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantLineBatchComponent.h"
#include "MeshElementCollector.h"
#include "PrimitiveDrawInterface.h"

FMegaPlantLineSceneProxy::FMegaPlantLineSceneProxy(const UMegaPlantLineBatchComponent* InComponent)
	: FPrimitiveSceneProxy(InComponent)
	, LineComponent(InComponent)
{}

FPrimitiveViewRelevance FMegaPlantLineSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance ViewRelevance;
	ViewRelevance.bDrawRelevance = IsShown(View);
	ViewRelevance.bDynamicRelevance = true;
	ViewRelevance.bSeparateTranslucency = ViewRelevance.bNormalTranslucency = true;
	return ViewRelevance;
}

void FMegaPlantLineSceneProxy::GetDynamicMeshElements(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	uint32 VisibilityMap,
	FMeshElementCollector& Collector
) const
{
	for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
	{
		if (VisibilityMap & (1 << ViewIndex))
		{
			const FSceneView* View = Views[ViewIndex];

#if UE_ENABLE_DEBUG_DRAWING
			FPrimitiveDrawInterface* PDI = Collector.GetDebugPDI(ViewIndex);
#else	
			FPrimitiveDrawInterface* PDI = Collector.GetPDI(ViewIndex);
#endif

			LineComponent->Draw(View, PDI);
		}
	}
}

SIZE_T FMegaPlantLineSceneProxy::GetTypeHash() const
{
	static size_t UniquePointer;
	return reinterpret_cast<size_t>(&UniquePointer);
}

uint32 FMegaPlantLineSceneProxy::GetMemoryFootprint() const { return sizeof *this + GetAllocatedSize(); }

bool FMegaPlantLineSceneProxy::CanBeOccluded() const
{
	return false;
}

UMegaPlantLineBatchComponent::UMegaPlantLineBatchComponent()
{
	bAutoActivate = true;
	bTickInEditor = true;
	PrimaryComponentTick.bCanEverTick = true;
	bUseEditorCompositing = true;
	SetGenerateOverlapEvents(false);
	bIgnoreStreamingManagerUpdate = true;
	
	BBox = FBox(ForceInit);
	Bounds = FBoxSphereBounds(FVector::ZeroVector, FVector::OneVector, 1);
}

void UMegaPlantLineBatchComponent::InitBounds()
{
	BBox = FBox(ForceInit);
}

void UMegaPlantLineBatchComponent::AddLine(const FVector& InStartPos, const FVector& InEndPos, const FLinearColor& InColor)
{
	Lines.Emplace(InStartPos, InEndPos, InColor);

	BBox += InStartPos;
	BBox += InEndPos;
}

void UMegaPlantLineBatchComponent::Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) const
{
	for (const FMegaPlantLineInfo& Line : Lines)
	{
		PDI->DrawLine(
			Line.StartPos,
			Line.EndPos,
			Line.Color,
			0,
			3.0f,
			0,
			true
		);
	}
}

FPrimitiveSceneProxy* UMegaPlantLineBatchComponent::CreateSceneProxy()
{
	FMegaPlantLineSceneProxy* Proxy = new FMegaPlantLineSceneProxy(this);
	return Proxy;
}

FBoxSphereBounds UMegaPlantLineBatchComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return FBoxSphereBounds(BBox).TransformBy(LocalToWorld); 
}
