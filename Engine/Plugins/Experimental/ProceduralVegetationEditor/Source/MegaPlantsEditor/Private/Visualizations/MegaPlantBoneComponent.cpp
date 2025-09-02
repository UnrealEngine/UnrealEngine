// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantBoneComponent.h"
#include "MeshElementCollector.h"
#include "SkeletalDebugRendering.h"
#include "Facades/MegaPlantBoneFacade.h"
#include "SkeletalMesh/SkinWeightsPaintTool.h"

FMegaPlantBoneSceneProxy::FMegaPlantBoneSceneProxy(const UMegaPlantBoneComponent* InComponent)
	: FPrimitiveSceneProxy(InComponent)
	, BoneComponent(InComponent)
{}

FPrimitiveViewRelevance FMegaPlantBoneSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance ViewRelevance;
	ViewRelevance.bDrawRelevance = IsShown(View);
	ViewRelevance.bDynamicRelevance = true;
	ViewRelevance.bSeparateTranslucency = ViewRelevance.bNormalTranslucency = true;
	return ViewRelevance;
}

void FMegaPlantBoneSceneProxy::GetDynamicMeshElements(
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

			BoneComponent->Draw(View, PDI);
		}
	}
}

SIZE_T FMegaPlantBoneSceneProxy::GetTypeHash() const
{
	static size_t UniquePointer;
	return reinterpret_cast<size_t>(&UniquePointer);
}

uint32 FMegaPlantBoneSceneProxy::GetMemoryFootprint() const { return sizeof *this + GetAllocatedSize(); }

bool FMegaPlantBoneSceneProxy::CanBeOccluded() const
{
	return false;
}

UMegaPlantBoneComponent::UMegaPlantBoneComponent()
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

void UMegaPlantBoneComponent::InitBounds()
{
	BBox = FBox(ForceInit);
}

void UMegaPlantBoneComponent::AddBone(const FVector& InStartPos, const FVector& InEndPos, const FLinearColor& InColor)
{
	Bones.Emplace(InStartPos, InEndPos, InColor);

	BBox += InStartPos;
	BBox += InEndPos;
}

void UMegaPlantBoneComponent::Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) const
{
	for (const FMegaPlantBoneInfo& Bone : Bones)
	{
		SkeletalDebugRendering::DrawWireBone(PDI,Bone.StartPos, Bone.EndPos, Bone.Color,SDPG_MAX,2);
	}
}

FPrimitiveSceneProxy* UMegaPlantBoneComponent::CreateSceneProxy()
{
	FMegaPlantBoneSceneProxy* Proxy = new FMegaPlantBoneSceneProxy(this);
	return Proxy;
}

FBoxSphereBounds UMegaPlantBoneComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return FBoxSphereBounds(BBox).TransformBy(LocalToWorld); 
}

void UMegaPlantBoneComponent::SetCollection(const FManagedArrayCollection* const InSkeletonCollection)
{
	if (InSkeletonCollection == nullptr)
	{
		return;
	}

	Bones.Empty();
	InitBounds();
	
	const MegaPlants::Facades::FBoneFacade BoneFacade = MegaPlants::Facades::FBoneFacade(*InSkeletonCollection);
	TArray<MegaPlants::Facades::FBoneNode> BoneNodes = BoneFacade.GetBoneDataFromCollection();

	for (int i=0; i < BoneNodes.Num(); i++)
	{
		MegaPlants::Facades::FBoneNode* ParentNode = BoneNodes.FindByPredicate([&](const MegaPlants::Facades::FBoneNode& BoneNode)
		{
			return BoneNode.BoneIndex == BoneNodes[i].ParentBoneIndex;
		});

		FVector StartPos = ParentNode ? ParentNode->AbsolutePosition : BoneNodes[i].AbsolutePosition;
		AddBone(StartPos,BoneNodes[i].AbsolutePosition, SkeletalDebugRendering::GetSemiRandomColorForBone(i));
	}
}

int UMegaPlantBoneComponent::GetBoneCount()
{
	return Bones.Num();
}
