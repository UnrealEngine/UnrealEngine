// Copyright Epic Games, Inc. All Rights Reserved.

#include "Facades/PVTreeFacade.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVFoliageFacade.h"
#include "Facades/PVMetaInfoFacade.h"
#include "Facades/PVPointFacade.h"
#include "Helpers/PVAttributesHelper.h"
#include "Helpers/PVPlantTraversalHelper.h"

#include "GeometryCollection/ManagedArrayAccessor.h"

namespace PV::Facades
{
	FRemoveEntriesResult FTreeFacade::RemoveEntriesAndReIndexAttributes(FManagedArrayCollection& OutCollection, TArray<bool>& PointsToRemove,
		TArray<bool>& BranchesToRemove, TArray<bool>& FoliageInstancesToRemove)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PV::Facades::FTreeFacade::RemoveEntriesAndReIndexAttributes);

		FBranchFacade BranchFacadeOut(OutCollection);
		FPointFacade PointFacadeOut(OutCollection);
		FFoliageFacade FoliageFacadeOut(OutCollection);

		TMap<int32, int32> PointsOldIDsToNewIDs = IShrinkable::RemoveEntries(PointFacadeOut, PointsToRemove);
		TMap<int32, int32> BranchesOldIDsToNewIDs = IShrinkable::RemoveEntries(BranchFacadeOut, BranchesToRemove);
		TMap<int32, int32> FoliageInstancesOldIDsToNewIDs = IShrinkable::RemoveEntries(FoliageFacadeOut, FoliageInstancesToRemove);

		const int32 NumOfBranches = BranchFacadeOut.GetElementCount();
		TSet<int32> CurrentBranchNumbers;
		CurrentBranchNumbers.Reserve(NumOfBranches);
		for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; ++BranchIndex)
		{
			CurrentBranchNumbers.Add(BranchFacadeOut.GetBranchNumber(BranchIndex));
		}

		for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; ++BranchIndex)
		{
			TArray<int32> UpdatedPoints;
			const TArray<int32>& BranchPoints = BranchFacadeOut.GetPoints(BranchIndex);
			for (const int32& PointIndex : BranchPoints)
			{
				if (PointsOldIDsToNewIDs.Contains(PointIndex))
				{
					UpdatedPoints.Add(PointsOldIDsToNewIDs[PointIndex]);
				}
				else if (!PointsToRemove[PointIndex])
				{
					UpdatedPoints.Add(PointIndex);
				}
			}
			BranchFacadeOut.SetPoints(BranchIndex, UpdatedPoints);

			TArray<int32> UpdatedParents;
			const TArray<int32>& BranchParents = BranchFacadeOut.GetParents(BranchIndex);
			for (const int32& BranchNumber : BranchParents)
			{
				if (BranchNumber == 0 || CurrentBranchNumbers.Contains(BranchNumber))
				{
					UpdatedParents.Add(BranchNumber);
				}
			}
			BranchFacadeOut.SetParents(BranchIndex, UpdatedParents);

			TArray<int32> UpdatedChildren;
			const TArray<int32>& BranchChildren = BranchFacadeOut.GetChildren(BranchIndex);
			for (const int32& BranchNumber : BranchChildren)
			{
				if (CurrentBranchNumbers.Contains(BranchNumber))
				{
					UpdatedChildren.Add(BranchNumber);
				}
			}
			BranchFacadeOut.SetChildren(BranchIndex, UpdatedChildren);

			TArray<int32> UpdatedFoliageInstances;
			const TArray<int32>& FoliageInstances = FoliageFacadeOut.GetFoliageEntryIdsForBranch(BranchIndex);
			for (const int32& FoliageInstanceIndex : FoliageInstances)
			{
				if (FoliageInstancesOldIDsToNewIDs.Contains(FoliageInstanceIndex))
				{
					const int32 NewFoliageInstanceID = FoliageInstancesOldIDsToNewIDs[FoliageInstanceIndex];
					UpdatedFoliageInstances.Add(NewFoliageInstanceID);
					FoliageFacadeOut.SetFoliageBranchId(NewFoliageInstanceID, BranchIndex);
				}
				else if (!FoliageInstancesToRemove[FoliageInstanceIndex])
				{
					UpdatedFoliageInstances.Add(FoliageInstanceIndex);
				}
			}
			FoliageFacadeOut.SetFoliageIdsArray(BranchIndex, UpdatedFoliageInstances);
		}

		FRemoveEntriesResult Result = {
			.PointsOldIDsToNewIDs = MoveTemp(PointsOldIDsToNewIDs),
			.BranchesOldIDsToNewIDs = MoveTemp(BranchesOldIDsToNewIDs),
			.FoliageInstancesOldIDsToNewIDs = MoveTemp(FoliageInstancesOldIDsToNewIDs)
		};

		return Result;
	}

	void FTreeFacade::RemoveBranches(const FBranchFacade& InBranchFacade, TArray<int>& InBranchesToRemove, FManagedArrayCollection& OutCollection)
	{
		FBranchFacade BranchFacadeOut(OutCollection);
		FPointFacade PointFacadeOut(OutCollection);
		FFoliageFacade FoliageFacadeOut(OutCollection);

		for (int32 i = InBranchesToRemove.Num() - 1; i >= 0 ; i--)
		{
			GatherChildBranches(InBranchFacade, InBranchesToRemove[i], InBranchesToRemove);
		}
			
		TArray<bool> BranchesToRemove;
		BranchesToRemove.Init(false, BranchFacadeOut.GetElementCount());

		TArray<bool> PointsToRemove;
		PointsToRemove.Init(false, PointFacadeOut.GetElementCount());
	
		TArray<bool> FoliageInstancesToRemove;
		FoliageInstancesToRemove.Init(false, FoliageFacadeOut.GetElementCount());
	
		for (int32 i = 0; i < InBranchesToRemove.Num(); i++)
		{
			BranchesToRemove[InBranchesToRemove[i]] = true;
		
			for (const int32& P : BranchFacadeOut.GetPoints(InBranchesToRemove[i]))
			{
				PointsToRemove[P] = true;
			}
			for (const int32& FId : FoliageFacadeOut.GetFoliageEntryIdsForBranch(InBranchesToRemove[i]))
			{
				FoliageInstancesToRemove[FId] = true;
			}	
		}

		FRemoveEntriesResult RemoveEntriesResult = RemoveEntriesAndReIndexAttributes(
			OutCollection, PointsToRemove, BranchesToRemove, FoliageInstancesToRemove);
	}

	int32 FTreeFacade::GetGenerationNumberFromSourceBud(const FManagedArrayCollection& Collection, int32 BranchIndex)
	{
		const FBranchFacade BranchFacade(Collection);
		const FPointFacade PointFacade(Collection);
		
		const auto& BranchPoints = BranchFacade.GetPoints(BranchIndex);
		check(BranchPoints.Num() > 0);
		const int32 BranchRootPoint = BranchPoints[0];

		TArray<int32> BudDevelopment = PointFacade.GetBudDevelopment(BranchRootPoint);
		check(BudDevelopment.Num() > 0);
	
		return BudDevelopment[0];
	}

	TArray<float> FTreeFacade::GetVisualizationValues(const FManagedArrayCollection& Collection, ESkeletonVisualizationModes VisualizationMode)
	{
		const FBranchFacade BranchFacade(Collection);
		const FPointFacade PointFacade(Collection);
		const FMetaInfoFacade DetailsFacade(Collection);

		TArray<float> VisualizationValues;
		VisualizationValues.SetNum(PointFacade.GetElementCount());

		switch (VisualizationMode)
		{
		case ESkeletonVisualizationModes::None:
			{
				VisualizationValues.Empty();
				break;
			}
		case ESkeletonVisualizationModes::GravitationalStress:
			{
				const TArray<float>& AbscissionSenescenseArray = DetailsFacade.GetAbscissionSenescense();
				const float WeightAbscissionThreshold = 1 - AbscissionSenescenseArray[0];

				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					const FVector3f FirstBudDirection = PointFacade.GetBudDirection(BranchPoints[0])[0];
					const FVector3f SecondBudDirection = PointFacade.GetBudDirection(BranchPoints[1])[0];
					const float BirthParentChildDot = PointFacade.GetBudLateralMeristem(BranchPoints[1])[4];

					const float GravityParentChildDot = FVector3f::DotProduct(SecondBudDirection, FirstBudDirection);
					const float GravitationalPressure = FMath::GetMappedRangeValueUnclamped(
						FVector2f{0.0f, WeightAbscissionThreshold},
						FVector2f{0.0f, 1.0f},
						BirthParentChildDot - GravityParentChildDot
					);
					for (const int32 BranchPointIndex : BranchPoints)
					{
						VisualizationValues[BranchPointIndex] = GravitationalPressure;
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::CellDensity:
			{
				const TArray<float>& LateralElongationArray = DetailsFacade.GetLateralElongation();

				const float CellDensity = (1 - LateralElongationArray[1]) * (LateralElongationArray[0] * 100.0f);

				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					for (const int32 BranchPointIndex : BranchPoints)
					{
						const float CurrentLateralMeristem = PointFacade.GetBudLateralMeristem(BranchPointIndex)[0];
						VisualizationValues[BranchPointIndex] = FMath::GetMappedRangeValueClamped(
							FVector2f{0.0f, CellDensity},
							FVector2f{0.0f, 1.0f},
							CurrentLateralMeristem
						);
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::CellWeight:
			{
				const TArray<float>& LateralElongationArray = DetailsFacade.GetLateralElongation();

				const float CellWeight = LateralElongationArray[2];

				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					for (const int32 BranchPointIndex : BranchPoints)
					{
						const float CurrentLateralWeight = PointFacade.GetBudLateralMeristem(BranchPointIndex)[3] * CellWeight;
						VisualizationValues[BranchPointIndex] = FMath::Clamp(CurrentLateralWeight, 0.0f, 1.0f);
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::LightSenescence:
			{
				const TArray<float>& AbscissionSenescenseArray = DetailsFacade.GetAbscissionSenescense();
				const float LightAbscissionMin = AbscissionSenescenseArray[6];
				const float LightAbscissionMax = AbscissionSenescenseArray[7];
				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					const int32 BranchNumber = BranchFacade.GetBranchNumber(BranchIndex);
					FRandomStream RandomStream(BranchNumber);

					const int32 LightSenescence = PointFacade.GetBudDevelopment(BranchPoints[1])[4];
					const float LightAbscissionThreshold = FMath::RoundToInt32(RandomStream.FRandRange(LightAbscissionMin, LightAbscissionMax));
					const float LightSenescenceValue = FMath::GetMappedRangeValueUnclamped(
						FVector2f{0.0f, LightAbscissionThreshold},
						FVector2f{0.0f, 1.0f},
						LightSenescence
					);
					for (const int32 BranchPointIndex : BranchPoints)
					{
						VisualizationValues[BranchPointIndex] = LightSenescenceValue;
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::BranchLight:
			{
				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					const float LightDetected = PointFacade.GetBudLightDetected(BranchPoints[1])[2];
					for (const int32 BranchPointIndex : BranchPoints)
					{
						VisualizationValues[BranchPointIndex] = LightDetected;
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::LightAbscissionRetention:
			{
				const TArray<float>& AbscissionSenescenseArray = DetailsFacade.GetAbscissionSenescense();
				const TArray<float>& LateralElongationArray = DetailsFacade.GetLateralElongation();

				const float LightRetention = AbscissionSenescenseArray[8];
				const float LateralElongation = LateralElongationArray[0];
				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					for (const int32 BranchPointIndex : BranchPoints)
					{
						const float LateralMeristem = PointFacade.GetBudLateralMeristem(BranchPointIndex)[0];
						const float LightRetentionThreshold = (LateralElongation * 100.0f) * (1 - LightRetention);
						const float LightRetentionValue = FMath::GetMappedRangeValueUnclamped(
							FVector2f{0.0f, LightRetentionThreshold},
							FVector2f{0.0f, 1.0f},
							LateralMeristem
						);
						VisualizationValues[BranchPointIndex] = LightRetentionValue;
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::AgeSenescence:
			{
				const TArray<float>& AbscissionSenescenseArray = DetailsFacade.GetAbscissionSenescense();

				const float AgeAbscissionMin = AbscissionSenescenseArray[2];
				const float AgeAbscissionMax = AbscissionSenescenseArray[3];
				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					const int32 BranchNumber = BranchFacade.GetBranchNumber(BranchIndex);
					FRandomStream RandomStream(BranchNumber);

					const int32 AgeSenescence = PointFacade.GetBudDevelopment(BranchPoints[1])[3];
					const float AgeAbscissionThreshold = FMath::RoundToInt32(RandomStream.FRandRange(AgeAbscissionMin, AgeAbscissionMax));
					const float AgeSenescenceValue = FMath::GetMappedRangeValueUnclamped(
						FVector2f{0.0f, AgeAbscissionThreshold},
						FVector2f{0.0f, 1.0f},
						AgeSenescence
					);
					for (const int32 BranchPointIndex : BranchPoints)
					{
						VisualizationValues[BranchPointIndex] = AgeSenescenceValue;
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::AgeAbscissionRetention:
			{
				const TArray<float>& AbscissionSenescenseArray = DetailsFacade.GetAbscissionSenescense();
				const TArray<float>& LateralElongationArray = DetailsFacade.GetLateralElongation();

				const float AgeRetention = AbscissionSenescenseArray[4];
				const float LateralElongation = LateralElongationArray[0];
				for (int BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
				{
					const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
					for (const int32 BranchPointIndex : BranchPoints)
					{
						const float LateralMeristem = PointFacade.GetBudLateralMeristem(BranchPointIndex)[0];
						const float AgeRetentionThreshold = (LateralElongation * 100.0f) * (1 - AgeRetention);
						const float AgeRetentionValue = FMath::GetMappedRangeValueUnclamped(
							FVector2f{0.0f, AgeRetentionThreshold},
							FVector2f{0.0f, 1.0f},
							LateralMeristem
						);
						VisualizationValues[BranchPointIndex] = AgeRetentionValue;
					}
				}
				break;
			}
		case ESkeletonVisualizationModes::Apical:
			{
				for (int32 Index = 0; Index < PointFacade.GetElementCount(); ++Index)
				{
					VisualizationValues[Index] = PointFacade.GetBudHormoneLevels(Index)[0];
				}
				break;
			}
		case ESkeletonVisualizationModes::Auxin:
			{
				for (int32 Index = 0; Index < PointFacade.GetElementCount(); ++Index)
				{
					VisualizationValues[Index] = PointFacade.GetBudHormoneLevels(Index)[1];
				}
				break;
			}
		case ESkeletonVisualizationModes::Radical:
			{
				for (int32 Index = 0; Index < PointFacade.GetElementCount(); ++Index)
				{
					VisualizationValues[Index] = PointFacade.GetBudHormoneLevels(Index)[3];
				}
				break;
			}
		case ESkeletonVisualizationModes::Ethylene:
			{
				for (int32 Index = 0; Index < PointFacade.GetElementCount(); ++Index)
				{
					VisualizationValues[Index] = PointFacade.GetBudHormoneLevels(Index)[4];
				}
				break;
			}
		case ESkeletonVisualizationModes::AuxinRetention:
			{
				const TArray<float>& LeafGrowthArray = DetailsFacade.GetLeafGrowth();
				const float AuxinRetention = LeafGrowthArray[5];

				for (int32 Index = 0; Index < PointFacade.GetElementCount(); ++Index)
				{
					const float EthyleneLevel = FMath::Clamp(PointFacade.GetBudHormoneLevels(Index)[4], 0.0f, 1.0f);
					const float ApicalAuxin = 1.0f - FMath::Lerp(EthyleneLevel, 0, PointFacade.GetBudHormoneLevels(Index)[0]);
					VisualizationValues[Index] = FMath::Lerp(0, ApicalAuxin, AuxinRetention);
				}
				break;
			}
		case ESkeletonVisualizationModes::Cytokinin:
			{
				for (int32 Index = 0; Index < PointFacade.GetElementCount(); ++Index)
				{
					VisualizationValues[Index] = PointFacade.GetBudHormoneLevels(Index)[5];
				}
				break;
			}
		case ESkeletonVisualizationModes::BranchGeneration:
			{
				const PV::FBranchPointsAttributeConstView       BranchPointsAttribute       = PV::FBranchPointsAttribute::FindAttribute(Collection);
				const PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::FindAttribute(Collection);
				const PV::FBranchNumberAttributeConstView       BranchNumberAttribute       = PV::FBranchNumberAttribute::FindAttribute(Collection);
				const PV::FBranchParentsAttributeConstView      BranchParentsAttribute      = PV::FBranchParentsAttribute::FindAttribute(Collection);
				if (PV::AttributesHelper::ValidateAttributeCollection(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute, BranchParentsAttribute))
				{
					const bool bHasFusedPoints = PV::PlantTraversalHelper::HasFusedPoints(BranchPointsAttribute, BranchParentNumberAttribute, BranchNumberAttribute);
					for (int32 BranchIndex = 0; BranchIndex < BranchParentsAttribute.Num(); ++BranchIndex)
					{
						const int32 GenerationNumber = BranchParentsAttribute[BranchIndex].Num();
						const bool bIsTrunk = PV::PlantTraversalHelper::IsTrunk(BranchParentNumberAttribute, BranchIndex);
						const int32 StartIndex = bHasFusedPoints && !bIsTrunk ? 1 : 0;

						const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
						for (int32 BranchPointIndex = StartIndex; BranchPointIndex < BranchPoints.Num(); ++BranchPointIndex)
						{
							VisualizationValues[BranchPoints[BranchPointIndex]] = GenerationNumber;
						}
					}
				}
				break;
			}
		default:
			{
				VisualizationValues.Empty();
			}
		}
		
		return VisualizationValues;
	}

	void FTreeFacade::GatherChildBranches(const FBranchFacade& InBranchFacade, const int InParentIndex, TArray<int32>& OutBranchesToRemove)
	{
		const TArray<int32>& BranchChildren = InBranchFacade.GetChildren(InParentIndex);
		const TManagedArray<int32>& BranchNumbers = InBranchFacade.GetBranchNumbers();
		
		for (const int32& BranchNumber : BranchChildren)
		{
			const int32 BranchIndex = BranchNumbers.Find(BranchNumber);
			
			if (BranchIndex != INDEX_NONE && !OutBranchesToRemove.Contains(BranchIndex))
			{
				OutBranchesToRemove.Add(BranchIndex);
			}

			GatherChildBranches(InBranchFacade, BranchIndex, OutBranchesToRemove);
		}
	}
}
