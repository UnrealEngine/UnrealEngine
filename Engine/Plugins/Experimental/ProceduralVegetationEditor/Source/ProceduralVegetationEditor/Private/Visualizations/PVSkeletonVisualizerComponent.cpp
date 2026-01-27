// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVSkeletonVisualizerComponent.h"

#include "PrimitiveDrawInterface.h"
#include "ProceduralVegetationEditorModule.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVPointFacade.h"
#include "Facades/PVTreeFacade.h"

#include "Helpers/PVUtilities.h"

UPVSkeletonVisualizerComponent::UPVSkeletonVisualizerComponent()
	: SkeletonCollection(nullptr)
{
	bAutoActivate = true;
	bTickInEditor = true;
	PrimaryComponentTick.bCanEverTick = true;
	bUseEditorCompositing = true;
	SetGenerateOverlapEvents(false);
	SetIgnoreStreamingManagerUpdate(true);

	BBox = FBox(ForceInit);
	Bounds = FBoxSphereBounds(FVector::ZeroVector, FVector::OneVector, 1);
}

const FManagedArrayCollection* UPVSkeletonVisualizerComponent::GetCollection() const
{
	return SkeletonCollection;
}

void UPVSkeletonVisualizerComponent::SetCollection(const FManagedArrayCollection* const InSkeletonCollection)
{
	if (InSkeletonCollection == nullptr)
	{
		return;
	}

	const PV::Facades::FBranchFacade BranchFacade(*InSkeletonCollection);
	const PV::Facades::FPointFacade PointFacade(*InSkeletonCollection);
	if (!BranchFacade.IsValid() || !PointFacade.IsValid())
	{
		UE_LOG(LogProceduralVegetationEditor, Error, TEXT("Failed to setup data viewport, Collection data is not valid for Procedural Vegetation."));
		return;
	}

	SkeletonCollection = InSkeletonCollection;
	
	TArray<FLinearColor> PointColors = GetVisualizationColors();

	const TManagedArray<FVector3f>& PointsPositions = PointFacade.GetPositions();

	InitBounds();
	for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		FVector PreviousPosition = FVector(PointsPositions[BranchPoints[0]]);
		BBox += PreviousPosition;

		for (int32 BranchPointIndex = 1; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
		{
			const int32 PointIndex = BranchPoints[BranchPointIndex];
			FVector CurrentPosition = FVector(PointsPositions[PointIndex]);

			AddLine(PreviousPosition, CurrentPosition, PointColors[PointIndex], ESceneDepthPriorityGroup::SDPG_World, EPointDrawSettings::End);

			PreviousPosition = CurrentPosition;
		}
	}
}

ESkeletonVisualizationModes UPVSkeletonVisualizerComponent::GetVisualizationMode() const
{
	return CurrentVisualizationMode;
}

void UPVSkeletonVisualizerComponent::SetVisualizationMode(ESkeletonVisualizationModes InMode)
{
	CurrentVisualizationMode = InMode;
	SetCollection(GetCollection());
}

TArray<FLinearColor> UPVSkeletonVisualizerComponent::GetVisualizationColors() const
{
	const int32 NumPoints = SkeletonCollection->NumElements(PV::GroupNames::PointGroup);

	TArray<FLinearColor> PointColors;
	PointColors.Init(FLinearColor::White, NumPoints);

	TArray<float> VisualizationValues = PV::Facades::FTreeFacade::GetVisualizationValues(*SkeletonCollection, CurrentVisualizationMode);

	if (VisualizationValues.IsEmpty())
	{
		return PointColors;
	}

	const float MaxValue = *Algo::MaxElement(VisualizationValues);
	const float MinValue = *Algo::MinElement(VisualizationValues);
	const float Range = MaxValue - MinValue;

	if (Range < UE_SMALL_NUMBER)
	{
		PointColors.Init(FLinearColor::Black, NumPoints);
	}
	else
	{
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			PointColors[Index] = PV::Utilities::GetRandomHueColor(1 - (VisualizationValues[Index] - MinValue) / Range);
		}
	}

	return PointColors;
}
