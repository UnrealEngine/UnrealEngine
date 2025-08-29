// Copyright Epic Games, Inc. All Rights Reserved.


#include "MegaPlantSkeletonVisualizerComponent.h"
#include "MegaPlantsEditorModule.h"
#include "PrimitiveDrawInterface.h"
#include "Facades/MegaPlantBranchFacade.h"
#include "Facades/MegaPlantPointFacade.h"

UMegaPlantSkeletonVisualizerComponent::UMegaPlantSkeletonVisualizerComponent()
	: SkeletonCollection(nullptr)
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

const FManagedArrayCollection* UMegaPlantSkeletonVisualizerComponent::GetCollection() const
{
	return SkeletonCollection;
}

void UMegaPlantSkeletonVisualizerComponent::SetCollection(const FManagedArrayCollection* const InSkeletonCollection)
{
	if (InSkeletonCollection == nullptr)
	{
		return;
	}

	const MegaPlants::Facades::FBranchFacade BranchFacade(*InSkeletonCollection);
	const MegaPlants::Facades::FPointFacade PointFacade(*InSkeletonCollection);
	if (!BranchFacade.IsValid() || !PointFacade.IsValid())
	{
		UE_LOG(LogMegaPlantsEditor, Error, TEXT("Failed to setup data viewport, Collection data is not valid for Mega Plants."));
		return;
	}

	SkeletonCollection = InSkeletonCollection;

	const TManagedArray<FVector3f>& PointsPositions = PointFacade.GetPositions();

	InitBounds();
	for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		FVector PreviousPosition = FVector(PointsPositions[BranchPoints[0]]);
		BBox += PreviousPosition;

		for (int32 BranchPointIndex = 1; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
		{
			FVector CurrentPosition = FVector(PointsPositions[BranchPoints[BranchPointIndex]]);

			AddLine(PreviousPosition, CurrentPosition);

			PreviousPosition = CurrentPosition;
		}
	}
}