// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaPlantRemoveBranches.h"
#include "Facades/MegaPlantBranchFacade.h"
#include "Facades/MegaPlantBudVectorsFacade.h"
#include "Facades/MegaPlantFoliageFacade.h"
#include "Facades/MegaPlantPointFacade.h"
#include "Facades/MegaPlantTreeFacade.h"

namespace MegaPlants::Facades
{
	static constexpr int BranchBudLightDetectedIndex = 2;
	static constexpr int BudDevelopementGenerationIndex = 0;
	static constexpr int BudDevelopementAgeIndex = 2;
	
	void GatherBranchRemovalData(const FBranchFacade& InBranchFacade, const FPointFacade& InPointFacade,const ERemoveBranchesBasis InBasis, TArray<float>& OutRemovalData)
	{
		const int32 NumBranches = InBranchFacade.GetElementCount();
		const int32 RootBranchIndex = InBranchFacade.GetTrunkIndex();

		check(RootBranchIndex !=  INDEX_NONE);
		
		if (RootBranchIndex ==  INDEX_NONE)
			return;
		
		const TArray<int32>& RootBranchPoints = InBranchFacade.GetPoints(RootBranchIndex);

		check(RootBranchPoints.Num() > 0);
		
		if (RootBranchPoints.Num() == 0)
			return;

		OutRemovalData.AddUninitialized(NumBranches);

		const TArray<int>& RootBudDevelopment = InPointFacade.GetBudDevelopment(RootBranchPoints[0]);

		float MaxValue = std::numeric_limits<float>::lowest();
		
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			const TArray<int32>& BranchPoints = InBranchFacade.GetPoints(BranchIndex);

			if (InBasis == ERemoveBranchesBasis::Length)
			{
				const float BranchRootPointLFR = InPointFacade.GetLengthFromRoot(BranchPoints[0]);
				const float BranchLastPointLFR = InPointFacade.GetLengthFromRoot(BranchPoints[BranchPoints.Num() - 1]);

				OutRemovalData[BranchIndex] = BranchLastPointLFR - BranchRootPointLFR;
			}
			else if (InBasis == ERemoveBranchesBasis::Radius)
			{
				OutRemovalData[BranchIndex] = InPointFacade.GetPointScale(BranchPoints[0]);
			}
			else if (InBasis == ERemoveBranchesBasis::Light)
			{
				const TArray<float>& PointBudLightDetected = InPointFacade.GetBudLightDetected(BranchPoints[BranchPoints.Num() - 2]);

				// TODO: Some entries dont have complete data. Need to update the JSON to fix it. For now, setting -1 value to keep track of inaccurate data. 
				OutRemovalData[BranchIndex] = PointBudLightDetected.Num() > BranchBudLightDetectedIndex ? PointBudLightDetected[BranchBudLightDetectedIndex] : -1.0f;
			}
			else if (InBasis == ERemoveBranchesBasis::Age ||  InBasis == ERemoveBranchesBasis::Generation)
			{
				const TArray<int>& PointBudDevelopment = InPointFacade.GetBudDevelopment(BranchPoints[BranchPoints.Num() - 1]);
				
				if (InBasis == ERemoveBranchesBasis::Age)
				{
					OutRemovalData[BranchIndex] = (float)PointBudDevelopment[BudDevelopementAgeIndex]/RootBudDevelopment[BudDevelopementAgeIndex];
				}
				else if (InBasis == ERemoveBranchesBasis::Generation)
				{
					OutRemovalData[BranchIndex] = (float)(RootBudDevelopment[BudDevelopementGenerationIndex])/PointBudDevelopment[BudDevelopementGenerationIndex];
				}
			}

			MaxValue = FMath::Max(OutRemovalData[BranchIndex], MaxValue);
		}

		if (MaxValue > 1)
		{
			for (int i = 0; i < OutRemovalData.Num(); i++)
			{
				OutRemovalData[i] = OutRemovalData[i] / MaxValue;
			}
		}
	}

	void FindBrancehesToRemove(const FBranchFacade& InBranchFacade, const TArray<float>& RemovalData, const float& InThreshold, TArray<int>& OutBranchesToRemove)
	{
		const int32 NumBranches = InBranchFacade.GetElementCount();
		
		for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
		{
			float Val = RemovalData[BranchIndex];
			
			if (Val != -1.0 && Val < InThreshold)
			{
				if (!OutBranchesToRemove.Contains(BranchIndex))
				{
					OutBranchesToRemove.Add(BranchIndex);
				}
				
				UE_LOG(LogTemp, Log, TEXT("MegaPlantRemoveBranches :: RemoveBranches : Removing branch index : %i"), BranchIndex);
			}
		}
	}
}

void FMegaPlantRemoveBranches::ApplyRemoveBranches(const ERemoveBranchesBasis InBasis, const float InThreshold, FManagedArrayCollection& OutCollection)
{
	MegaPlants::Facades::FBranchFacade BranchFacade = MegaPlants::Facades::FBranchFacade(OutCollection);
	MegaPlants::Facades::FPointFacade PointFacade = MegaPlants::Facades::FPointFacade(OutCollection);
	MegaPlants::Facades::FFoliageFacade FoliageFacade = MegaPlants::Facades::FFoliageFacade(OutCollection);
		
	if(!PointFacade.IsValid() || !BranchFacade.IsValid())
	{
		return;
	}
	
	TArray<float> OutRemovalData;
	GatherBranchRemovalData(BranchFacade, PointFacade, InBasis,OutRemovalData);

	TArray<int> OutBranchesToRemove;
	FindBrancehesToRemove(BranchFacade, OutRemovalData, InThreshold, OutBranchesToRemove);

	MegaPlants::Facades::FTreeFacade::RemoveBranches(BranchFacade, OutBranchesToRemove, OutCollection);
}
