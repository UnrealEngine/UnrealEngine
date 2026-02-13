// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrafter.h"

#include "ProceduralVegetationModule.h"
#include "Utils/PVFloatRamp.h"
#include "Algo/RandomShuffle.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVBudVectorsFacade.h"
#include "Facades/PVFoliageFacade.h"
#include "Facades/PVPointFacade.h"
#include "Helpers/PVFoliageJSONHelper.h"


FTransform FPVGrafter::GetPointTransform(const FVector3f AttachmentPoint, const FVector3f UpVector, const FVector3f NormalVector, const float Scale)
{
	const FVector UpVectorN = FVector(UpVector).GetSafeNormal();
	if (UpVectorN.IsNearlyZero())
	{
		return FTransform(FQuat::Identity, FVector(AttachmentPoint), FVector::OneVector);
	}

	const FVector NormalVectorN = FVector(NormalVector).GetSafeNormal();

	FVector OrthogonalizedNormalVectorN =
		(NormalVectorN - FVector::DotProduct(NormalVectorN, UpVectorN) * UpVectorN).GetSafeNormal();
	if (OrthogonalizedNormalVectorN.IsNearlyZero())
	{
		FVector TempVector;
		UpVectorN.FindBestAxisVectors(TempVector, OrthogonalizedNormalVectorN);
	}

	const FQuat RotationQuat = FQuat(FRotationMatrix::MakeFromYZ(OrthogonalizedNormalVectorN, UpVectorN));
	return FTransform(RotationQuat, FVector(AttachmentPoint), FVector::OneVector);
}

void FPVGrafter::SetGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
                          const FManagedArrayCollection& SourceGraftCollection, const FPVGraftAttributes& InAttributes,
                          const TMap<int32, int32>& FoliageNamesOldIDsToNewIDs)
{
	// Transform and set points
	PV::Facades::FPointFacade PointFacadeOut(OutCollection);
	const PV::Facades::FPointFacade PointFacadeSourceGraft(SourceGraftCollection);

	const TManagedArray<FVector3f>& PointPositions = PointFacadeSourceGraft.GetPositions();
	const FTransform Transform = GetPointTransform(InAttributes.AttachmentPoint, InAttributes.UpVector, InAttributes.NormalVector,
		InAttributes.Scale);
	TArray<FVector3f> TransformedPoints;
	const int32 NumOfPoints = PointPositions.Num();
	TransformedPoints.SetNum(NumOfPoints);
	for (int32 i = 0; i < NumOfPoints; ++i)
	{
		TransformedPoints[i] = FVector3f(Transform.TransformPosition(FVector(PointPositions[i])));
	}

	const int32 PointFacadeOutStartIndex = PointFacadeOut.GetPositions().Num();
	PointFacadeOut.SetPositionsFromIndex(TransformedPoints, PointFacadeOutStartIndex);

	const TManagedArray<float>& LFRs = PointFacadeSourceGraft.GetLengthFromRootsArray();
	TArray<float> TransformedLFRs;
	TransformedLFRs.SetNum(NumOfPoints);
	for (int32 i = 0; i < NumOfPoints; ++i)
	{
		TransformedLFRs[i] = LFRs[i] + (InAttributes.LengthFromRoot * InAttributes.Scale);
	}

	PointFacadeOut.SetLFRsFromIndex(TransformedLFRs, PointFacadeOutStartIndex);

	const TManagedArray<float>& LengthFromSeeds = PointFacadeSourceGraft.GetLengthFromSeedsArray();
	TArray<float> TransformedLengthFromSeeds;
	TransformedLengthFromSeeds.SetNum(LengthFromSeeds.Num());
	for (int32 i = 0; i < LengthFromSeeds.Num(); ++i)
	{
		TransformedLengthFromSeeds[i] = LengthFromSeeds[i] + (InAttributes.LengthFromRoot * InAttributes.Scale);
	}

	PointFacadeOut.SetLengthFromSeedsArrayFromIndex(TransformedLengthFromSeeds, PointFacadeOutStartIndex);

	const TManagedArray<TArray<float>>& BudLightDetectedArrays = PointFacadeSourceGraft.GetBudLightDetectedArrays();
	PointFacadeOut.SetBudLightDetectedArraysFromIndex(BudLightDetectedArrays.GetConstArray(), PointFacadeOutStartIndex);

	const int32 NumOfPointsInSourceGraft = PointFacadeSourceGraft.GetElementCount();
	for (int32 i = 0; i < NumOfPointsInSourceGraft; ++i)
	{
		const TArray<int>& BudDevelopmentValuesInGraftPoint = PointFacadeSourceGraft.GetBudDevelopment(i);
		const TArray<int>& BudDevelopmentValuesInAttachmentPoint = PointFacadeOut.GetBudDevelopment(InAttributes.PointIndex);
		const int32 NumOfValuesInSource = BudDevelopmentValuesInGraftPoint.Num();
		TArray<int> TransformedValues;
		TransformedValues.SetNum(NumOfValuesInSource);
		check(NumOfValuesInSource == 6);

		// 0_Generation
		TransformedValues[0] = BudDevelopmentValuesInGraftPoint[0] + BudDevelopmentValuesInAttachmentPoint[0];

		// 1_BudAge
		TransformedValues[1] = BudDevelopmentValuesInGraftPoint[1] + BudDevelopmentValuesInAttachmentPoint[1];
		
		// 2_BranchAge
		TransformedValues[2] = BudDevelopmentValuesInGraftPoint[2] + BudDevelopmentValuesInAttachmentPoint[2];
		
		// 3_AgeSenescense
		TransformedValues[3] = 0;
		
		// 4_LightSenescense
		TransformedValues[4] = 0;
		
		// 5_RelativeBudAge
		// TODO: recompute 0-1 for whole tree
		TransformedValues[5] = BudDevelopmentValuesInGraftPoint[5];
		
		PointFacadeOut.SetBudDevelopment(i + PointFacadeOutStartIndex, TransformedValues);
	}
	
	for (int32 i = 0; i < NumOfPointsInSourceGraft; ++i)
	{
		const TArray<float>& BudHormoneLevelsInGraftPoint = PointFacadeSourceGraft.GetBudHormoneLevels(i);
		// keeping them the same as original graft for now
		// TODO: recompute and update
		PointFacadeOut.SetBudHormoneLevels(i + PointFacadeOutStartIndex, BudHormoneLevelsInGraftPoint);
	}
	
	for (int32 i = 0; i < NumOfPointsInSourceGraft; ++i)
	{
		const TArray<FVector3f>& BudDirectionsInGraftPoint = PointFacadeSourceGraft.GetBudDirection(i);
		const int32 NumOfValues = BudDirectionsInGraftPoint.Num();
		TArray<FVector3f> TransformedValues;
		TransformedValues.SetNum(NumOfValues);
		
		for (int32 j = 0; j < NumOfValues; ++j)
		{
			TransformedValues[j] = FVector3f(Transform.TransformVectorNoScale(FVector(BudDirectionsInGraftPoint[j])));
		}
		PointFacadeOut.SetBudDirections(i + PointFacadeOutStartIndex, TransformedValues);
	}

	// Transform and set branches
	PV::Facades::FBranchFacade BranchFacadeOut(OutCollection);
	const PV::Facades::FBranchFacade BranchFacadeSourceGraft(SourceGraftCollection);

	const int32 NumOfBranchesInSource = BranchFacadeSourceGraft.GetElementCount();
	const int32 NumOfBranchesInTarget = BranchFacadeOut.GetElementCount();
	BranchFacadeOut.AddElements(NumOfBranchesInSource);
	for (int32 i = 0; i < NumOfBranchesInSource; ++i)
	{
		const TArray<int32>& SourceBranchPoints = BranchFacadeSourceGraft.GetPoints(i);
		const int32 NumOfPointsInSource = SourceBranchPoints.Num();
		TArray<int32> TransformedBranchPoints;
		TransformedBranchPoints.SetNum(NumOfPointsInSource);

		for (int32 j = 0; j < NumOfPointsInSource; ++j)
		{
			TransformedBranchPoints[j] = SourceBranchPoints[j] + PointFacadeOutStartIndex;
		}

		BranchFacadeOut.SetPoints(NumOfBranchesInTarget + i, TransformedBranchPoints);
	}

	check(NumOfBranchesInTarget > 0);
	const int32 BranchFacadeOutStartIndex = NumOfBranchesInTarget;
	const int32 MaxBranchNumberInTarget = *Algo::MaxElement(BranchFacadeOut.GetBranchNumbers());
	const TManagedArray<int32>& BranchNumbers = BranchFacadeSourceGraft.GetBranchNumbers();
	TArray<int32> TransformedBranchNumbers;
	TransformedBranchNumbers.SetNum(NumOfBranchesInSource);
	TMap<int32, int32> SourceOldBranchNumbersToNewBranchNumbers;
	SourceOldBranchNumbersToNewBranchNumbers.Reserve(NumOfBranchesInSource);
	for (int32 i = 0; i < NumOfBranchesInSource; ++i)
	{
		TransformedBranchNumbers[i] = BranchNumbers[i] + MaxBranchNumberInTarget;
		SourceOldBranchNumbersToNewBranchNumbers.Add(BranchNumbers[i], TransformedBranchNumbers[i]);
	}

	BranchFacadeOut.SetBranchNumbersFromIndex(TransformedBranchNumbers, BranchFacadeOutStartIndex);

	const TManagedArray<int32>& ParentBranchNumbers = BranchFacadeSourceGraft.GetParentBranchNumbers();
	TArray<int32> TransformedParentBranchNumbers;
	TransformedParentBranchNumbers.SetNum(ParentBranchNumbers.Num());
	const int32 BranchNumberBeingAttachedToInTarget = BranchFacadeOut.GetBranchNumber(InAttributes.BranchIndex);
	for (int32 i = 0; i < ParentBranchNumbers.Num(); ++i)
	{
		TransformedParentBranchNumbers[i] = ParentBranchNumbers[i] == 0
			? BranchNumberBeingAttachedToInTarget
			: SourceOldBranchNumbersToNewBranchNumbers[BranchNumbers[i]];
	}

	BranchFacadeOut.SetParentBranchNumbersFromIndex(TransformedParentBranchNumbers, BranchFacadeOutStartIndex);

	const TManagedArray<int32>& BranchHierarchyNumbers = BranchFacadeSourceGraft.GetBranchHierarchyNumbers();
	TArray<int32> TransformedBranchHierarchyNumbers;
	TransformedBranchHierarchyNumbers.SetNum(BranchHierarchyNumbers.Num());
	const int32 BranchHierarchyNumberOfTarget = BranchFacadeOut.GetBranchHierarchyNumber(InAttributes.BranchIndex);
	for (int32 i = 0; i < BranchHierarchyNumbers.Num(); ++i)
	{
		TransformedBranchHierarchyNumbers[i] = BranchHierarchyNumbers[i] + BranchHierarchyNumberOfTarget;
	}

	BranchFacadeOut.SetBranchHierarchyNumbersFromIndex(TransformedBranchHierarchyNumbers, BranchFacadeOutStartIndex);

	// TODO: Add code for updating branchSourceBudNumber after adding code for updating budNumbers in points

	for (int32 i = 0; i < NumOfBranchesInSource; ++i)
	{
		const TArray<int32>& SourceBranchChildren = BranchFacadeSourceGraft.GetChildren(i);
		const int32 NumOfChildrenInSource = SourceBranchChildren.Num();
		TArray<int32> TransformedChildren;
		TransformedChildren.SetNum(NumOfChildrenInSource);

		for (int32 j = 0; j < NumOfChildrenInSource; ++j)
		{
			if (SourceOldBranchNumbersToNewBranchNumbers.Contains(SourceBranchChildren[j]))
			{
				TransformedChildren[j] = SourceOldBranchNumbersToNewBranchNumbers[SourceBranchChildren[j]];
			}
		}

		BranchFacadeOut.SetChildren(NumOfBranchesInTarget + i, TransformedChildren);
	}

	for (int32 i = 0; i < NumOfBranchesInSource; ++i)
	{
		const TArray<int32>& SourceBranchParents = BranchFacadeSourceGraft.GetParents(i);
		const int32 NumOfParentsInSource = SourceBranchParents.Num();
		TArray<int32> TransformedParents;
		TransformedParents.SetNum(NumOfParentsInSource);

		for (int32 j = 0; j < NumOfParentsInSource; ++j)
		{
			if (SourceOldBranchNumbersToNewBranchNumbers.Contains(SourceBranchParents[j]))
			{
				TransformedParents[j] = SourceOldBranchNumbersToNewBranchNumbers[SourceBranchParents[j]];
			}
		}

		BranchFacadeOut.SetParents(NumOfBranchesInTarget + i, TransformedParents);
	}

	const int32 PlantNumberOfTargetBranch = BranchFacadeOut.GetBranchPlantNumber(InAttributes.BranchIndex);
	for (int32 i = 0; i < NumOfBranchesInSource; ++i)
	{
		BranchFacadeOut.SetBranchPlantNumber(NumOfBranchesInTarget + i, PlantNumberOfTargetBranch);
	}

	if (!SourceGraftCollection.HasGroup(PV::GroupNames::FoliageNamesGroup))
	{
		return;
	}

	PV::Facades::FFoliageFacade FoliageFacadeOut(OutCollection);

	const int32 NumOfFoliageEntriesInTarget = FoliageFacadeOut.GetElementCount();

	for (int32 i = 0; i < NumOfBranchesInSource; ++i)
	{
		const TArray<int32>& SourceBranchFoliageIDs = BranchFacadeSourceGraft.GetBranchFoliageIDs(i);
		const int32 NumOfFoliageIDsInSource = SourceBranchFoliageIDs.Num();
		TArray<int32> TransformedFoliageIDs;
		TransformedFoliageIDs.SetNum(NumOfFoliageIDsInSource);

		for (int32 j = 0; j < NumOfFoliageIDsInSource; ++j)
		{
			TransformedFoliageIDs[j] = SourceBranchFoliageIDs[j] + NumOfFoliageEntriesInTarget;
		}

		BranchFacadeOut.SetBranchFoliageIDs(NumOfBranchesInTarget + i, TransformedFoliageIDs);
	}

	// Transform and set foliage
	const PV::Facades::FFoliageFacade FoliageFacadeSourceGraft(SourceGraftCollection);
	const TManagedArray<int32>& FoliageNameIDs = FoliageFacadeSourceGraft.GetFoliageNameIDs();
	TArray<int32> TransformedFoliageNameIDs;
	TransformedFoliageNameIDs.SetNum(FoliageNameIDs.Num());

	for (int32 j = 0; j < FoliageNameIDs.Num(); ++j)
	{
		TransformedFoliageNameIDs[j] = FoliageNamesOldIDsToNewIDs[FoliageNameIDs[j]];
	}

	FoliageFacadeOut.SetFoliageNameIDsFromIndex(TransformedFoliageNameIDs, NumOfFoliageEntriesInTarget);

	const TManagedArray<int32>& FoliageBranchIDs = FoliageFacadeSourceGraft.GetFoliageBranchIDs();
	TArray<int32> TransformedFoliageBranchIDs;
	TransformedFoliageBranchIDs.SetNum(FoliageBranchIDs.Num());

	for (int32 j = 0; j < FoliageBranchIDs.Num(); ++j)
	{
		TransformedFoliageBranchIDs[j] = FoliageBranchIDs[j] + NumOfBranchesInTarget;
	}

	FoliageFacadeOut.SetFoliageBranchIDsFromIndex(TransformedFoliageBranchIDs, NumOfFoliageEntriesInTarget);

	const TManagedArray<FVector3f>& FoliagePivotPositions = FoliageFacadeSourceGraft.GetPivotPositions();
	TArray<FVector3f> TransformedFoliagePivotPositions;
	TransformedFoliagePivotPositions.SetNum(FoliagePivotPositions.Num());

	for (int32 j = 0; j < FoliagePivotPositions.Num(); ++j)
	{
		TransformedFoliagePivotPositions[j] = FVector3f(Transform.TransformPosition(FVector(FoliagePivotPositions[j])));
	}

	FoliageFacadeOut.SetPivotPositionsFromIndex(TransformedFoliagePivotPositions, NumOfFoliageEntriesInTarget);

	const TManagedArray<FVector3f>& FoliageUpVectors = FoliageFacadeSourceGraft.GetUpVectors();
	TArray<FVector3f> TransformedFoliageUpVectors;
	TransformedFoliageUpVectors.SetNum(FoliageUpVectors.Num());

	for (int32 j = 0; j < FoliageUpVectors.Num(); ++j)
	{
		TransformedFoliageUpVectors[j] = FVector3f(Transform.TransformVectorNoScale(FVector(FoliageUpVectors[j])));
	}

	FoliageFacadeOut.SetUpVectorsFromIndex(TransformedFoliageUpVectors, NumOfFoliageEntriesInTarget);

	const TManagedArray<FVector3f>& FoliageNormalVectors = FoliageFacadeSourceGraft.GetNormalVectors();
	TArray<FVector3f> TransformedFoliageNormalVectors;
	TransformedFoliageNormalVectors.SetNum(FoliageNormalVectors.Num());

	for (int32 j = 0; j < FoliageNormalVectors.Num(); ++j)
	{
		TransformedFoliageNormalVectors[j] = FVector3f(Transform.TransformVectorNoScale(FVector(FoliageNormalVectors[j])));
	}

	FoliageFacadeOut.SetNormalVectorsFromIndex(TransformedFoliageNormalVectors, NumOfFoliageEntriesInTarget);

	const TManagedArray<float>& FoliageScales = FoliageFacadeSourceGraft.GetScales();
	TArray<float> TransformedFoliageScales;
	TransformedFoliageScales.SetNum(FoliageScales.Num());

	for (int32 j = 0; j < FoliageScales.Num(); ++j)
	{
		TransformedFoliageScales[j] = FoliageScales[j] * InAttributes.Scale;
	}

	FoliageFacadeOut.SetScalesFromIndex(TransformedFoliageScales, NumOfFoliageEntriesInTarget);

	const TManagedArray<float>& FoliageLFRs = FoliageFacadeSourceGraft.GetLFRs();
	TArray<float> TransformedFoliageLFRs;
	TransformedFoliageLFRs.SetNum(FoliageLFRs.Num());

	for (int32 j = 0; j < FoliageLFRs.Num(); ++j)
	{
		TransformedFoliageLFRs[j] = FoliageLFRs[j] + InAttributes.LengthFromRoot;
	}

	FoliageFacadeOut.SetLFRsFromIndex(TransformedFoliageLFRs, NumOfFoliageEntriesInTarget);
}

TMap<int32, int32> FPVGrafter::SetFoliageNames(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceGraftCollection)
{
	PV::Facades::FFoliageFacade FoliageFacadeOut(OutCollection);
	const PV::Facades::FFoliageFacade FoliageFacadeSourceGraft(SourceGraftCollection);
	const TArray<FString> FoliageNames = FoliageFacadeSourceGraft.GetFoliageNames();
	const int32 NumOfFoliageNamesInTarget = FoliageFacadeOut.NumFoliageNames();
	FoliageFacadeOut.SetFoliageNamesFromIndex(FoliageNames, NumOfFoliageNamesInTarget);

	TMap<int32, int32> FoliageNamesOldIDsToNewIDs;
	FoliageNamesOldIDsToNewIDs.Reserve(FoliageNames.Num());
	for (int32 i = 0; i < FoliageNames.Num(); ++i)
	{
		FoliageNamesOldIDsToNewIDs.Add(i, i + NumOfFoliageNamesInTarget);
	}

	return FoliageNamesOldIDsToNewIDs;
}

void FPVGrafter::DistributeGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
                                 const FManagedArrayCollection& SourceGraftCollection, const FDistributionSettings& DistributionSettings,
                                 const FScaleSettings& ScaleSettings, const FVectorSettings& VectorSettings, const FMiscSettings& MiscSettings)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVGrafter::DistributeGraft);

	FRandomStream RandomStream;
	RandomStream.Initialize(MiscSettings.RandomSeed);

	PV::Facades::FBranchFacade BranchFacadeSourceSkeleton(SourceSkeletonCollection);
	PV::Facades::FPointFacade PointFacadeSourceSkeleton(SourceSkeletonCollection);

	TManagedArrayAccessor<TArray<FVector3f>> BudDirectionAttribute(OutCollection, PV::AttributeNames::BudDirection,
		PV::GroupNames::PointGroup);
	TManagedArrayAccessor<float> BranchGradientsAttribute(OutCollection, PV::AttributeNames::BranchGradient,
		PV::GroupNames::PointGroup);
	TManagedArrayAccessor<TArray<float>> LeafPhyllotaxyAttribute(OutCollection, PV::AttributeNames::LeafPhyllotaxy,
		PV::GroupNames::DetailsGroup);
	TManagedArrayAccessor<TArray<float>> BudHormoneLevels(OutCollection, PV::AttributeNames::BudHormoneLevels,
		PV::GroupNames::PointGroup);

	float PhyllotaxyFormationLeaf = LeafPhyllotaxyAttribute[0][1];
	float MinBudsLeaf = LeafPhyllotaxyAttribute[0][3];
	float MaxBudsLeaf = LeafPhyllotaxyAttribute[0][4];
	int32 ResetPhyllotaxyLeaf = static_cast<int>(LeafPhyllotaxyAttribute[0][6]);
	float PhyllotaxyOffsetLeaf = LeafPhyllotaxyAttribute[0][7];

	TMap<int32, int32> FoliageNamesOldIDsToNewIDs;
	if (SourceGraftCollection.HasGroup(PV::GroupNames::FoliageNamesGroup))
	{
		FoliageNamesOldIDsToNewIDs = SetFoliageNames(OutCollection, SourceGraftCollection);
	}

	const int32 NumBranches = BranchFacadeSourceSkeleton.GetElementCount();

	// Compute attachment points in terms of normalized distances
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		TArray<float> NormalizedAttachmentPoints;
		TArray<float> NormalizedAttachmentPointsFinal;
		TArray<FVector3f> AttachmentPointsPositions;
		TArray<float> AttachmentPointsLengthsFromRoot;
		TArray<FVector3f> AttachmentPointsUpVectors;
		TArray<FVector3f> AttachmentPointsNormalVectors;
		TArray<float> AttachmentPointsScales;
		TArray<int32> AttachmentPointsPointIndices;
		TArray<int32> BranchPoints = BranchFacadeSourceSkeleton.GetPoints(BranchIndex);

		if (BranchPoints.Num() < 2)
		{
			continue;
		}

		const float FirstPointLengthFromRoot = PointFacadeSourceSkeleton.GetLengthFromRoot(BranchPoints[0]);
		const float LastPointLengthFromRoot = PointFacadeSourceSkeleton.GetLengthFromRoot(BranchPoints.Last());
		const float BranchLength = LastPointLengthFromRoot - FirstPointLengthFromRoot;
		float Increment = DistributionSettings.InstanceSpacing / BranchLength;
		const float AdjustedMaxPerBranch = DistributionSettings.MaxPerBranch == -1
			? BranchPoints.Num()
			: DistributionSettings.MaxPerBranch;
		float LookUp = 0.0f;

		for (int32 i = 0; i < AdjustedMaxPerBranch; ++i)
		{
			if (LookUp > 1.0f)
			{
				break;
			}

			float InstanceSpacingRampValue = DistributionSettings.InstanceSpacingRamp
				? DistributionSettings.InstanceSpacingRamp->GetRichCurveConst()->Eval(1.0f - LookUp)
				: Increment;
			// The increment is nudged slightly before blending with the weighted ramp value, the number is chosen based on observation
			float AdjustedIncrement = Increment + (InstanceSpacingRampValue * (Increment * 10.0f));
			AdjustedIncrement = FMath::Lerp(Increment, AdjustedIncrement, DistributionSettings.InstanceSpacingRampEffect);

			NormalizedAttachmentPoints.Add(1.0f - LookUp);
			LookUp += AdjustedIncrement;
		}

		// Compute Position, Angles, Scale and LengthFromRoot for attachment points

		// Compute based on first point attributes
		const FVector3f InitialApicalDirection(BudDirectionAttribute[BranchPoints[0]][0]);
		FVector3f InitialAxillaryDirection(BudDirectionAttribute[BranchPoints[0]][1]);
		const FVector3f InitialUpVector(BudDirectionAttribute[BranchPoints[0]][5]);

		if (ResetPhyllotaxyLeaf == 1)
		{
			InitialAxillaryDirection = FVector3f::CrossProduct(InitialApicalDirection, InitialUpVector);
		}

		if (PhyllotaxyOffsetLeaf > 0.01f)
		{
			const FQuat4f RotationQuat(InitialApicalDirection.GetSafeNormal(), FMath::DegreesToRadians(PhyllotaxyOffsetLeaf));
			InitialAxillaryDirection = RotationQuat.RotateVector(InitialAxillaryDirection);
		}

		int32 AxillaryRotationIteration = 0;
		for (int32 Idx = 0; Idx < NormalizedAttachmentPoints.Num(); ++Idx)
		{
			for (int32 BranchPointIndex = 0; BranchPointIndex < BranchPoints.Num() - 1; ++BranchPointIndex)
			{
				float AxillaryRotationDegree = FMath::DegreesToRadians(PhyllotaxyFormationLeaf * AxillaryRotationIteration);

				const int32 CurrentPointIndex = BranchPoints[BranchPointIndex];
				const int32 NextPointIndex = BranchPoints[BranchPointIndex + 1];
				const FVector3f CurrentPointPosition = PointFacadeSourceSkeleton.GetPosition(CurrentPointIndex);
				const FVector3f NextPointPosition = PointFacadeSourceSkeleton.GetPosition(NextPointIndex);
				float EthyleneLevelAtCurrentPoint = BudHormoneLevels[CurrentPointIndex][4];
				float EthyleneLevelAtNextPoint = BudHormoneLevels[NextPointIndex][4];
				const float CurrentPointLengthFromRoot = PointFacadeSourceSkeleton.GetLengthFromRoot(CurrentPointIndex);
				const float NextPointLengthFromRoot = PointFacadeSourceSkeleton.GetLengthFromRoot(NextPointIndex);
				const float CurrentPointLfrNormalized = FMath::GetMappedRangeValueClamped(
					FVector2f(FirstPointLengthFromRoot, LastPointLengthFromRoot),
					FVector2f(0.0f, 1.0f), CurrentPointLengthFromRoot);
				const float NextPointLfrNormalized = FMath::GetMappedRangeValueClamped(
					FVector2f(FirstPointLengthFromRoot, LastPointLengthFromRoot),
					FVector2f(0.0f, 1.0f),
					NextPointLengthFromRoot);

				if (NormalizedAttachmentPoints[Idx] >= CurrentPointLfrNormalized && NormalizedAttachmentPoints[Idx] <=
					NextPointLfrNormalized)
				{
					const float DistanceAlpha = (NormalizedAttachmentPoints[Idx] -
						CurrentPointLfrNormalized) / (NextPointLfrNormalized - CurrentPointLfrNormalized);

					const float EthyleneLevel = FMath::Lerp(EthyleneLevelAtCurrentPoint, EthyleneLevelAtNextPoint, DistanceAlpha);

					if ((EthyleneLevel - 0.001f) >= DistributionSettings.EthyleneThreshold)
					{
						continue;
					}

					const FVector3f Position = FMath::Lerp(CurrentPointPosition, NextPointPosition, DistanceAlpha);
					AttachmentPointsPositions.Add(Position);
					
					AttachmentPointsPointIndices.Add(CurrentPointIndex);

					const float AttachmentPointLfr = FMath::GetMappedRangeValueClamped(
						FVector2f(0.0f, 1.0f),
						FVector2f(FirstPointLengthFromRoot, LastPointLengthFromRoot),
						NormalizedAttachmentPoints[Idx]);
					AttachmentPointsLengthsFromRoot.Add(AttachmentPointLfr);

					// Compute Scale
					const float CurrentPointBranchGradient = BranchGradientsAttribute[CurrentPointIndex];
					const float NextPointBranchGradient = BranchGradientsAttribute[NextPointIndex];

					const float BranchGradient = FMath::Clamp(
						FMath::Lerp(CurrentPointBranchGradient, NextPointBranchGradient, DistanceAlpha), 0.0f, 1.0f);
					float BranchGradientRampValue = ScaleSettings.ScaleRamp
						? ScaleSettings.ScaleRamp->GetRichCurveConst()->Eval(1.0f - BranchGradient)
						: 1.0f;

					const float CurrentPointScale = PointFacadeSourceSkeleton.GetPointScale(CurrentPointIndex);
					const float NextPointScale = PointFacadeSourceSkeleton.GetPointScale(NextPointIndex);
					const float BranchScale = FMath::Lerp(CurrentPointScale, NextPointScale, DistanceAlpha);

					const float BranchScaledValue = BranchGradientRampValue * (BranchScale + 0.1f);
					BranchGradientRampValue = FMath::Lerp(BranchGradientRampValue, BranchScaledValue, ScaleSettings.BranchScaleImpact);
					BranchGradientRampValue = FMath::Clamp(BranchGradientRampValue, 0.0f, 1.0f);

					float Scale = FMath::GetMappedRangeValueClamped(
						FVector2f(0.0f, 1.0f),
						FVector2f(ScaleSettings.MinScale, ScaleSettings.MaxScale),
						BranchGradientRampValue
					) * ScaleSettings.BaseScale;

					const float RandomValue = RandomStream.FRandRange(ScaleSettings.RandomScaleMin, ScaleSettings.RandomScaleMax);
					Scale = Scale * RandomValue;

					AttachmentPointsScales.Add(Scale);

					const FVector3f CurrentPointApicalDirectionVector(BudDirectionAttribute[CurrentPointIndex][0]);
					const FVector3f NextPointApicalDirectionVector(BudDirectionAttribute[NextPointIndex][0]);
					const FVector3f BudApicalDirectionVector = FMath::Lerp(CurrentPointApicalDirectionVector,
						NextPointApicalDirectionVector, DistanceAlpha);

					int32 BudsToAdd = 1;

					// Compute Up Vector
					// Last point (order of the array is last to first)
					if (Idx == 0)
					{
						AttachmentPointsUpVectors.Add(BudApicalDirectionVector);
					}
					else // Points other than last
					[[likely]]
					{
						const FQuat4f RotationQuat(InitialApicalDirection.GetSafeNormal(), AxillaryRotationDegree);
						FVector3f NewAxillaryDirection = RotationQuat.RotateVector(InitialAxillaryDirection.GetSafeNormal());
						FQuat4f ApicalCorrection = FQuat4f::FindBetweenNormals(
							InitialApicalDirection.GetSafeNormal(), BudApicalDirectionVector.GetSafeNormal());
						NewAxillaryDirection = ApicalCorrection.RotateVector(NewAxillaryDirection).GetSafeNormal();

						int32 NumBuds = RandomStream.RandRange(MinBudsLeaf, MaxBudsLeaf);
						float RotationPerBud = 360.0f / static_cast<float>(NumBuds);

						for (int32 i = 0; i < NumBuds; ++i)
						{
							float RotationAngle = FMath::DegreesToRadians(RotationPerBud * i);
							const FQuat4f AxillaryRotation(InitialApicalDirection.GetSafeNormal(), RotationAngle);
							FVector3f AxillaryDirectionModified = AxillaryRotation.RotateVector(NewAxillaryDirection.GetSafeNormal());

							if (VectorSettings.OverrideAxilAngle)
							{
								float AxilAngleRampValue = VectorSettings.AxilAngleRamp
									? FMath::Clamp(
										VectorSettings.AxilAngleRamp->GetRichCurveConst()->Eval(1.0f - BranchGradient),
										0.0f,
										1.0f)
									: 1.0f;

								AxilAngleRampValue = AxilAngleRampValue * VectorSettings.AxilAngleRampUpperValue;
								const float AxilAngleBlended = FMath::Lerp(VectorSettings.AxilAngle, AxilAngleRampValue,
									VectorSettings.AxilAngleRampEffect);

								const FVector3f RotationAxis = FVector3f::CrossProduct(
									BudApicalDirectionVector.GetSafeNormal(), AxillaryDirectionModified.GetSafeNormal());

								const FQuat4f Rotation(RotationAxis.GetSafeNormal(), FMath::DegreesToRadians(AxilAngleBlended));
								const FVector3f AxilVector = Rotation.RotateVector(BudApicalDirectionVector.GetSafeNormal());

								AttachmentPointsUpVectors.Add(AxilVector);
							}
							else
							{
								AttachmentPointsUpVectors.Add(AxillaryDirectionModified);
							}

							if (i > 0)
							{
								FVector3f LastPositionAdded = AttachmentPointsPositions.Last();
								float LastScaleAdded = AttachmentPointsScales.Last();
								float LastLengthFromRootAdded = AttachmentPointsLengthsFromRoot.Last();
								AttachmentPointsPositions.Add(LastPositionAdded);
								AttachmentPointsPointIndices.Add(CurrentPointIndex);
								AttachmentPointsScales.Add(LastScaleAdded);
								AttachmentPointsLengthsFromRoot.Add(LastLengthFromRootAdded);
							}
						}

						BudsToAdd = NumBuds;
						AxillaryRotationIteration++;
					}

					// Compute Normal vectors based on light optimal direction
					const FVector3f CurrentPointLightOptimalVector(BudDirectionAttribute[CurrentPointIndex][2]);
					const FVector3f NextPointLightOptimalVector(BudDirectionAttribute[NextPointIndex][2]);
					const FVector3f BudLightOptimalVector = FMath::Lerp(CurrentPointLightOptimalVector, NextPointLightOptimalVector,
						DistanceAlpha);

					FQuat4f QuatRotation = FQuat4f::FindBetweenNormals(BudApicalDirectionVector.GetSafeNormal(),
						BudLightOptimalVector.GetSafeNormal());
					const FVector3f ApicalDirectionRotated = QuatRotation.RotateVector(BudApicalDirectionVector);

					for (int32 i = 0; i < BudsToAdd; ++i)
					{
						AttachmentPointsNormalVectors.Add(ApicalDirectionRotated);
					}
				}
			}
		}

		for (int32 Idx = 0; Idx < AttachmentPointsLengthsFromRoot.Num(); Idx++)
		{
			FPVGraftAttributes Attributes{
				.BranchIndex = BranchIndex,
				.PointIndex = AttachmentPointsPointIndices[Idx],
				.AttachmentPoint = AttachmentPointsPositions[Idx],
				.UpVector = AttachmentPointsUpVectors[Idx],
				.NormalVector = AttachmentPointsNormalVectors[Idx],
				.Scale = AttachmentPointsScales[Idx],
				.LengthFromRoot = AttachmentPointsLengthsFromRoot[Idx]
			};

			SetGraft(OutCollection, SourceSkeletonCollection, SourceGraftCollection, Attributes, FoliageNamesOldIDsToNewIDs);
		}
	}
}
