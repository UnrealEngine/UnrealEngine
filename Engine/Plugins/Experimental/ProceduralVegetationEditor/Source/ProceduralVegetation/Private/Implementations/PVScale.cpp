// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVScale.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVBudVectorsFacade.h"
#include "Facades/PVFoliageFacade.h"
#include "Facades/PVPointFacade.h"

void FPVScale::ApplyScale(const float InManualScale, FManagedArrayCollection& OutCollection)
{
	PV::Facades::FBranchFacade BranchFacade = PV::Facades::FBranchFacade(OutCollection);
	PV::Facades::FPointFacade PointFacade = PV::Facades::FPointFacade(OutCollection);
		
	if(!PointFacade.IsValid() || !BranchFacade.IsValid())
	{
		return;
	}

	const int32 RootBranchIndex = BranchFacade.GetTrunkIndex();
	const int32 NumBranches = BranchFacade.GetElementCount();

	check(RootBranchIndex !=  INDEX_NONE);
	
	if (RootBranchIndex ==  INDEX_NONE)
		return;
	
	const TArray<int32>& RootBranchPoints = BranchFacade.GetPoints(RootBranchIndex);

	check(RootBranchPoints.Num() > 0);
	
	if (RootBranchPoints.Num() == 0)
		return;
	
	const int32 RootPointIndex = RootBranchPoints[0];
	const FVector3f& PivotPos = PointFacade.GetPosition(RootPointIndex);
	const float RootPointLFR = PointFacade.GetLengthFromRoot(RootPointIndex);
	
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);

		for (const int32& PointIndex : BranchPoints)
		{
			FVector3f PointPos = PointFacade.GetPosition(PointIndex);
			float LFS = PointFacade.GetLengthFromSeed(PointIndex);

			PointPos -= PivotPos;
			PointPos *= InManualScale;
			PointPos += PivotPos;

			LFS *= InManualScale;

			float LFR = LFS + RootPointLFR;

			PointFacade.ModifyPositions()[PointIndex] = PointPos;
			PointFacade.ModifyLengthFromSeeds()[PointIndex] = LFS;
			PointFacade.ModifyLengthFromRoots()[PointIndex] = LFR;
			PointFacade.ModifyPointScales()[PointIndex] *= InManualScale;
		}
	}

	PV::Facades::FFoliageFacade FoliageFacade(OutCollection);
	int32 NumInstances = FoliageFacade.NumFoliageEntries();

	for(int32 Id = 0; Id < NumInstances; Id++)
	{
		PV::Facades::FFoliageEntryData Data = FoliageFacade.GetFoliageEntry(Id);

		Data.PivotPoint -= PivotPos;
		Data.PivotPoint *= InManualScale;
		Data.PivotPoint += PivotPos;
		
		Data.Scale *= InManualScale;
		Data.LengthFromRoot = Data.LengthFromRoot * InManualScale;

		FoliageFacade.SetFoliageEntry(Id, Data);
	}
}
