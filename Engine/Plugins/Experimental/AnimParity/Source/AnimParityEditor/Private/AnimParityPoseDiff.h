// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Transform.h"

namespace UE::AnimParity
{

/** Distance from each bone to the marker points placed along its axes. */
inline constexpr float MarkerDistanceCm = 10.0f;

/** A bone counts as a place where the difference starts when its local error passes both of these. */
inline constexpr float MatchToleranceCm = 0.5f;
inline constexpr float SourceBoneShareOfMaxLocal = 0.25f;

/**
 * How far one bone of the Candidate is from the same bone of the Baseline. Component space errors carry down to every
 * child; local errors measure the bone against its own parent, so they are large where a difference starts.
 */
struct FBoneDivergence
{
	float RotationErrorDegrees = 0.0f;
	float TranslationErrorCm = 0.0f;

	/** Largest distance between matching markers placed along the bone's axes. Rotation and translation in one number. */
	float MarkerErrorCm = 0.0f;

	/** Measured against each side's own parent. Zero when parents are unknown. */
	float LocalRotationErrorDegrees = 0.0f;
	float LocalTranslationErrorCm = 0.0f;
	float LocalMarkerErrorCm = 0.0f;

	/** Measured against each side's own root bone, which leaves root placement out. */
	float RootRelativeMarkerErrorCm = 0.0f;
};

/** Divergence of a whole Candidate pose from the Baseline pose on the same frame. */
struct FPoseDivergence
{
	/** Set when either pose holds a NaN transform. The frame is left unmeasured, with no bones. */
	bool bHasNaN = false;

	TArray<FBoneDivergence> Bones;

	float MeanMarkerErrorCm = 0.0f;
	float MaxMarkerErrorCm = 0.0f;
	int32 WorstMarkerBone = INDEX_NONE;

	float MaxRotationErrorDegrees = 0.0f;
	int32 WorstRotationBone = INDEX_NONE;

	/** Set when the bone parents were known and each parent precedes its child, so the local errors are filled. */
	bool bHasLocalSpace = false;
	float MaxLocalMarkerErrorCm = 0.0f;
	int32 WorstLocalMarkerBone = INDEX_NONE;

	float MaxRootRelativeMarkerErrorCm = 0.0f;

	/** How far apart the two root bones are, in component space. */
	float RootOffsetTranslationCm = 0.0f;
	float RootOffsetRotationDegrees = 0.0f;

	/** Set once CompareRootDelta has filled the root delta errors. */
	bool bHasRootDelta = false;

	/** Difference between how far each side's root bone moved since the previous measured frame. */
	float RootDeltaTranslationErrorCm = 0.0f;
	float RootDeltaRotationErrorDegrees = 0.0f;

	/** Set when the two poses have different bone counts. Only the shared leading bones are compared. */
	bool bBoneCountMismatch = false;
};

/** Measures one bone. Both transforms are in the same space. */
FBoneDivergence CompareBone(const FTransform& InBaseline, const FTransform& InCandidate);

/** Measures two component-space poses. The local errors are filled when InParentIndices covers every compared bone. */
void ComparePoses(TConstArrayView<FTransform> InBaseline, TConstArrayView<FTransform> InCandidate, TConstArrayView<int32> InParentIndices, FPoseDivergence& OutDivergence);

/** Fills the root delta errors from each side's root bone on the previous and current measured frames. */
void CompareRootDelta(
	const FTransform& InPreviousBaselineRoot,
	const FTransform& InBaselineRoot,
	const FTransform& InPreviousCandidateRoot,
	const FTransform& InCandidateRoot,
	FPoseDivergence& InOutDivergence);

/** Bones where the difference starts, worst first. Empty when the frame has no local errors. */
void FindSourceBones(const FPoseDivergence& InDivergence, TArray<int32>& OutBones);

} // namespace UE::AnimParity
