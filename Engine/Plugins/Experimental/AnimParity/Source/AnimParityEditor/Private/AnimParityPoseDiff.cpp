// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityPoseDiff.h"

#include "Math/UnrealMathUtility.h"

namespace UE::AnimParity
{

FBoneDivergence CompareBone(const FTransform& InBaseline, const FTransform& InCandidate)
{
	FBoneDivergence Divergence;
	Divergence.RotationErrorDegrees = static_cast<float>(FMath::RadiansToDegrees(InBaseline.GetRotation().AngularDistance(InCandidate.GetRotation())));
	Divergence.TranslationErrorCm = static_cast<float>(FVector::Dist(InBaseline.GetTranslation(), InCandidate.GetTranslation()));

	const FVector MarkerOffsets[] =
	{
		FVector(MarkerDistanceCm, 0.0, 0.0),
		FVector(0.0, MarkerDistanceCm, 0.0),
		FVector(0.0, 0.0, MarkerDistanceCm),
	};
	for (const FVector& MarkerOffset : MarkerOffsets)
	{
		const double MarkerError = FVector::Dist(InBaseline.TransformPosition(MarkerOffset), InCandidate.TransformPosition(MarkerOffset));
		Divergence.MarkerErrorCm = FMath::Max(Divergence.MarkerErrorCm, static_cast<float>(MarkerError));
	}

	return Divergence;
}

void ComparePoses(TConstArrayView<FTransform> InBaseline, TConstArrayView<FTransform> InCandidate, TConstArrayView<int32> InParentIndices, FPoseDivergence& OutDivergence)
{
	OutDivergence = FPoseDivergence();
	OutDivergence.bBoneCountMismatch = InBaseline.Num() != InCandidate.Num();

	const int32 BoneCount = FMath::Min(InBaseline.Num(), InCandidate.Num());
	for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
	{
		if (InBaseline[BoneIndex].ContainsNaN() || InCandidate[BoneIndex].ContainsNaN())
		{
			OutDivergence.bHasNaN = true;
			return;
		}
	}

	OutDivergence.Bones.SetNum(BoneCount);
	if (BoneCount == 0)
	{
		return;
	}

	OutDivergence.bHasLocalSpace = InParentIndices.Num() >= BoneCount;
	for (int32 BoneIndex = 0; OutDivergence.bHasLocalSpace && BoneIndex < BoneCount; ++BoneIndex)
	{
		const int32 ParentIndex = InParentIndices[BoneIndex];
		OutDivergence.bHasLocalSpace = ParentIndex == INDEX_NONE || (ParentIndex >= 0 && ParentIndex < BoneIndex);
	}

	const FTransform& BaselineRoot = InBaseline[0];
	const FTransform& CandidateRoot = InCandidate[0];

	double MarkerErrorSum = 0.0;
	for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
	{
		FBoneDivergence& Bone = OutDivergence.Bones[BoneIndex];
		Bone = CompareBone(InBaseline[BoneIndex], InCandidate[BoneIndex]);
		Bone.RootRelativeMarkerErrorCm = CompareBone(
			InBaseline[BoneIndex].GetRelativeTransform(BaselineRoot),
			InCandidate[BoneIndex].GetRelativeTransform(CandidateRoot)).MarkerErrorCm;

		if (OutDivergence.bHasLocalSpace)
		{
			const int32 ParentIndex = InParentIndices[BoneIndex];
			const FBoneDivergence Local = ParentIndex == INDEX_NONE
				? Bone
				: CompareBone(
					InBaseline[BoneIndex].GetRelativeTransform(InBaseline[ParentIndex]),
					InCandidate[BoneIndex].GetRelativeTransform(InCandidate[ParentIndex]));
			Bone.LocalRotationErrorDegrees = Local.RotationErrorDegrees;
			Bone.LocalTranslationErrorCm = Local.TranslationErrorCm;
			Bone.LocalMarkerErrorCm = Local.MarkerErrorCm;
		}

		MarkerErrorSum += Bone.MarkerErrorCm;
		if (Bone.MarkerErrorCm > OutDivergence.MaxMarkerErrorCm)
		{
			OutDivergence.MaxMarkerErrorCm = Bone.MarkerErrorCm;
			OutDivergence.WorstMarkerBone = BoneIndex;
		}
		if (Bone.RotationErrorDegrees > OutDivergence.MaxRotationErrorDegrees)
		{
			OutDivergence.MaxRotationErrorDegrees = Bone.RotationErrorDegrees;
			OutDivergence.WorstRotationBone = BoneIndex;
		}
		if (Bone.LocalMarkerErrorCm > OutDivergence.MaxLocalMarkerErrorCm)
		{
			OutDivergence.MaxLocalMarkerErrorCm = Bone.LocalMarkerErrorCm;
			OutDivergence.WorstLocalMarkerBone = BoneIndex;
		}
		OutDivergence.MaxRootRelativeMarkerErrorCm = FMath::Max(OutDivergence.MaxRootRelativeMarkerErrorCm, Bone.RootRelativeMarkerErrorCm);
	}

	OutDivergence.MeanMarkerErrorCm = static_cast<float>(MarkerErrorSum / BoneCount);
	OutDivergence.RootOffsetTranslationCm = OutDivergence.Bones[0].TranslationErrorCm;
	OutDivergence.RootOffsetRotationDegrees = OutDivergence.Bones[0].RotationErrorDegrees;
}

void CompareRootDelta(
	const FTransform& InPreviousBaselineRoot,
	const FTransform& InBaselineRoot,
	const FTransform& InPreviousCandidateRoot,
	const FTransform& InCandidateRoot,
	FPoseDivergence& InOutDivergence)
{
	const FTransform BaselineDelta = InBaselineRoot.GetRelativeTransform(InPreviousBaselineRoot);
	const FTransform CandidateDelta = InCandidateRoot.GetRelativeTransform(InPreviousCandidateRoot);

	InOutDivergence.bHasRootDelta = true;
	InOutDivergence.RootDeltaTranslationErrorCm = static_cast<float>(FVector::Dist(BaselineDelta.GetTranslation(), CandidateDelta.GetTranslation()));
	InOutDivergence.RootDeltaRotationErrorDegrees = static_cast<float>(FMath::RadiansToDegrees(BaselineDelta.GetRotation().AngularDistance(CandidateDelta.GetRotation())));
}

void FindSourceBones(const FPoseDivergence& InDivergence, TArray<int32>& OutBones)
{
	OutBones.Reset();
	if (!InDivergence.bHasLocalSpace)
	{
		return;
	}

	const float Threshold = FMath::Max(MatchToleranceCm, InDivergence.MaxLocalMarkerErrorCm * SourceBoneShareOfMaxLocal);
	for (int32 BoneIndex = 0; BoneIndex < InDivergence.Bones.Num(); ++BoneIndex)
	{
		if (InDivergence.Bones[BoneIndex].LocalMarkerErrorCm >= Threshold)
		{
			OutBones.Add(BoneIndex);
		}
	}

	OutBones.Sort([&InDivergence](int32 InA, int32 InB)
	{
		return InDivergence.Bones[InA].LocalMarkerErrorCm > InDivergence.Bones[InB].LocalMarkerErrorCm;
	});
}

} // namespace UE::AnimParity
