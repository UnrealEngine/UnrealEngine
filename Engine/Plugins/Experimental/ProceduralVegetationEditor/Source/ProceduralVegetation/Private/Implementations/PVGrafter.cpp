// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrafter.h"

#include "ProceduralVegetationModule.h"
#include "Utils/PVFloatRamp.h"
#include "Algo/RandomShuffle.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVMetaInfoFacade.h"
#include "Facades/PVPlantFacade.h"
#include "Facades/PVPointFacade.h"
#include "Facades/PVTreeFacade.h"
#include "Helpers/PVPlantTraversalHelper.h"
#include "Helpers/PVFoliageJSONHelper.h"
#include "Helpers/PVUtilities.h"
#include "Helpers/PVAttributesHelper.h"

using namespace PV::DistributionConditionUtils;
using PV::DistributionConditionUtils::FConditionAttributes;

template <typename Fn>
void FPVGrafter::ForEachGraftPointExcludingRoot(const int32 NumPoints, const int32 RootIndex, Fn&& Func)
{
	for (int32 SourceIndex = 0, TargetIndex = 0; SourceIndex < NumPoints; SourceIndex++)
	{
		if (SourceIndex == RootIndex)
		[[likely]]
		{
			continue;
		}

		Func(SourceIndex, TargetIndex);
		TargetIndex++;
	}
}


FTransform FPVGrafter::GetPointTransform(const FVector3f AttachmentPoint, const FVector3f UpVector, const FVector3f NormalVector, const float Scale)
{
	const FVector UpVectorN = FVector(UpVector).GetSafeNormal();
	if (UpVectorN.IsNearlyZero())
	{
		return FTransform(FQuat::Identity, FVector(AttachmentPoint), FVector(Scale));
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
	return FTransform(RotationQuat, FVector(AttachmentPoint), FVector(Scale));
}


void FPVGrafter::ComputeBranchGradientAttribute(
	PV::FPointBranchGradientAttributeView PointBranchGradientAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute)
{
	using namespace PV::PlantTraversalHelper;

	RecursiveWalkBranches(
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		[&](int32 BranchIndex)-> EForEachResult
			{
				const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
				check(BranchPoints.Num() > 1);

				for (int32 i = 0; i < BranchPoints.Num(); ++i)
				{
					const float BranchAlpha = i / static_cast<float>(BranchPoints.Num() - 1);
					PointBranchGradientAttribute[BranchPoints[i]] = 1.0 - BranchAlpha;
				}

				return EForEachResult::Continue;
			}
	);
}

void FPVGrafter::RescaleBranchForGraftingOnTip(FManagedArrayCollection& OutCollection, const int32 BranchIndex, const int32 BranchTipPointIndex,
                                               const float GraftTrunkLength)
{
	PV::Facades::FPointFacade PointFacade(OutCollection);
	PV::Facades::FBranchFacade BranchFacade(OutCollection);

	const TArray<int32>& BranchPoints = BranchFacade.GetPoints(BranchIndex);
	if (BranchPoints.Num() < 2)
	{
		return;
	}

	TArray<int32> SortedPointIndices = BranchPoints;
	SortedPointIndices.Sort([PointFacade](const int32& A, const int32& B)
		{
			return PointFacade.GetLengthFromRoot(A) < PointFacade.GetLengthFromRoot(B);
		});

	const int32 RootPointIndex = SortedPointIndices[0];

	const float RootPointLFR = PointFacade.GetLengthFromRoot(RootPointIndex);
	const float TipPointLFR = PointFacade.GetLengthFromRoot(BranchTipPointIndex);
	const float BranchLength = TipPointLFR - RootPointLFR;

	const float CombinedLengths = BranchLength + GraftTrunkLength;
	if (CombinedLengths <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	const float Ratio = BranchLength / CombinedLengths;
	const float RootPointScale = PointFacade.GetPointScale(RootPointIndex);
	const float TipPointScale = PointFacade.GetPointScale(BranchTipPointIndex);
	const float NewTipPointScale = FMath::Lerp(RootPointScale, TipPointScale, Ratio);

	int32 i = 1;
	while (SortedPointIndices[i - 1] != BranchTipPointIndex)
	{
		const int32 PtIndex = SortedPointIndices[i];
		const float PtScale = PointFacade.GetPointScale(PtIndex);

		const float NewPtScale = FMath::GetMappedRangeValueClamped(
			FVector2f(RootPointScale, TipPointScale),
			FVector2f(RootPointScale, NewTipPointScale),
			PtScale);

		PointFacade.SetPointScale(PtIndex, NewPtScale);
		i++;
	}
}

void FPVGrafter::SetGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
                          const FManagedArrayCollection& SourceGraftCollection, const FPVGraftAttributes& InAttributes)
{
	// Transform and set points
	PV::Facades::FPointFacade PointFacadeOut(OutCollection);
	PV::Facades::FPointFacade PointFacadeSourceGraft(SourceGraftCollection);
	const PV::Facades::FBranchFacade BranchFacadeSourceGraft(SourceGraftCollection);

	int32 SourceGraftTrunkBranchIndex = INDEX_NONE;
	for (int32 i = 0; i < BranchFacadeSourceGraft.GetElementCount(); ++i)
	{
		if (BranchFacadeSourceGraft.IsTrunk(i))
		{
			SourceGraftTrunkBranchIndex = i;
			break;
		}
	}
	check(SourceGraftTrunkBranchIndex != INDEX_NONE)

	const TArray<int32>& SourceGraftTrunkPoints = BranchFacadeSourceGraft.GetPoints(SourceGraftTrunkBranchIndex);
	check(SourceGraftTrunkPoints.Num() > 0);
	const int32 SourceGraftTrunkRootPointIndex = SourceGraftTrunkPoints[0];

	// Compute graft trunk length
	float GraftTrunkLength = 0;
	for (int32 PtIndex : SourceGraftTrunkPoints)
	{
		GraftTrunkLength = FMath::Max(GraftTrunkLength, PointFacadeSourceGraft.GetLengthFromRoot(PtIndex));
	}
	GraftTrunkLength *= InAttributes.Scale;

	// Get max bud age from source graft and add to all points' bud age in the source skeleton
	const int32 MaxBudAgeInSourceGraft = PointFacadeSourceGraft.GetMaxBudAge();
	PointFacadeOut.AddToBudAgeForAllPoints(MaxBudAgeInSourceGraft);

	const TManagedArray<int32>& SourceSkeletonBudNumbers = PointFacadeOut.GetBudNumbersAttribute();
	check(SourceSkeletonBudNumbers.Num() > 0);
	int32 MaxBudNumber = *Algo::MaxElement(SourceSkeletonBudNumbers.GetConstArray());
	const TManagedArray<int32>& SourceGraftBudNumbers = PointFacadeSourceGraft.GetBudNumbersAttribute();
	TArray<int32> TransformedBudNumbers;
	const int32 NumOfPointsInSourceGraft = PointFacadeSourceGraft.GetElementCount();
	// We will ignore the main trunk's root point when adding points to skeleton
	const int32 NumberOfPointsToAddToSkeleton = NumOfPointsInSourceGraft - 1;
	TransformedBudNumbers.SetNum(NumberOfPointsToAddToSkeleton);
	TMap<int32, int32> SourceGraftOldToNewBudNumbers;
	SourceGraftOldToNewBudNumbers.Reserve(NumberOfPointsToAddToSkeleton);
	int32 SourcePointIndex = 0;
	int32 TargetPointIndex = 0;
	while (SourcePointIndex < NumOfPointsInSourceGraft)
	{
		const int32 OldBudNumber = SourceGraftBudNumbers[SourcePointIndex];
		const int32 NewBudNumber = OldBudNumber + MaxBudNumber + 1;
		SourceGraftOldToNewBudNumbers.Add(OldBudNumber, NewBudNumber);
		if (SourcePointIndex != SourceGraftTrunkRootPointIndex)
		[[likely]]
		{
			TransformedBudNumbers[TargetPointIndex] = NewBudNumber;
			TargetPointIndex++;
		}
		SourcePointIndex++;
	}

	const int32 PointFacadeOutStartIndex = PointFacadeOut.GetElementCount();
	PointFacadeOut.SetBudNumbersFromIndex(TransformedBudNumbers, PointFacadeOutStartIndex);

	const TManagedArray<FVector3f>& PointPositions = PointFacadeSourceGraft.GetPositions();
	const FVector GraftRootPosition = FVector(PointPositions[SourceGraftTrunkRootPointIndex]);
	const FTransform Transform = GetPointTransform(InAttributes.AttachmentPoint, InAttributes.UpVector, InAttributes.NormalVector,
		InAttributes.Scale);
	TArray<FVector3f> TransformedPoints;
	TransformedPoints.SetNum(NumberOfPointsToAddToSkeleton);

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				const FVector SourcePointPosition = FVector(PointPositions[SourcePointIndex]);
				const FVector SourcePositionWrtRoot = SourcePointPosition - GraftRootPosition;
				const FVector RotatedScaledOffsetPosition = Transform.TransformPosition(SourcePositionWrtRoot);
				TransformedPoints[TargetPointIndex] = FVector3f(RotatedScaledOffsetPosition);
			});

	PointFacadeOut.SetPositionsFromIndex(TransformedPoints, PointFacadeOutStartIndex);


	const TManagedArray<float>& SourceGraftPointScales = PointFacadeSourceGraft.GetPointScales();
	TArray<float> TransformedPointScales;
	TransformedPointScales.SetNum(NumberOfPointsToAddToSkeleton);

	const float ParentPointPointScale = PointFacadeOut.GetPointScale(InAttributes.PointIndex);
	float SourceGraftRootPointScale = SourceGraftPointScales[SourceGraftTrunkRootPointIndex];

	if (FMath::IsNearlyZero(SourceGraftRootPointScale))
	[[unlikely]]
	{
		SourceGraftRootPointScale = 1;
	}
	const float ParentToGraftRootPointScaleRatio = ParentPointPointScale / SourceGraftRootPointScale;

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				TransformedPointScales[TargetPointIndex] =
					SourceGraftPointScales[SourcePointIndex] * ParentToGraftRootPointScaleRatio;
			});

	PointFacadeOut.SetPointScalesFromIndex(TransformedPointScales, PointFacadeOutStartIndex);

	const TManagedArray<float>& LFRs = PointFacadeSourceGraft.GetLengthFromRootsArray();
	TArray<float> TransformedLFRs;
	TransformedLFRs.SetNum(NumberOfPointsToAddToSkeleton);

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				TransformedLFRs[TargetPointIndex] = ((LFRs[SourcePointIndex] - LFRs[SourceGraftTrunkRootPointIndex]) * InAttributes.Scale)
					+ InAttributes.LengthFromRoot;
			});

	PointFacadeOut.SetLFRsFromIndex(TransformedLFRs, PointFacadeOutStartIndex);

	const TManagedArray<float>& LengthFromSeeds = PointFacadeSourceGraft.GetLengthFromSeedsArray();
	TArray<float> TransformedLengthFromSeeds;
	TransformedLengthFromSeeds.SetNum(NumberOfPointsToAddToSkeleton);

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				TransformedLengthFromSeeds[TargetPointIndex] = ((LengthFromSeeds[SourcePointIndex] - LengthFromSeeds[SourceGraftTrunkRootPointIndex])
					* InAttributes.Scale) + InAttributes.LengthFromRoot;
			});

	PointFacadeOut.SetLengthFromSeedsArrayFromIndex(TransformedLengthFromSeeds, PointFacadeOutStartIndex);

	const TManagedArray<TArray<float>>& BudLightDetectedArrays = PointFacadeSourceGraft.GetBudLightDetectedArrays();

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				PointFacadeOut.SetBudLightDetected(TargetPointIndex + PointFacadeOutStartIndex, BudLightDetectedArrays[SourcePointIndex]);
			});


	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				const TArray<int>& BudDevelopmentValuesInGraftPoint = PointFacadeSourceGraft.GetBudDevelopment(SourcePointIndex);
				const TArray<int>& BudDevelopmentValuesInAttachmentPoint = PointFacadeOut.GetBudDevelopment(InAttributes.PointIndex);
				const int32 NumOfValuesInSource = BudDevelopmentValuesInGraftPoint.Num();
				TArray<int> TransformedValues;
				TransformedValues.SetNum(NumOfValuesInSource);
				check(NumOfValuesInSource == 6);

				// 0_Generation
				TransformedValues[0] = BudDevelopmentValuesInGraftPoint[0] + BudDevelopmentValuesInAttachmentPoint[0];

				// 1_BudAge
				// Max bud age from source graft has already been added to all the points in the source skeleton
				TransformedValues[1] = BudDevelopmentValuesInGraftPoint[1];

				// 2_BranchAge
				TransformedValues[2] = BudDevelopmentValuesInGraftPoint[2] + BudDevelopmentValuesInAttachmentPoint[2];

				// 3_AgeSenescence
				TransformedValues[3] = 0;

				// 4_LightSenescence
				TransformedValues[4] = 0;

				// 5_RelativeBudAge
				TransformedValues[5] = TransformedValues[0];

				PointFacadeOut.SetBudDevelopment(TargetPointIndex + PointFacadeOutStartIndex, TransformedValues);
			});

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				const TArray<float>& BudHormoneLevelsInGraftPoint = PointFacadeSourceGraft.GetBudHormoneLevels(SourcePointIndex);
				// keeping them the same as original graft for now
				// TODO: recompute and update
				PointFacadeOut.SetBudHormoneLevels(TargetPointIndex + PointFacadeOutStartIndex, BudHormoneLevelsInGraftPoint);
			});

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				const TArray<FVector3f>& BudDirectionsInGraftPoint = PointFacadeSourceGraft.GetBudDirection(SourcePointIndex);
				const int32 NumOfValues = BudDirectionsInGraftPoint.Num();
				TArray<FVector3f> TransformedValues;
				TransformedValues.SetNum(NumOfValues);

				for (int32 j = 0; j < NumOfValues; ++j)
				{
					TransformedValues[j] = FVector3f(Transform.TransformVectorNoScale(FVector(BudDirectionsInGraftPoint[j])));
				}
				PointFacadeOut.SetBudDirections(TargetPointIndex + PointFacadeOutStartIndex, TransformedValues);
			});

	ForEachGraftPointExcludingRoot(NumOfPointsInSourceGraft, SourceGraftTrunkRootPointIndex,
		[&](const int32 SourcePointIndex, const int32 TargetPointIndex)
			{
				TArray<int> BudStatusInGraftPoint;
				PointFacadeSourceGraft.GetBudStatus(SourcePointIndex, BudStatusInGraftPoint);
				PointFacadeOut.SetBudStatus(TargetPointIndex + PointFacadeOutStartIndex, BudStatusInGraftPoint);
			});

	// Transform and set branches
	PV::Facades::FBranchFacade BranchFacadeOut(OutCollection);

	const int32 NumOfBranchesInSource = BranchFacadeSourceGraft.GetElementCount();
	const int32 NumOfBranchesInTarget = BranchFacadeOut.GetElementCount();

	int32 NumOfBranchesToAdd = NumOfBranchesInSource - (InAttributes.bIsTipInstance
		? 1
		: 0);
	BranchFacadeOut.AddElements(NumOfBranchesToAdd);

	int32 SourceIndex = 0;
	int32 TargetIndex = NumOfBranchesInTarget;
	while (SourceIndex < NumOfBranchesInSource)
	{
		TArray<int32> SourceBranchPoints = BranchFacadeSourceGraft.GetPoints(SourceIndex);

		const int32 NumOfPointsInSource = SourceBranchPoints.Num();
		TArray<int32> TransformedBranchPoints;
		TransformedBranchPoints.Reserve(NumOfPointsInSource);

		for (int32 j = 0; j < NumOfPointsInSource; ++j)
		{
			if (const int32 BranchPoint = SourceBranchPoints[j];
				BranchPoint < SourceGraftTrunkRootPointIndex)
			{
				TransformedBranchPoints.Add(PointFacadeOutStartIndex + BranchPoint);
			}
			else if (BranchPoint > SourceGraftTrunkRootPointIndex)
			{
				TransformedBranchPoints.Add(PointFacadeOutStartIndex + BranchPoint - 1);
			}
		}

		if (SourceIndex == SourceGraftTrunkBranchIndex)
		[[unlikely]]
		{
			if (InAttributes.bIsTipInstance)
			{
				TArray<int32> TargetBranchPoints = BranchFacadeOut.GetPoints(InAttributes.BranchIndex);
				TargetBranchPoints.Append(TransformedBranchPoints);
				BranchFacadeOut.SetPoints(InAttributes.BranchIndex, TargetBranchPoints);

				RescaleBranchForGraftingOnTip(OutCollection, InAttributes.BranchIndex, InAttributes.PointIndex, GraftTrunkLength);
			}
			else
			{
				TransformedBranchPoints.Insert(InAttributes.PointIndex, 0);
				BranchFacadeOut.SetPoints(TargetIndex, TransformedBranchPoints);
				TargetIndex++;
			}
		}
		else
		[[likely]]
		{
			BranchFacadeOut.SetPoints(TargetIndex, TransformedBranchPoints);
			TargetIndex++;
		}

		SourceIndex++;
	}


	check(NumOfBranchesInTarget > 0);
	const int32 BranchFacadeOutStartIndex = NumOfBranchesInTarget;
	const int32 MaxBranchNumberInTarget = *Algo::MaxElement(BranchFacadeOut.GetBranchNumbers());
	const int32 BranchNumberBeingAttachedToInTarget = BranchFacadeOut.GetBranchNumber(InAttributes.BranchIndex);
	const TManagedArray<int32>& BranchNumbers = BranchFacadeSourceGraft.GetBranchNumbers();
	TMap<int32, int32> SourceOldBranchNumbersToNewBranchNumbers;
	SourceOldBranchNumbersToNewBranchNumbers.Reserve(NumOfBranchesInSource);

	for (int32 i = 0; i < NumOfBranchesInSource; ++i)
	{
		const int32 NewBranchNumber = (i == SourceGraftTrunkBranchIndex && InAttributes.bIsTipInstance)
			? BranchNumberBeingAttachedToInTarget
			: BranchNumbers[i] + MaxBranchNumberInTarget;
		SourceOldBranchNumbersToNewBranchNumbers.Add(BranchNumbers[i], NewBranchNumber);
	}

	TArray<int32> TransformedBranchNumbers;
	TransformedBranchNumbers.SetNum(NumOfBranchesToAdd);
	SourceIndex = 0;
	TargetIndex = 0;
	while (SourceIndex < NumOfBranchesInSource)
	{
		if (!(InAttributes.bIsTipInstance && SourceIndex == SourceGraftTrunkBranchIndex))
		[[likely]]
		{
			TransformedBranchNumbers[TargetIndex] = SourceOldBranchNumbersToNewBranchNumbers[BranchNumbers[SourceIndex]];
			TargetIndex++;
		}

		SourceIndex++;
	}

	BranchFacadeOut.SetBranchNumbersFromIndex(TransformedBranchNumbers, BranchFacadeOutStartIndex);

	const TManagedArray<int32>& ParentBranchNumbers = BranchFacadeSourceGraft.GetParentBranchNumbers();
	TArray<int32> TransformedParentBranchNumbers;
	TransformedParentBranchNumbers.SetNum(NumOfBranchesToAdd);
	SourceIndex = 0;
	TargetIndex = 0;
	while (SourceIndex < NumOfBranchesInSource)
	{
		if (!(InAttributes.bIsTipInstance && SourceIndex == SourceGraftTrunkBranchIndex))
		[[likely]]
		{
			TransformedParentBranchNumbers[TargetIndex] = ParentBranchNumbers[SourceIndex] == 0
				? BranchNumberBeingAttachedToInTarget
				: SourceOldBranchNumbersToNewBranchNumbers[BranchNumbers[SourceIndex]];
			TargetIndex++;
		}

		SourceIndex++;
	}

	BranchFacadeOut.SetParentBranchNumbersFromIndex(TransformedParentBranchNumbers, BranchFacadeOutStartIndex);

	const TManagedArray<int32>& BranchHierarchyNumbers = BranchFacadeSourceGraft.GetBranchHierarchyNumbers();
	TArray<int32> TransformedBranchHierarchyNumbers;
	TransformedBranchHierarchyNumbers.SetNum(NumOfBranchesToAdd);
	const int32 BranchHierarchyNumberOfTarget = BranchFacadeOut.GetBranchHierarchyNumber(InAttributes.BranchIndex);
	SourceIndex = 0;
	TargetIndex = 0;
	while (SourceIndex < NumOfBranchesInSource)
	{
		if (!(InAttributes.bIsTipInstance && SourceIndex == SourceGraftTrunkBranchIndex))
		[[likely]]
		{
			TransformedBranchHierarchyNumbers[TargetIndex] = BranchHierarchyNumbers[SourceIndex] + BranchHierarchyNumberOfTarget;
			TargetIndex++;
		}

		SourceIndex++;
	}

	BranchFacadeOut.SetBranchHierarchyNumbersFromIndex(TransformedBranchHierarchyNumbers, BranchFacadeOutStartIndex);

	// Commented out for now since Grower node is currently generating inconsistent source bud numbers 
	//
	// const TManagedArray<int32>& BranchSourceBudNumbers = BranchFacadeSourceGraft.GetBranchSourceBudNumbers();
	// TArray<int32> TransformedBranchSourceBudNumbers;
	// TransformedBranchSourceBudNumbers.SetNum(NumOfBranchesToAdd);
	//
	// SourceIndex = 0;
	// TargetIndex = 0;
	// while (SourceIndex < NumOfBranchesInSource)
	// {
	// 	if (!(InAttributes.bIsTipInstance && SourceIndex == SourceTrunkBranchIndex))
	// 	[[likely]]
	// 	{
	// 		const int32 ParentPointSourceBudNumber = PointFacadeOut.GetBudNumber(InAttributes.PointIndex);
	// 		const int32 SourceBudNumber = BranchSourceBudNumbers[SourceIndex];
	// 		const int32 NewSourceBudNumber = SourceBudNumber == 1
	// 			? ParentPointSourceBudNumber
	// 			: SourceGraftOldToNewBudNumbers[SourceBudNumber];
	// 		TransformedBranchSourceBudNumbers[TargetIndex] = NewSourceBudNumber;
	// 		TargetIndex++;
	// 	}
	//
	// 	SourceIndex++;
	// }
	//
	// BranchFacadeOut.SetBranchSourceBudNumbersFromIndex(TransformedBranchSourceBudNumbers, BranchFacadeOutStartIndex);


	SourceIndex = 0;
	TargetIndex = NumOfBranchesInTarget;
	while (SourceIndex < NumOfBranchesInSource)
	{
		if (!(InAttributes.bIsTipInstance && SourceIndex == SourceGraftTrunkBranchIndex))
		[[likely]]
		{
			const TArray<int32>& SourceBranchChildren = BranchFacadeSourceGraft.GetChildren(SourceIndex);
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

			BranchFacadeOut.SetChildren(TargetIndex, TransformedChildren);
			TargetIndex++;
		}

		SourceIndex++;
	}


	SourceIndex = 0;
	TargetIndex = NumOfBranchesInTarget;
	while (SourceIndex < NumOfBranchesInSource)
	{
		if (!(InAttributes.bIsTipInstance && SourceIndex == SourceGraftTrunkBranchIndex))
		[[likely]]
		{
			const TArray<int32>& SourceBranchParents = BranchFacadeSourceGraft.GetParents(SourceIndex);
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

			BranchFacadeOut.SetParents(TargetIndex, TransformedParents);
			TargetIndex++;
		}

		SourceIndex++;
	}

	const int32 PlantNumberOfTargetBranch = BranchFacadeOut.GetBranchPlantNumber(InAttributes.BranchIndex);
	SourceIndex = 0;
	TargetIndex = NumOfBranchesInTarget;
	while (SourceIndex < NumOfBranchesInSource)
	{
		if (!(InAttributes.bIsTipInstance && SourceIndex == SourceGraftTrunkBranchIndex))
		[[likely]]
		{
			BranchFacadeOut.SetBranchPlantNumber(TargetIndex, PlantNumberOfTargetBranch);
			TargetIndex++;
		}

		SourceIndex++;
	}
}

bool FPVGrafter::RemoveFoliageDataIfPresent(FManagedArrayCollection& OutCollection)
{
	bool bRemovedFoliageData = false;
	PV::Facades::FBranchFacade BranchFacade(OutCollection);

	if (OutCollection.HasGroup(PV::GroupNames::FoliageNamesGroup) || OutCollection.HasGroup(PV::GroupNames::FoliageGroup))
	{
		if (OutCollection.HasGroup(PV::GroupNames::FoliageNamesGroup))
			OutCollection.RemoveGroup(PV::GroupNames::FoliageNamesGroup);

		if (OutCollection.HasGroup(PV::GroupNames::FoliageGroup))
			OutCollection.RemoveGroup(PV::GroupNames::FoliageGroup);

		for (int32 i = 0; i < BranchFacade.GetElementCount(); ++i)
		{
			BranchFacade.SetBranchFoliageIDs(i, {});
		}

		bRemovedFoliageData = true;
	}

	return bRemovedFoliageData;
}

TArray<FManagedArrayCollection> FPVGrafter::ExtractIndividualPlants(const FManagedArrayCollection& InCollection)
{
	const PV::Facades::FPlantFacade PlantFacadeSourceGraft(InCollection);

	TArray<int32> PlantNumbersInGraft = PlantFacadeSourceGraft.GetPlantNumbers();
	TArray<FManagedArrayCollection> IndividualPlants;
	if (PlantNumbersInGraft.Num() > 1)
	{
		IndividualPlants.Reserve(PlantNumbersInGraft.Num());
		for (const int32 PlantNumber : PlantNumbersInGraft)
		{
			FManagedArrayCollection NewCollection;
			InCollection.CopyTo(&NewCollection);
			PV::Facades::FBranchFacade BranchFacade(NewCollection);
			TArray<int> BranchesToRemove;
			BranchesToRemove.Reserve(BranchFacade.GetElementCount());
			for (int32 BranchIndex = 0; BranchIndex < BranchFacade.GetElementCount(); ++BranchIndex)
			{
				int32 PlantNumberOfBranch;
				BranchFacade.GetPlantNumber(BranchIndex, PlantNumberOfBranch);
				if (PlantNumberOfBranch != PlantNumber)
				{
					BranchesToRemove.Add(BranchIndex);
				}
			}

			PV::Facades::FTreeFacade::RemoveBranches(BranchFacade, BranchesToRemove, NewCollection);
			IndividualPlants.Add(NewCollection);
		}
	}
	else
	{
		IndividualPlants.Add(InCollection);
	}

	return IndividualPlants;
}

void FPVGrafter::DistributeGraftWithHormoneBasedSettings(FManagedArrayCollection& OutCollection,
                                                         const FManagedArrayCollection& SourceSkeletonCollection,
                                                         TArray<FManagedArrayCollection>& SourceGraftCollections,
                                                         const FHormoneBasedSettings::FDistributionSettings& DistributionSettings,
                                                         const FHormoneBasedSettings::FPhyllotaxySettings& PhyllotaxySettings,
                                                         const FHormoneBasedSettings::FScaleSettings& ScaleSettings,
                                                         const FHormoneBasedSettings::FVectorSettings& VectorSettings,
                                                         const FMiscSettings& MiscSettings,
                                                         const FPVFoliageDistributionConditions& DistributionConditions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVGrafter::DistributeGraftWithHormoneBasedSettings);

	FRandomStream RandomStream;
	RandomStream.Initialize(MiscSettings.RandomSeed);

	PV::Facades::FBranchFacade BranchFacadeSourceSkeleton(SourceSkeletonCollection);
	PV::Facades::FPointFacade PointFacadeSourceSkeleton(SourceSkeletonCollection);

	auto PointBranchGradientAttribute = PV::FPointBranchGradientAttribute::GetAttribute(OutCollection);
	auto BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(OutCollection);
	auto BranchChildrenAttribute = PV::FBranchChildrenAttribute::GetAttribute(OutCollection);
	auto BranchNumberAttribute = PV::FBranchNumberAttribute::GetAttribute(OutCollection);
	auto BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(OutCollection);

	// Only need to do this temporarily since legacy skeleton has inconsistent data in children
	// TODO: Remove this once support for legacy skeletons is droppped
	PV::Facades::FBranchFacade BranchFacadeOut(OutCollection);
	BranchFacadeOut.RecomputeBranchChildren();

	ComputeBranchGradientAttribute(
		PointBranchGradientAttribute,
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		BranchPointsAttribute);

	FNormalizedPointCaches NormalizedPointCaches;
	FBuildOptions BuildOptions;
	BuildOptions.bComputePScales = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Scale);
	BuildOptions.bComputeLight = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Light);
	BuildOptions.bComputeHealth = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Health);

	BuildNormalizedPointCaches(
		SourceSkeletonCollection,
		BuildOptions,
		NormalizedPointCaches);

	// We extract all individual plants from the graft source as separate collections for simplicity
	TArray<FManagedArrayCollection> GraftSourcesExtracted;
	for (auto& Source : SourceGraftCollections)
	{
		GraftSourcesExtracted.Append(ExtractIndividualPlants(Source));
	}

	check(GraftSourcesExtracted.Num() > 0);

	TArray<PV::Facades::FGraftData> CandidateGraftData;
	CandidateGraftData.SetNum(GraftSourcesExtracted.Num());

	for (int32 i = 0; i < GraftSourcesExtracted.Num(); ++i)
	{
		const PV::Facades::FMetaInfoFacade MetaInfoFacade(GraftSourcesExtracted[i]);
		CandidateGraftData[i] = MetaInfoFacade.GetGraftAttributes();
	}

	TManagedArrayAccessor<TArray<FVector3f>> BudDirectionAttribute(OutCollection, PV::AttributeNames::BudDirection,
		PV::GroupNames::PointGroup);
	TManagedArrayAccessor<float> BranchGradientsAttribute(OutCollection, PV::AttributeNames::BranchGradient,
		PV::GroupNames::PointGroup);
	TManagedArrayAccessor<TArray<float>> BudHormoneLevels(OutCollection, PV::AttributeNames::BudHormoneLevels,
		PV::GroupNames::PointGroup);

	float PhyllotaxyFormationLeaf = 180;
	float MinBudsLeaf = 1;
	float MaxBudsLeaf = 1;
	bool ResetPhyllotaxyLeaf = PhyllotaxySettings.ResetPhyllotaxy;
	float PhyllotaxyOffsetLeaf = PhyllotaxySettings.PhyllotaxyOffset;

	switch (PhyllotaxySettings.PhyllotaxyType)
	{
	case EPhyllotaxyType::Alternate: PhyllotaxyFormationLeaf = 180 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = MaxBudsLeaf = 1;
		break;
	case EPhyllotaxyType::Opposite: PhyllotaxyFormationLeaf = PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = MaxBudsLeaf = 2;
		break;
	case EPhyllotaxyType::Decussate: PhyllotaxyFormationLeaf = 90 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = MaxBudsLeaf = 2;
		break;
	case EPhyllotaxyType::Whorled: PhyllotaxyFormationLeaf = 90 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
		MinBudsLeaf = PhyllotaxySettings.MinimumNodeBuds;
		MaxBudsLeaf = PhyllotaxySettings.MaximumNodeBuds;
		break;
	case EPhyllotaxyType::Spiral:
		{
			// These leaf arrangement configurations where Distichous is two leaves, Tristichous is three etc.
			switch (PhyllotaxySettings.PhyllotaxyFormation)
			{
			case EPhyllotaxyFormation::Distichous: PhyllotaxyFormationLeaf = 180 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Tristichous: PhyllotaxyFormationLeaf = 120 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Pentastichous: PhyllotaxyFormationLeaf = 144 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Octastichous: PhyllotaxyFormationLeaf = 135 + PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			case EPhyllotaxyFormation::Parastichous: PhyllotaxyFormationLeaf = PhyllotaxySettings.PhyllotaxyAdditionalAngle;
				break;
			}

			MinBudsLeaf = MaxBudsLeaf = 1;
			break;
		}
	}

	const int32 NumBranches = BranchFacadeSourceSkeleton.GetElementCount();
	const TManagedArray<int32>& SourceSkeletonBudNumbers = PointFacadeSourceSkeleton.GetBudNumbersAttribute();

	check(SourceSkeletonBudNumbers.Num() > 0);
	const int32 MaxBudNumber = *Algo::MaxElement(SourceSkeletonBudNumbers.GetConstArray());
	int32 CurrentBudNumber = MaxBudNumber + 1;

	auto IsValidCandidate = [&](int32 CandidateIndex) -> bool
		{
			return CandidateGraftData.IsValidIndex(CandidateIndex);
		};

	auto GetCandidateValue = [CandidateGraftData](int32 CandidateIndex, EFoliageDistributionCondition Condition) -> float
		{
			const auto& [Light, UpAlignment, Health, bTip] = CandidateGraftData[CandidateIndex];

			switch (Condition)
			{
			case EFoliageDistributionCondition::Light:
				return Light;
			case EFoliageDistributionCondition::UpAlignment:
				return UpAlignment;
			case EFoliageDistributionCondition::Health:
				return Health;
			case EFoliageDistributionCondition::Tip:
				return bTip
					? 1.0f
					: 0.0f;
			case EFoliageDistributionCondition::Scale:
				return 0.0f;

			default:
				return 0.0f;
			}
		};

	// Compute attachment points in terms of normalized distances
	for (int32 BranchIndex = 0; BranchIndex < NumBranches; ++BranchIndex)
	{
		FConditionAttributes ConditionAttrs;
		TArray<float> NormalizedAttachmentPoints;
		TArray<float> NormalizedAttachmentPointsFinal;
		TArray<FVector3f> AttachmentPointsPositions;
		TArray<float> AttachmentPointsLengthsFromRoot;
		TArray<FVector3f> AttachmentPointsUpVectors;
		TArray<FVector3f> AttachmentPointsNormalVectors;
		TArray<float> AttachmentPointsScales;
		TArray<int32> AttachmentPointsPointIndices;
		const TArray<int32>& BranchPoints = BranchFacadeSourceSkeleton.GetPoints(BranchIndex);

		if (BranchPoints.Num() < 2)
		{
			continue;
		}

		const float FirstPointLengthFromRoot = PointFacadeSourceSkeleton.GetLengthFromRoot(BranchPoints[0]);
		const float LastPointLengthFromRoot = PointFacadeSourceSkeleton.GetLengthFromRoot(BranchPoints.Last());
		const float BranchLength = LastPointLengthFromRoot - FirstPointLengthFromRoot;

		if (BranchLength <= KINDA_SMALL_NUMBER)
		{
			continue;
		}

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

		if (ResetPhyllotaxyLeaf)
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
					const float DistanceAlpha = (NextPointLfrNormalized - CurrentPointLfrNormalized) < KINDA_SMALL_NUMBER
						? 1.0f
						: (NormalizedAttachmentPoints[Idx] -
							CurrentPointLfrNormalized) / (NextPointLfrNormalized - CurrentPointLfrNormalized);

					const float EthyleneLevel = FMath::Lerp(EthyleneLevelAtCurrentPoint, EthyleneLevelAtNextPoint, DistanceAlpha);

					if ((EthyleneLevel - 0.001f) >= DistributionSettings.EthyleneThreshold)
					{
						continue;
					}

					const FVector3f Position = FMath::Lerp(CurrentPointPosition, NextPointPosition, DistanceAlpha);
					AttachmentPointsPositions.Add(Position);

					const float AttachmentPointLfr = FMath::GetMappedRangeValueClamped(
						FVector2f(0.0f, 1.0f),
						FVector2f(FirstPointLengthFromRoot, LastPointLengthFromRoot),
						NormalizedAttachmentPoints[Idx]);
					AttachmentPointsLengthsFromRoot.Add(AttachmentPointLfr);

					int32 IndexAdded;
					// Don't add a new point for a tip instance
					if (Idx == 0 && FMath::IsNearlyEqual(AttachmentPointLfr, LastPointLengthFromRoot, 0.001f))
					{
						IndexAdded = NextPointIndex;
					}
					else
					{
						// Setting NjordPixelIdx to an integer value so that it is not removed
						// in the mesher when it removes non bud points
						IndexAdded = PV::Utilities::AddInterpolatedPointToCollection(
							OutCollection,
							CurrentPointIndex,
							NextPointIndex,
							DistanceAlpha,
							CurrentBudNumber,
							CurrentBudNumber);

						CurrentBudNumber++;
					}
					AttachmentPointsPointIndices.Add(IndexAdded);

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

					ConditionAttrs.UpAlignment.Add(UpAlignmentNormalized(BudApicalDirectionVector));

					const float CurrentLightAvailable = NormalizedPointCaches.Light[CurrentPointIndex];
					const float NextLightAvailable = NormalizedPointCaches.Light[NextPointIndex];
					const float BudLightReceived = FMath::Lerp(CurrentLightAvailable, NextLightAvailable, DistanceAlpha);
					ConditionAttrs.Light.Add(BudLightReceived);

					const float CurrentHealth = NormalizedPointCaches.Health[CurrentPointIndex];
					const float NextHealth = NormalizedPointCaches.Health[NextPointIndex];
					const float BudHealth = FMath::Lerp(CurrentHealth, NextHealth, DistanceAlpha);
					ConditionAttrs.Health.Add(BudHealth);

					const float CurrentPScale = NormalizedPointCaches.PScales[CurrentPointIndex];
					const float NextPScale = NormalizedPointCaches.PScales[NextPointIndex];
					const float PointPScale = FMath::Lerp(CurrentPScale, NextPScale, DistanceAlpha);
					ConditionAttrs.Scale.Add(PointPScale);

					const bool bIsTip =
						(BranchPointIndex == BranchPoints.Num() - 2) &&
						FMath::IsNearlyEqual(DistanceAlpha, 1.0f, 1e-3f);
					ConditionAttrs.Tip.Add(Tip(bIsTip));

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
								int32 LastPointIndexAdded = AttachmentPointsPointIndices.Last();
								AttachmentPointsPositions.Add(LastPositionAdded);
								AttachmentPointsPointIndices.Add(LastPointIndexAdded);
								AttachmentPointsScales.Add(LastScaleAdded);
								AttachmentPointsLengthsFromRoot.Add(LastLengthFromRootAdded);

								ConditionAttrs.Light.Add(ConditionAttrs.Light.Last());
								ConditionAttrs.Health.Add(ConditionAttrs.Health.Last());
								ConditionAttrs.UpAlignment.Add(ConditionAttrs.UpAlignment.Last());
								ConditionAttrs.Scale.Add(ConditionAttrs.Scale.Last());
								ConditionAttrs.Tip.Add(ConditionAttrs.Tip.Last());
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
			bool bIsTipInstance =
				Idx == 0 && FMath::IsNearlyEqual(AttachmentPointsLengthsFromRoot[Idx], LastPointLengthFromRoot, 0.001f);

			FPVGraftAttributes Attributes{
				.BranchIndex = BranchIndex,
				.PointIndex = AttachmentPointsPointIndices[Idx],
				.AttachmentPoint = AttachmentPointsPositions[Idx],
				.UpVector = AttachmentPointsUpVectors[Idx],
				.NormalVector = AttachmentPointsNormalVectors[Idx],
				.Scale = AttachmentPointsScales[Idx],
				.LengthFromRoot = AttachmentPointsLengthsFromRoot[Idx],
				.bIsTipInstance = bIsTipInstance
			};

			check(GraftSourcesExtracted.Num() > 0);

			ConditionPicker::FPointConditionSample Sample;
			Sample.Light = ConditionAttrs.Light[Idx];
			Sample.UpAlignment = ConditionAttrs.UpAlignment[Idx];
			Sample.Health = ConditionAttrs.Health[Idx];
			Sample.Tip = ConditionAttrs.Tip[Idx];
			Sample.Scale = ConditionAttrs.Scale[Idx];

			const int32 PickedCandidateIndex = ConditionPicker::PickCandidateIndex(
				GraftSourcesExtracted.Num(),
				DistributionConditions,
				Sample,
				RandomStream,
				GetCandidateValue,
				IsValidCandidate);

			if (PickedCandidateIndex == INDEX_NONE)
			{
				continue;
			}

			const FManagedArrayCollection& PickedSourceGraft = GraftSourcesExtracted[PickedCandidateIndex];

			SetGraft(OutCollection, SourceSkeletonCollection, PickedSourceGraft, Attributes);
		}
	}
}

TMap<int32, float> FPVGrafter::ComputeBranchLengths(PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
                                                    PV::FBranchPointsAttributeConstView BranchPointsAttribute)
{
	const int32 NumOfBranches = BranchPointsAttribute.Num();
	TMap<int32, float> BranchIndicesToBranchLengths;
	BranchIndicesToBranchLengths.Reserve(NumOfBranches);

	for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; BranchIndex++)
	{
		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];
		if (BranchPoints.Num() < 2)
		{
			BranchIndicesToBranchLengths.Add(BranchIndex, 0.0f);
			continue;
		}

		TArray<int32> SortedPointIndices = BranchPoints;
		SortedPointIndices.Sort([PointLengthFromRootAttribute](const int32& A, const int32& B)
			{
				return PointLengthFromRootAttribute[A] < PointLengthFromRootAttribute[B];
			});

		const int32 RootPointIndex = SortedPointIndices[0];
		const int32 BranchTipPointIndex = SortedPointIndices.Last();

		const float RootPointLFR = PointLengthFromRootAttribute[RootPointIndex];
		const float TipPointLFR = PointLengthFromRootAttribute[BranchTipPointIndex];
		const float BranchLength = TipPointLFR - RootPointLFR;

		BranchIndicesToBranchLengths.Add(BranchIndex, BranchLength);
	}

	return BranchIndicesToBranchLengths;
}

FVector3f FPVGrafter::SampleVectorByFloat(const float SampleValue, const TArray<int32>& SortedPointIndices,
                                          PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
                                          PV::FPointPositionAttributeConstView PointPositionAttribute)
{
	if (SortedPointIndices.Num() < 2)
	{
		return FVector3f();
	}

	const int32 FirstPointIndex = SortedPointIndices[0];
	const int32 LastPointIndex = SortedPointIndices.Last();
	float Value0 = 1.0f - PointPlantGradientAttribute[FirstPointIndex];
	float Value1 = 1.0f - PointPlantGradientAttribute[LastPointIndex];
	FVector3f OutValue(Value0, Value0, Value0);

	if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
	{
		for (int32 i = 1; i < SortedPointIndices.Num(); i++)
		{
			Value1 = 1.0f - PointPlantGradientAttribute[SortedPointIndices[i]];
			if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
			{
				FVector3f P0 = PointPositionAttribute[SortedPointIndices[i - 1]];
				FVector3f P1 = PointPositionAttribute[SortedPointIndices[i]];

				float Blend = FMath::GetMappedRangeValueClamped(
					FVector2f(Value0, Value1),
					FVector2f(0.0f, 1.0f),
					SampleValue);

				OutValue = FMath::Lerp(P0, P1, Blend);
			}

			Value0 = Value1;
		}
	}
	else
	{
		if (FMath::Abs(Value0 - SampleValue) > FMath::Abs(Value1 - SampleValue))
		{
			OutValue = FVector3f(Value1, Value1, Value1);
		}
	}

	return OutValue;
}

float FPVGrafter::SampleFloatByFloat(const float SampleValue, const TArray<int32>& SortedPointIndices,
                                     PV::FPointPlantGradientAttributeConstView PointPlantGradientAttribute,
                                     PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute)
{
	if (SortedPointIndices.Num() < 2)
	{
		return -1.0f;
	}

	const int32 FirstPointIndex = SortedPointIndices[0];
	const int32 LastPointIndex = SortedPointIndices.Last();
	float Value0 = 1.0f - PointPlantGradientAttribute[FirstPointIndex];
	float Value1 = 1.0f - PointPlantGradientAttribute[LastPointIndex];
	float OutValue = Value0;

	if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
	{
		for (int32 i = 1; i < SortedPointIndices.Num(); i++)
		{
			Value1 = 1.0f - PointPlantGradientAttribute[SortedPointIndices[i]];
			if (FMath::IsWithinInclusive(SampleValue, Value0, Value1))
			{
				float P0 = PointLengthFromRootAttribute[SortedPointIndices[i - 1]];
				float P1 = PointLengthFromRootAttribute[SortedPointIndices[i]];

				float Blend = FMath::GetMappedRangeValueClamped(
					FVector2f(Value0, Value1),
					FVector2f(0.0f, 1.0f),
					SampleValue);

				OutValue = FMath::Lerp(P0, P1, Blend);
			}

			Value0 = Value1;
		}
	}
	else
	{
		if (FMath::Abs(Value0 - SampleValue) > FMath::Abs(Value1 - SampleValue))
		{
			OutValue = Value1;
		}
	}

	return OutValue;
}

bool FPVGrafter::FindPointByNormalizedLengthFromRoot(float SampleValue, const TArray<int32>& SortedPointIndices,
                                                     PV::FPointLengthFromRootAttributeConstView PointLengthFromRootAttribute,
                                                     const float LFRofRoot, const float LFRofTip, int32& PreviousPointIndex, int32& NextPointIndex,
                                                     float& OutAlpha)
{
	if (SortedPointIndices.Num() < 2)
	{
		return false;
	}

	SampleValue = FMath::Clamp(SampleValue, 0.0f, 1.0f);

	const float SampleLengthFromRoot = FMath::GetMappedRangeValueClamped(
		FVector2f(0.0f, 1.0f),
		FVector2f(LFRofRoot, LFRofTip),
		SampleValue);

	for (int32 i = 0; i < SortedPointIndices.Num() - 1; ++i)
	{
		const int32 P = SortedPointIndices[i];
		const int32 N = SortedPointIndices[i + 1];
		const float LFR0 = PointLengthFromRootAttribute[P];
		const float LFR1 = PointLengthFromRootAttribute[N];

		if (FMath::IsWithinInclusive(SampleLengthFromRoot, LFR0, LFR1)
			|| FMath::IsWithinInclusive(SampleLengthFromRoot, LFR1, LFR0))
		{
			const float Denominator = (LFR1 - LFR0);
			OutAlpha = (FMath::Abs(Denominator) <= KINDA_SMALL_NUMBER)
				? 0.0f
				: ((SampleLengthFromRoot - LFR0) / Denominator);
			OutAlpha = FMath::Clamp(OutAlpha, 0.0f, 1.0f);
			PreviousPointIndex = P;
			NextPointIndex = N;

			return true;
		}
	}

	PreviousPointIndex = SortedPointIndices[0];
	NextPointIndex = SortedPointIndices.Last();
	OutAlpha = (SampleValue < 0.5f)
		? 0.0f
		: 1.0f;

	return true;
}

void FPVGrafter::ComputeRotationAnglesForGraft(const FVector3f& ApicalDirection, const FVector3f& BudDirectionUp, const float AxilAngle,
                                               const float TwistAroundApical, FVector3f& OutUpDirection, FVector3f& OutNormalDirection)
{
	const FVector3f ApicalDirectionNormalized = ApicalDirection.GetSafeNormal();
	if (ApicalDirectionNormalized.IsNearlyZero())
	{
		OutUpDirection = FVector3f(1, 0, 0);
		OutNormalDirection = FVector3f(0, 0, 1);
		return;
	}

	FVector3f BudDirectionNormalized = BudDirectionUp.GetSafeNormal();
	if (BudDirectionNormalized.IsNearlyZero())
	{
		FVector Axis1, Axis2;
		FVector(ApicalDirectionNormalized).FindBestAxisVectors(Axis1, Axis2);
		BudDirectionNormalized = FVector3f(Axis2);
	}

	FVector3f AxilAxis = FVector3f::CrossProduct(BudDirectionNormalized, ApicalDirectionNormalized).GetSafeNormal();
	if (AxilAxis.IsNearlyZero())
	{
		FVector Axis1, Axis2;
		FVector(ApicalDirectionNormalized).FindBestAxisVectors(Axis1, Axis2);
		AxilAxis = FVector3f(Axis2);
	}

	const FQuat4f AxilQuat(AxilAxis, AxilAngle);
	const FVector3f AxilAdjusted = AxilQuat.RotateVector(BudDirectionNormalized);

	const FQuat4f TwistQuat(ApicalDirectionNormalized, TwistAroundApical);

	OutUpDirection = TwistQuat.RotateVector(AxilAdjusted).GetSafeNormal();
	OutNormalDirection = TwistQuat.RotateVector(AxilQuat.RotateVector(ApicalDirectionNormalized)).GetSafeNormal();
}

void FPVGrafter::DistributeGraftWithParametricSettings(FManagedArrayCollection& OutCollection,
                                                       const FManagedArrayCollection& SourceSkeletonCollection,
                                                       TArray<FManagedArrayCollection>& SourceGraftCollections,
                                                       const FParametricSettings::FSpacingSettings& SpacingSettings,
                                                       const FParametricSettings::FAngleSettings& AngleSettings,
                                                       const FParametricSettings::FScaleSettings& ScaleSettings,
                                                       const FMiscSettings& MiscSettings,
                                                       const FPVFoliageDistributionConditions& DistributionConditions)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVGrafter::DistributeGraftWithHormoneBasedSettings);

	FRandomStream RandomStream;
	RandomStream.Initialize(MiscSettings.RandomSeed);

	PV::Facades::FBranchFacade BranchFacadeSourceSkeleton(SourceSkeletonCollection);
	PV::Facades::FPointFacade PointFacadeSourceSkeleton(SourceSkeletonCollection);
	PV::Facades::FPointFacade PointFacadeOut(OutCollection);

	auto PointPlantGradientAttribute = PV::FPointPlantGradientAttribute::GetAttribute(OutCollection);
	auto PointBranchGradientAttribute = PV::FPointBranchGradientAttribute::GetAttribute(OutCollection);
	auto BranchParentNumberAttribute = PV::FBranchParentNumberAttribute::GetAttribute(OutCollection);
	auto BranchChildrenAttribute = PV::FBranchChildrenAttribute::GetAttribute(OutCollection);
	auto BranchNumberAttribute = PV::FBranchNumberAttribute::GetAttribute(OutCollection);
	auto BranchPointsAttribute = PV::FBranchPointsAttribute::GetAttribute(OutCollection);
	auto PointPositionAttribute = PV::FPointPositionAttribute::GetAttribute(OutCollection);
	auto BudDirectionAttribute = PV::FBudDirectionAttribute::GetAttribute(OutCollection);
	
	const int32 NumOfBranches = BranchPointsAttribute.Num();
	check(NumOfBranches > 0);
	if (NumOfBranches == 0)
	{
		return;
	}

	// Only need to do this temporarily since legacy skeleton has inconsistent data in children
	// TODO: Remove this once support for legacy skeletons is droppped
	PV::Facades::FBranchFacade BranchFacadeOut(OutCollection);
	BranchFacadeOut.RecomputeBranchChildren();
	BranchFacadeOut.RecomputeBranchParents();

	PV::AttributesHelper::ComputePointPlantAndBranchGradient(
		{
			PointPlantGradientAttribute,
			PointBranchGradientAttribute,
			BranchPointsAttribute,
			BranchParentNumberAttribute,
			BranchNumberAttribute,
			BranchChildrenAttribute
		});

	FNormalizedPointCaches NormalizedPointCaches;
	FBuildOptions BuildOptions;
	BuildOptions.bComputePScales = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Scale);
	BuildOptions.bComputeLight = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Light);
	BuildOptions.bComputeHealth = DistributionConditions.IsActiveCondition(EFoliageDistributionCondition::Health);

	BuildNormalizedPointCaches(
		SourceSkeletonCollection,
		BuildOptions,
		NormalizedPointCaches);

	// We extract all individual plants from the graft source as separate collections for simplicity
	TArray<FManagedArrayCollection> GraftSourcesExtracted;
	for (auto& Source : SourceGraftCollections)
	{
		GraftSourcesExtracted.Append(ExtractIndividualPlants(Source));
	}

	check(GraftSourcesExtracted.Num() > 0);

	TArray<PV::Facades::FGraftData> CandidateGraftData;
	CandidateGraftData.SetNum(GraftSourcesExtracted.Num());

	for (int32 i = 0; i < GraftSourcesExtracted.Num(); ++i)
	{
		const PV::Facades::FMetaInfoFacade MetaInfoFacade(GraftSourcesExtracted[i]);
		CandidateGraftData[i] = MetaInfoFacade.GetGraftAttributes();
	}

	const TManagedArray<int32>& SourceSkeletonBudNumbers = PointFacadeSourceSkeleton.GetBudNumbersAttribute();
	check(SourceSkeletonBudNumbers.Num() > 0);
	const int32 MaxBudNumber = *Algo::MaxElement(SourceSkeletonBudNumbers.GetConstArray());
	int32 CurrentBudNumber = MaxBudNumber + 1;

	auto PointLengthFromRootAttribute = PV::FPointLengthFromRootAttribute::GetAttribute(OutCollection);

	TMap<int32, float> BranchIndicesToBranchLengths = ComputeBranchLengths(PointLengthFromRootAttribute, BranchPointsAttribute);
	float MaxBranchLength = -1.0f;
	float AverageBranchLength = 0.0f;
	for (const auto IndexLengthPair : BranchIndicesToBranchLengths)
	{
		const float BranchLength = IndexLengthPair.Value;
		MaxBranchLength = FMath::Max(BranchLength, MaxBranchLength);
		AverageBranchLength = AverageBranchLength + BranchLength;
	}
	
	check(MaxBranchLength > KINDA_SMALL_NUMBER);
	if (MaxBranchLength < KINDA_SMALL_NUMBER)
	{
		return;
	}

	AverageBranchLength = AverageBranchLength / BranchIndicesToBranchLengths.Num();
	AverageBranchLength = FMath::Lerp(AverageBranchLength, MaxBranchLength, 0.33f);

	auto IsValidCandidate = [&](int32 CandidateIndex) -> bool
		{
			return CandidateGraftData.IsValidIndex(CandidateIndex);
		};

	auto GetCandidateValue = [CandidateGraftData](int32 CandidateIndex, EFoliageDistributionCondition Condition) -> float
		{
			const auto& [Light, UpAlignment, Health, bTip] = CandidateGraftData[CandidateIndex];

			switch (Condition)
			{
			case EFoliageDistributionCondition::Light:
				return Light;
			case EFoliageDistributionCondition::UpAlignment:
				return UpAlignment;
			case EFoliageDistributionCondition::Health:
				return Health;
			case EFoliageDistributionCondition::Tip:
				return bTip
					? 1.0f
					: 0.0f;
			case EFoliageDistributionCondition::Scale:
				return 0.0f;

			default:
				return 0.0f;
			}
		};

	for (int32 BranchIndex = 0; BranchIndex < NumOfBranches; BranchIndex++)
	{
		// Check generation limit
		const TArray<int32>& BranchParents = BranchFacadeOut.GetParents(BranchIndex);
		if (SpacingSettings.LimitStartGeneration && BranchParents.Num() < SpacingSettings.StartGeneration)
		{
			continue;
		}

		if (SpacingSettings.LimitEndGeneration && BranchParents.Num() > SpacingSettings.EndGeneration)
		{
			continue;
		}

		const float LengthRatio = BranchIndicesToBranchLengths[BranchIndex] / MaxBranchLength;
		int32 LoopNumber = SpacingSettings.BranchDensity;
		if (SpacingSettings.SpacingBasis == FParametricSettings::EDistributionBasis::Branch)
		{
			LoopNumber = static_cast<int32>(LoopNumber * LengthRatio);
		}
		else if (SpacingSettings.SpacingBasis == FParametricSettings::EDistributionBasis::Plant)
		{
			LoopNumber = static_cast<int32>(LoopNumber * (AverageBranchLength / MaxBranchLength));
		}

		LoopNumber = FMath::Max(LoopNumber, 1);

		const TArray<int32>& BranchPoints = BranchPointsAttribute[BranchIndex];

		if (BranchPoints.Num() < 2)
		{
			continue;
		}

		TArray<int32> SortedPointIndices = BranchPoints;
		SortedPointIndices.Sort([PointLengthFromRootAttribute](const int32& A, const int32& B)
			{
				return PointLengthFromRootAttribute[A] < PointLengthFromRootAttribute[B];
			});

		const int32 FirstPointIndex = SortedPointIndices[0];
		const int32 TipPointIndex = SortedPointIndices.Last();
		const float PlantGradientAtRoot = 1.0f - PointPlantGradientAttribute[FirstPointIndex];
		const float LFRofRoot = PointLengthFromRootAttribute[FirstPointIndex];
		const float LFRofTip = PointLengthFromRootAttribute[TipPointIndex];

		for (int32 j = 0; j < LoopNumber; j++)
		{
			float BaseValue = static_cast<float>(j) / FMath::Max(LoopNumber - 1, 1);
			float PlantGradient;
			float BranchGradient = 0.0f;
			float AttachmentPointLengthFromRoot = 0.0f;
			FVector3f Pos(0.0f, 0.0f, 0.0f);
			int32 PointIndexA = INDEX_NONE;
			int32 PointIndexB = INDEX_NONE;
			float PointAlpha = 0.0f;

			if (SpacingSettings.SpacingBasis == FParametricSettings::EDistributionBasis::Plant)
			{
				PlantGradient = BaseValue;
				PlantGradient = SpacingSettings.SpacingRamp->GetRichCurveConst()->Eval(PlantGradient);
				PlantGradient = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, 1.0f),
					FVector2f(SpacingSettings.RelativeStart, SpacingSettings.RelativeEnd),
					PlantGradient);
				if (PlantGradient < PlantGradientAtRoot)
				{
					continue;
				}

				Pos = SampleVectorByFloat(PlantGradient, SortedPointIndices, PointPlantGradientAttribute, PointPositionAttribute);
				AttachmentPointLengthFromRoot = SampleFloatByFloat(PlantGradient, SortedPointIndices, PointPlantGradientAttribute,
					PointLengthFromRootAttribute);
				BranchGradient = FMath::GetMappedRangeValueClamped(
					FVector2f(LFRofRoot, LFRofTip),
					FVector2f(0.0f, 1.0f),
					AttachmentPointLengthFromRoot);

				FindPointByNormalizedLengthFromRoot(BranchGradient, SortedPointIndices, PointLengthFromRootAttribute, LFRofRoot, LFRofTip,
					PointIndexA,
					PointIndexB, PointAlpha);
			}
			else // SpacingBasis is Branch
			{
				BranchGradient = SpacingSettings.SpacingRamp->GetRichCurveConst()->Eval(BaseValue);
				BranchGradient = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, 1.0f),
					FVector2f(SpacingSettings.RelativeStart, SpacingSettings.RelativeEnd),
					BranchGradient);

				if (SpacingSettings.BranchDensity == 1)
				{
					BranchGradient = SpacingSettings.RelativeEnd;
					BaseValue = 1.0f;
				}

				if (!FindPointByNormalizedLengthFromRoot(BranchGradient, SortedPointIndices, PointLengthFromRootAttribute, LFRofRoot, LFRofTip,
					PointIndexA, PointIndexB, PointAlpha))
				{
					continue;
				}

				const FVector3f P0 = PointPositionAttribute[PointIndexA];
				const FVector3f P1 = PointPositionAttribute[PointIndexB];
				Pos = FMath::Lerp(P0, P1, PointAlpha);

				AttachmentPointLengthFromRoot = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, 1.0f),
					FVector2f(LFRofRoot, LFRofTip),
					BranchGradient);
			}

			const float PlantGradient0 = 1.0f - PointPlantGradientAttribute[PointIndexA];
			const float PlantGradient1 = 1.0f - PointPlantGradientAttribute[PointIndexB];
			PlantGradient = FMath::Lerp(PlantGradient0, PlantGradient1, PointAlpha);

			const float ScaleRampLookUp =
				(ScaleSettings.ScaleRampBasis == FParametricSettings::EDistributionBasis::Branch)
				? BranchGradient
				: PlantGradient;

			float ScaleRampValue = ScaleSettings.ScaleRamp->GetRichCurveConst()->Eval(ScaleRampLookUp);

			if (ScaleSettings.ScaleRampBasis == FParametricSettings::EDistributionBasis::Branch)
			{
				ScaleRampValue = FMath::GetMappedRangeValueClamped(
					FVector2f(0.0f, 1.0f),
					FVector2f(0.0f, LengthRatio),
					ScaleRampValue);
			}

			const float RandomScaleFactor = RandomStream.FRandRange(
				ScaleSettings.RandomizeScaleAngleMinimum,
				ScaleSettings.RandomizeScaleAngleMaximum);

			const float Scale = ScaleRampValue * RandomScaleFactor * ScaleSettings.BaseScale;

			const FVector3f BudDirectionApicalA = BudDirectionAttribute[PointIndexA].Apical;
			const FVector3f BudDirectionApicalB = BudDirectionAttribute[PointIndexB].Apical;
			const FVector3f BudDirectionUpA = BudDirectionAttribute[PointIndexA].UpVector;
			const FVector3f BudDirectionUpB = BudDirectionAttribute[PointIndexB].UpVector;

			const FVector3f ApicalDirection = FMath::Lerp(BudDirectionApicalA, BudDirectionApicalB, PointAlpha);
			const FVector3f BudDirectionUp = FMath::Lerp(BudDirectionUpA, BudDirectionUpB, PointAlpha);

			const float AxilRampValue = AngleSettings.AxilAngleRamp->GetRichCurveConst()->Eval(BaseValue);
			float AxilAngleInDegrees = AngleSettings.AxilAngle * AxilRampValue;

			AxilAngleInDegrees += RandomStream.FRandRange(AngleSettings.RandomizeAxilAngleMinimum, AngleSettings.RandomizeAxilAngleMaximum);
			AxilAngleInDegrees = FMath::Clamp(AxilAngleInDegrees, -90.0f, 90.0f);

			const float Twist = FMath::DegreesToRadians(AngleSettings.Rotation) * static_cast<float>(j);

			FVector3f UpDirection, NormalDirection;
			ComputeRotationAnglesForGraft(
				ApicalDirection,
				BudDirectionUp,
				FMath::DegreesToRadians(AxilAngleInDegrees),
				Twist,
				UpDirection,
				NormalDirection);

			const bool bIsTipInstance =
				FMath::IsNearlyEqual(AttachmentPointLengthFromRoot, LFRofTip, 0.001f) &&
				(BranchGradient >= 0.999f || FMath::IsNearlyEqual(BranchGradient, SpacingSettings.RelativeEnd, 0.001f));

			int32 AttachmentPointIndex = INDEX_NONE;
			if (bIsTipInstance)
			{
				AttachmentPointIndex = TipPointIndex;

				const int32 SecondToLastPointIndex = SortedPointIndices[SortedPointIndices.Num() - 2];
				const FVector3f TipPosition = PointPositionAttribute[TipPointIndex];
				const FVector3f SecondToLastPointPosition = PointPositionAttribute[SecondToLastPointIndex];
				FVector3f TipTangent = (TipPosition - SecondToLastPointPosition).GetSafeNormal();
				if (TipTangent.IsNearlyZero())
				{
					TipTangent = ApicalDirection.GetSafeNormal();
				}

				const FVector3f OldUp = UpDirection.GetSafeNormal();
				FQuat4f AlignQuat = FQuat4f::FindBetweenNormals(OldUp, TipTangent);

				UpDirection = TipTangent;
				NormalDirection = AlignQuat.RotateVector(NormalDirection).GetSafeNormal();

				if (FMath::Abs(FVector3f::DotProduct(UpDirection, NormalDirection)) > 0.999f)
				{
					FVector Axis1, Axis2;
					FVector(UpDirection).FindBestAxisVectors(Axis1, Axis2);
					NormalDirection = FVector3f(Axis1);
				}
			}
			else
			{
				AttachmentPointIndex = PV::Utilities::AddInterpolatedPointToCollection(
					OutCollection,
					PointIndexA,
					PointIndexB,
					PointAlpha,
					CurrentBudNumber,
					CurrentBudNumber);

				CurrentBudNumber++;
			}

			FPVGraftAttributes Attributes
			{
				.BranchIndex = BranchIndex,
				.PointIndex = AttachmentPointIndex,
				.AttachmentPoint = Pos,
				.UpVector = UpDirection,
				.NormalVector = NormalDirection,
				.Scale = Scale,
				.LengthFromRoot = AttachmentPointLengthFromRoot,
				.bIsTipInstance = bIsTipInstance
			};

			ConditionPicker::FPointConditionSample Sample;
			Sample.UpAlignment = UpAlignmentNormalized(ApicalDirection);
			Sample.Tip = Tip(bIsTipInstance);

			if (PointIndexA != INDEX_NONE && PointIndexB != INDEX_NONE)
			{
				Sample.Light = FMath::Lerp(NormalizedPointCaches.Light[PointIndexA], NormalizedPointCaches.Light[PointIndexB], PointAlpha);
				Sample.Health = FMath::Lerp(NormalizedPointCaches.Health[PointIndexA], NormalizedPointCaches.Health[PointIndexB], PointAlpha);
				Sample.Scale = FMath::Lerp(NormalizedPointCaches.PScales[PointIndexA], NormalizedPointCaches.PScales[PointIndexB], PointAlpha);
			}
			else
			{
				Sample.Light = 0.0f;
				Sample.Health = 0.0f;
				Sample.Scale = 0.0f;
			}

			check(GraftSourcesExtracted.Num() > 0);

			const int32 PickedCandidateIndex = ConditionPicker::PickCandidateIndex(
				GraftSourcesExtracted.Num(),
				DistributionConditions,
				Sample,
				RandomStream,
				GetCandidateValue,
				IsValidCandidate);

			if (PickedCandidateIndex == INDEX_NONE)
			{
				continue;
			}

			const FManagedArrayCollection& PickedSourceGraft = GraftSourcesExtracted[PickedCandidateIndex];

			SetGraft(OutCollection, SourceSkeletonCollection, PickedSourceGraft, Attributes);
		}
	}
}
