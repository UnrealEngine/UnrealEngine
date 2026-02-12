// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVRotateAxillaryBranches.h"
#include "Helpers/PVTransformHelper.h"
#include "Helpers/PVAttributesHelper.h"

void FPVRotateAxillaryBranches::ApplyRotateAxillaryBranches(const FPVRotateAxillaryBranchesParams& InRotateAxillaryBranchesParams, FManagedArrayCollection& OutCollection)
{
	using namespace PV::Transform;

	const FRotateBranchPointsAttributeCollection Attributes(OutCollection);
	if (!Attributes.IsValid())
	{
		return;
	}
	
	PV::FBudDevelopmentAttributeConstView BudDevelopmentAttribute = PV::FBudDevelopmentAttribute::FindAttribute(OutCollection);
	if (!BudDevelopmentAttribute.IsValid())
	{
		return;
	}

	const int32 StartGeneration = InRotateAxillaryBranchesParams.StartGeneration;
	const int32 EndGeneration = InRotateAxillaryBranchesParams.NumGenerations <= 0 
		? MAX_int32 
		: InRotateAxillaryBranchesParams.StartGeneration + InRotateAxillaryBranchesParams.NumGenerations;

	const int32 StartLocalBranchGeneration = InRotateAxillaryBranchesParams.StartLocalBranchGeneration;
	const int32 EndLocalBranchGeneration = InRotateAxillaryBranchesParams.NumLocalBranchGenerations <= 0 
		? MAX_int32 
		: InRotateAxillaryBranchesParams.StartLocalBranchGeneration + InRotateAxillaryBranchesParams.NumLocalBranchGenerations;

	int32 CurrentBranchIndex = INDEX_NONE;
	int32 CurrentLocalBranchGeneration = 0;
	TArray<int32> BranchesLocalBranchGenerations;
	BranchesLocalBranchGenerations.SetNumZeroed(Attributes.BranchNumber.Num());

	float RotationSign = 1;
	for (const int32 TrunkIndex : PV::AttributesHelper::GetTrunkIndices(Attributes.BranchParentNumber))
	{
		const TArray<int32>& CurrentBranchPoints = Attributes.BranchPoints[TrunkIndex];
		if (CurrentBranchPoints.Num() == 0)
		{
			continue;
		}

		FVector PivotLocation = FVector::ZeroVector;
		const FRotateBranchPointsFunction CalcRotationFunction = [&](const FRotateBranchPointParams& Params, FRotateBranchPointResult& Result)
		{
			if (Params.BranchIndex != CurrentBranchIndex)
			{
				CurrentLocalBranchGeneration = 0;
				CurrentBranchIndex = Params.BranchIndex;
			}

			if (Params.PointChildBranchIndices.Num() > 0)
			{
				CurrentLocalBranchGeneration += 1;

				for (int32 ChildBranchIndex : Params.PointChildBranchIndices)
				{
					BranchesLocalBranchGenerations[ChildBranchIndex] = CurrentLocalBranchGeneration;
				}
			}

			if (Params.BranchPointIndex == 0 && Params.BranchIndex != TrunkIndex)
			{
				const int32 Generation = BudDevelopmentAttribute[Params.PointIndex].Generation;
				if (Generation < StartGeneration || Generation >= EndGeneration)
				{
					return;
				}

				const int32 LocalBranchGeneration = BranchesLocalBranchGenerations[Params.BranchIndex];
				if (LocalBranchGeneration < StartLocalBranchGeneration || LocalBranchGeneration >= EndLocalBranchGeneration)
				{
					return;
				}

				const FVector3f& ParentApical = Attributes.BudDirection[Params.ParentPointIndex].Apical;
				Result.Rotation = FQuat4f(ParentApical, FMath::DegreesToRadians(InRotateAxillaryBranchesParams.Rotation * RotationSign));

				if (InRotateAxillaryBranchesParams.bAlternatingRotations)
				{
					RotationSign *= -1;
				}
			}
		};

		RecursiveRotateBranchPoints_SplitPoints(Attributes, TrunkIndex, CalcRotationFunction);
	}
}