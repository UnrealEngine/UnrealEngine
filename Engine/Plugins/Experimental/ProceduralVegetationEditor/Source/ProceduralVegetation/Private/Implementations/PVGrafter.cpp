// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrafter.h"

#include "ProceduralVegetationModule.h"
#include "Utils/PVFloatRamp.h"
#include "Algo/RandomShuffle.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVBudVectorsFacade.h"
#include "Facades/PVPointFacade.h"
#include "Helpers/PVAttributesHelper.h"
#include "Helpers/PVFoliageJSONHelper.h"


template <typename T>
static FORCEINLINE T LerpValue(const T& A, const T& B, float Alpha)
{
	if constexpr (TIsIntegral<T>::Value)
	{
		const float Val = FMath::Lerp(static_cast<float>(A), static_cast<float>(B), Alpha);
		return static_cast<T>(FMath::RoundToInt(Val));
	}
	else
	{
		return FMath::Lerp(A, B, Alpha);
	}
}

template <typename T>
TArray<T> FPVGrafter::LerpArrayElements(const TArray<T>& InArray1, const TArray<T>& InArray2, const float Alpha)
{
	check(InArray1.Num() == InArray2.Num());
	TArray<T> OutArray;
	OutArray.SetNumUninitialized(InArray1.Num());

	for (int32 i = 0; i < InArray1.Num(); i++)
	{
		OutArray[i] = LerpValue(InArray1[i], InArray2[i], Alpha);
	}

	return OutArray;
}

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

int32 FPVGrafter::AddPointToCollection(FManagedArrayCollection& OutCollection, const int32 CurrentPointIndex, const int32 NextPointIndex,
                                       const float Alpha, const int32 BudNumber)
{
	PV::Facades::FPointFacade PointFacade(OutCollection);

	const FVector3f CurrentPointPosition = PointFacade.GetPosition(CurrentPointIndex);
	const FVector3f NextPointPosition = PointFacade.GetPosition(NextPointIndex);
	const FVector3f Position = FMath::Lerp(CurrentPointPosition, NextPointPosition, Alpha);

	const float CurrentPointLengthFromRoot = PointFacade.GetLengthFromRoot(CurrentPointIndex);
	const float NextPointLengthFromRoot = PointFacade.GetLengthFromRoot(NextPointIndex);
	const float LengthFromRoot = FMath::Lerp(CurrentPointLengthFromRoot, NextPointLengthFromRoot, Alpha);

	const float CurrentPointScale = PointFacade.GetPointScale(CurrentPointIndex);
	const float NextPointScale = PointFacade.GetPointScale(NextPointIndex);
	const float PointScale = FMath::Lerp(CurrentPointScale, NextPointScale, Alpha);

	const float CurrentPointLengthFromSeed = PointFacade.GetLengthFromSeed(CurrentPointIndex);
	const float NextPointLengthFromSeed = PointFacade.GetLengthFromSeed(NextPointIndex);
	const float LengthFromSeed = FMath::Lerp(CurrentPointLengthFromSeed, NextPointLengthFromSeed, Alpha);

	const TArray<float>& CurrentPointBudLightDetected = PointFacade.GetBudLightDetected(CurrentPointIndex);
	const TArray<float>& NextPointBudLightDetected = PointFacade.GetBudLightDetected(NextPointIndex);
	const TArray<float> BudLightDetected = LerpArrayElements(CurrentPointBudLightDetected, NextPointBudLightDetected, Alpha);

	const TArray<int>& CurrentPointBudDevelopment = PointFacade.GetBudDevelopment(CurrentPointIndex);
	const TArray<int>& NextPointBudDevelopment = PointFacade.GetBudDevelopment(NextPointIndex);
	const TArray<int> BudDevelopment = LerpArrayElements(CurrentPointBudDevelopment, NextPointBudDevelopment, Alpha);

	const TArray<float>& CurrentPointBudLateralMeristem = PointFacade.GetBudLateralMeristem(CurrentPointIndex);
	const TArray<float>& NextPointBudLateralMeristem = PointFacade.GetBudLateralMeristem(NextPointIndex);
	const TArray<float> BudLateralMeristem = LerpArrayElements(CurrentPointBudLateralMeristem, NextPointBudLateralMeristem, Alpha);

	const TArray<float>& CurrentPointBudHormoneLevels = PointFacade.GetBudHormoneLevels(CurrentPointIndex);
	const TArray<float>& NextPointBudHormoneLevels = PointFacade.GetBudHormoneLevels(NextPointIndex);
	const TArray<float> BudHormoneLevels = LerpArrayElements(CurrentPointBudHormoneLevels, NextPointBudHormoneLevels, Alpha);

	const TArray<FVector3f>& CurrentPointBudDirections = PointFacade.GetBudDirection(CurrentPointIndex);
	const TArray<FVector3f>& NextPointBudDirections = PointFacade.GetBudDirection(NextPointIndex);
	const TArray<FVector3f> BudDirections = LerpArrayElements(CurrentPointBudDirections, NextPointBudDirections, Alpha);

	TArray<int> CurrentPointBudStatus;
	PointFacade.GetBudStatus(CurrentPointIndex, CurrentPointBudStatus);
	TArray<int> NextPointBudStatus;
	PointFacade.GetBudStatus(NextPointIndex, NextPointBudStatus);
	TArray<int> BudStatus;
	BudStatus.SetNum(CurrentPointBudStatus.Num());

	check(BudStatus.Num() == 10);

	// 0_ApicalMeristem
	BudStatus[0] = 0;
	// 1_Codominant
	BudStatus[1] = 0;
	// 2_Axillary
	BudStatus[2] = 1;
	// 3_Seed
	BudStatus[3] = 0;
	// 4_Dormant
	BudStatus[4] = 0;
	// 5_Triggered
	BudStatus[5] = 1;
	// 6_NumTriggered
	BudStatus[6] = 1;
	// 7_Inactive
	BudStatus[7] = 0;
	// 8_BrokenTip
	BudStatus[8] = 0;
	// 9_Broken
	BudStatus[9] = 0;

	const int32 NewIndex = PointFacade.AddElements(1);
	PointFacade.SetPosition(NewIndex, Position);
	PointFacade.SetLengthFromRoot(NewIndex, LengthFromRoot);
	PointFacade.SetPointScale(NewIndex, PointScale);
	PointFacade.SetLengthFromSeed(NewIndex, LengthFromSeed);
	PointFacade.SetBudLightDetected(NewIndex, BudLightDetected);
	PointFacade.SetBudDevelopment(NewIndex, BudDevelopment);
	PointFacade.SetBudLateralMeristem(NewIndex, BudLateralMeristem);
	PointFacade.SetBudNumber(NewIndex, BudNumber);
	PointFacade.SetBudHormoneLevels(NewIndex, BudHormoneLevels);
	PointFacade.SetBudDirections(NewIndex, BudDirections);
	PointFacade.SetBudStatus(NewIndex, BudStatus);

	return NewIndex;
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

void FPVGrafter::RecomputeBranchChildren(
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchChildrenAttributeView BranchChildrenAttribute)
{
	const int32 NumberOfElements = BranchParentNumberAttribute.Num();
	TMap<int32, TArray<int32>> BranchNumbersToBranchChildren;
	BranchNumbersToBranchChildren.Reserve(NumberOfElements);

	for (int32 i = 0; i < NumberOfElements; i++)
	{
		const int32 BranchNumber = BranchNumberAttribute[i];
		const int32 BranchParentNumber = BranchParentNumberAttribute[i];

		if (BranchParentNumber != 0)
		[[likely]]
		{
			BranchNumbersToBranchChildren.FindOrAdd(BranchParentNumber).Add(BranchNumber);
		}
	}

	for (int32 i = 0; i < NumberOfElements; i++)
	{
		const int32 BranchNumber = BranchNumberAttribute[i];
		BranchChildrenAttribute[i] = BranchNumbersToBranchChildren.Contains(BranchNumber)
			? BranchNumbersToBranchChildren[BranchNumber]
			: TArray<int32>();
	}
}

void FPVGrafter::ComputeBranchGradientAttribute(
	PV::FPointBranchGradientAttributeView PointBranchGradientAttribute,
	PV::FBranchParentNumberAttributeConstView BranchParentNumberAttribute,
	PV::FBranchChildrenAttributeConstView BranchChildrenAttribute,
	PV::FBranchNumberAttributeConstView BranchNumberAttribute,
	PV::FBranchPointsAttributeConstView BranchPointsAttribute)
{
	using namespace PV::AttributesHelper;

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

void FPVGrafter::DistributeGraft(FManagedArrayCollection& OutCollection, const FManagedArrayCollection& SourceSkeletonCollection,
                                 FManagedArrayCollection& SourceGraftCollection, const FDistributionSettings& DistributionSettings,
                                 const FScaleSettings& ScaleSettings, const FVectorSettings& VectorSettings, const FMiscSettings& MiscSettings)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PVGrafter::DistributeGraft);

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
	RecomputeBranchChildren(BranchNumberAttribute, BranchParentNumberAttribute, BranchChildrenAttribute);

	ComputeBranchGradientAttribute(
		PointBranchGradientAttribute,
		BranchParentNumberAttribute,
		BranchChildrenAttribute,
		BranchNumberAttribute,
		BranchPointsAttribute);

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

	const int32 NumBranches = BranchFacadeSourceSkeleton.GetElementCount();
	const TManagedArray<int32>& SourceSkeletonBudNumbers = PointFacadeSourceSkeleton.GetBudNumbersAttribute();

	check(SourceSkeletonBudNumbers.Num() > 0);
	const int32 MaxBudNumber = *Algo::MaxElement(SourceSkeletonBudNumbers.GetConstArray());
	int32 CurrentBudNumber = MaxBudNumber + 1;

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
		const TArray<int32>& BranchPoints = BranchFacadeSourceSkeleton.GetPoints(BranchIndex);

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
						IndexAdded = AddPointToCollection(OutCollection, CurrentPointIndex, NextPointIndex, DistanceAlpha, CurrentBudNumber);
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

			SetGraft(OutCollection, SourceSkeletonCollection, SourceGraftCollection, Attributes);
		}
	}
}
