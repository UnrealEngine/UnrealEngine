// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PVSkeletonEditSettings.h"

#include "DataTypes/PVGrowthData.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVBudVectorsFacade.h"
#include "Facades/PVPointFacade.h"

#include "Implementations/PVCarve.h"

#if WITH_EDITOR

FName UPVSkeletonEditSettings::GetDefaultNodeName() const
{
	return FName(TEXT("Skeleton Edit"));
}

FText UPVSkeletonEditSettings::GetNodeTooltipText() const
{
	return FText::FromString("Skeleton Edit");
}

FLinearColor UPVSkeletonEditSettings::GetNodeTitleColor() const
{
	return FLinearColor(FColor::Emerald);
}

#endif

FPCGDataTypeIdentifier UPVSkeletonEditSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};
}

FPCGDataTypeIdentifier UPVSkeletonEditSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{FPVDataTypeInfoGrowth::AsId()};
}

FPCGElementPtr UPVSkeletonEditSettings::CreateElement() const
{
	return MakeShared<FPVSkeletonEditElement>();
}

bool FPVSkeletonEditElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVObjectInteractionElement::ExecuteInternal);

	check(InContext);

	const UPVSkeletonEditSettings* InputSettings = InContext->GetInputSettings<UPVSkeletonEditSettings>();
	check(InputSettings);

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (!Inputs.IsEmpty())
	{
		if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Inputs[0].Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();

			PV::Facades::FPointFacade PointFacade(OutCollection);
			PV::Facades::FBranchFacade BranchFacade(OutCollection);
			PV::Facades::FFoliageFacade FoliageFacade(OutCollection);
			PV::Facades::FBudVectorsFacade BudVectorsFacade(OutCollection);

			const auto GetParentPoint = [&](const int32 BranchIndex) -> int32
				{
					const int32 RootPointIndex = BranchFacade.GetRootPoint(BranchIndex);
					if (RootPointIndex != INDEX_NONE)
					{
						const float PointLFR = PointFacade.GetLengthFromRoot(RootPointIndex);
						const int32 ParentBranchIndex = BranchFacade.GetParentBranchIndex(BranchIndex);
						if (ParentBranchIndex != INDEX_NONE)
						{
							const TArray<int32>& ParentBranchPoints = BranchFacade.GetPoints(ParentBranchIndex);
							for (int32 BranchPointIndex = 0; BranchPointIndex < ParentBranchPoints.Num(); BranchPointIndex++)
							{
								if (PointFacade.GetLengthFromRoot(ParentBranchPoints[BranchPointIndex]) >= PointLFR)
								{
									return ParentBranchPoints[BranchPointIndex];
								}
							}
						}
					}
					return INDEX_NONE;
				};

			const TArray<FVector3f>& Offsets = InputSettings->SkeletonEditSettings.RelativeOffsets;

			const int32* MaxBudNumber = Algo::MaxElement(PointFacade.GetBudNumbersAttribute());
			if (MaxBudNumber && Offsets.Num() <= *MaxBudNumber + 1)
			{
				TManagedArray<FVector3f>& Positions = PointFacade.ModifyPositions();
				TManagedArray<FVector3f>& FoliagePositions = FoliageFacade.ModifyPivotPositions();
				TManagedArray<TArray<FVector3f>>& BudDirections = BudVectorsFacade.ModifyBudDirections();

				const TArray<FVector3f> OriginalPositions = Positions.GetConstArray();

				for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); BranchIndex++)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); BranchPointIndex++)
					{
						const int32 PointIndex = BranchPoints[BranchPointIndex];
						const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
						Positions[PointIndex] += Offsets[PointBudNumber];

						const int32 PreviousPointIndex = BranchPointIndex > 0
							? BranchPoints[BranchPointIndex - 1]
							: GetParentPoint(BranchIndex);
						if (PreviousPointIndex != INDEX_NONE)
						{
							const FVector3f OldDirection = OriginalPositions[PointIndex] - OriginalPositions[PreviousPointIndex];
							const FVector3f NewDirection = Positions[PointIndex] - Positions[PreviousPointIndex];
							const FQuat4f Rotation = FQuat4f::FindBetweenVectors(OldDirection, NewDirection);

							TArray<FVector3f>& BudDirection = BudDirections[PointIndex];
							BudDirection[PV::Facades::BudDirectionsApical] = Rotation.RotateVector(BudDirection[PV::Facades::BudDirectionsApical]);
							BudDirection[PV::Facades::BudDirectionsAxillary] = Rotation.RotateVector(BudDirection[PV::Facades::BudDirectionsAxillary]);
							BudDirection[PV::Facades::BudDirectionsGuideCurve] = Rotation.RotateVector(BudDirection[PV::Facades::BudDirectionsGuideCurve]);
							BudDirection[PV::Facades::BudDirectionsUpVector] = Rotation.RotateVector(BudDirection[PV::Facades::BudDirectionsUpVector]);

							const float PointLFR = PointFacade.GetLengthFromRoot(PointIndex);
							const float PreviousPointLFR = PointFacade.GetLengthFromRoot(PreviousPointIndex);
							for (const int32 FoliageEntryId : FoliageFacade.GetFoliageEntryIdsForBranch(BranchIndex))
							{
								const float FoliageLFR = FoliageFacade.GetLengthFromRoot(FoliageEntryId);
								if (FoliageLFR <= PointLFR && FoliageLFR > PreviousPointLFR)
								{
									FoliagePositions[FoliageEntryId] += Offsets[PointBudNumber];
									FoliageFacade.SetUpVector(
										FoliageEntryId,
										Rotation.RotateVector(FoliageFacade.GetUpVector(FoliageEntryId))
									);
									FoliageFacade.SetNormalVector(
										FoliageEntryId,
										Rotation.RotateVector(FoliageFacade.GetNormalVector(FoliageEntryId))
									);
								}
							}
						}
					}
				}
			}
			
			TArray<bool> RemovedPoints = InputSettings->SkeletonEditSettings.RemovedPoints;

			TArray<bool> PointsToRemove;
			TArray<bool> BranchesToRemove;
			TArray<bool> FoliageInstancesToRemove;
			if (MaxBudNumber && RemovedPoints.Num() <= *MaxBudNumber + 1)
			{
				PointsToRemove.Init(false, PointFacade.GetElementCount());
				BranchesToRemove.Init(false, BranchFacade.GetElementCount());
				FoliageInstancesToRemove.Init(false, FoliageFacade.NumFoliageEntries());

				for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); BranchIndex++)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					bool bAllPointsRemoved = true;
					int32 FirstPointRemovedIndex = INDEX_NONE;
					for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num(); BranchPointIndex++)
					{
						const int32 PointIndex = BranchPoints[BranchPointIndex];
						const int32 PointBudNumber = PointFacade.GetBudNumber(PointIndex);
						PointsToRemove[PointIndex] = RemovedPoints[PointBudNumber];
						
						bAllPointsRemoved &= PointsToRemove[PointIndex];
						if (PointsToRemove[PointIndex])
						{
							if (FirstPointRemovedIndex == INDEX_NONE)
							{
								FirstPointRemovedIndex = BranchPointIndex;
							}
							const int32 PreviousPointIndex = BranchPointIndex > 0
								? BranchPoints[BranchPointIndex - 1]
								: GetParentPoint(BranchIndex);
							const float PointLFR = PointFacade.GetLengthFromRoot(PointIndex);
							const float PreviousPointLFR = PointFacade.GetLengthFromRoot(PreviousPointIndex);
							for (const int32 FoliageEntryId : FoliageFacade.GetFoliageEntryIdsForBranch(BranchIndex))
							{
								const float FoliageLFR = FoliageFacade.GetLengthFromRoot(FoliageEntryId);
								if (FoliageLFR <= PointLFR && FoliageLFR > PreviousPointLFR)
								{
									FoliageInstancesToRemove[FoliageEntryId] = true;
								}
							}
						}
					}
					BranchesToRemove[BranchIndex] = bAllPointsRemoved;

					if (FirstPointRemovedIndex != INDEX_NONE)
					{
						const float Ratio = static_cast<float>(FirstPointRemovedIndex) / static_cast<float>(BranchPoints.Num());
						// Rescale the branches based on the cut point
						for (int32 Index = 0; Index <= FirstPointRemovedIndex; ++Index)
						{
							PointFacade.SetPointScale(BranchPoints[Index], PointFacade.GetPointScale(BranchPoints[Index]) * Ratio);
						}
						for (int32 ChildBranch : BranchFacade.GetChildren(BranchIndex))
						{
							if (const int32 ChildBranchIndex = BranchFacade.GetBranchNumbers().Find(ChildBranch); ChildBranchIndex != INDEX_NONE)
							{
								for (int32 ChildBranchPoint : BranchFacade.GetPoints(ChildBranchIndex))
								{
									PointFacade.SetPointScale(ChildBranchPoint, PointFacade.GetPointScale(ChildBranchPoint) * Ratio);
								}
							}
						}
					}
				}

				const FManagedArrayCollection InCollection = OutCollection;
				FPVCarve::RemoveEntriesAndRecomputeAttributes(
					OutCollection,
					InCollection,
					PointsToRemove,
					BranchesToRemove,
					FoliageInstancesToRemove
				);
			}

			UPVData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
			OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
			InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
		}
	}

	return true;
}
