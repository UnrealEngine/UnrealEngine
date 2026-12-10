// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityFrameCache.h"

#include "Algo/BinarySearch.h"

namespace UE::AnimParity::Editor
{

void FAnimParityFrameCache::Enumerate(
	TConstArrayView<FAnimParityFrameMarker> InMarkers,
	double InStartTime,
	double InEndTime,
	double InSettledTime,
	FReadMarkerPose InReadPose,
	FFindMeshParents InFindParents,
	TFunctionRef<void(const FAnimParityFrameResult&)> InCallback)
{
	int32 MarkerIndex = Results.Num();
	for (; MarkerIndex < InMarkers.Num(); ++MarkerIndex)
	{
		const FAnimParityFrameMarker& Marker = InMarkers[MarkerIndex];
		if (Marker.ProfileTime > InEndTime || Marker.ProfileTime > InSettledTime)
		{
			break;
		}
		Results.Add(Measure(Marker, CachedRoots, InReadPose, InFindParents));
	}

	const int32 FirstIndex = Algo::LowerBoundBy(Results, InStartTime, [](const FAnimParityFrameResult& InResult) { return InResult.Marker.ProfileTime; });
	for (int32 ResultIndex = FirstIndex; ResultIndex < Results.Num() && Results[ResultIndex].Marker.ProfileTime <= InEndTime; ++ResultIndex)
	{
		InCallback(Results[ResultIndex]);
	}

	FRoots SettlingRoots = CachedRoots;
	for (; MarkerIndex < InMarkers.Num() && InMarkers[MarkerIndex].ProfileTime <= InEndTime; ++MarkerIndex)
	{
		const FAnimParityFrameResult Result = Measure(InMarkers[MarkerIndex], SettlingRoots, InReadPose, InFindParents);
		if (Result.Marker.ProfileTime >= InStartTime)
		{
			InCallback(Result);
		}
	}
}

int32 FAnimParityFrameCache::GetNumCached() const
{
	return Results.Num();
}

FAnimParityFrameResult FAnimParityFrameCache::Measure(const FAnimParityFrameMarker& InMarker, FRoots& InOutRoots, FReadMarkerPose InReadPose, FFindMeshParents InFindParents)
{
	FAnimParityFrameResult Result;
	Result.Marker = InMarker;

	uint64 CandidateMeshId = 0;
	TArray<FTransform> BaselinePose;
	TArray<FTransform> CandidatePose;
	Result.bPaired = InReadPose(InMarker.BaselineComponentId, InMarker, Result.BaselineMeshId, BaselinePose)
		&& InReadPose(InMarker.CandidateComponentId, InMarker, CandidateMeshId, CandidatePose)
		&& Result.BaselineMeshId == CandidateMeshId
		&& !BaselinePose.IsEmpty()
		&& !CandidatePose.IsEmpty();

	bool bMeasured = false;
	if (Result.bPaired)
	{
		ComparePoses(BaselinePose, CandidatePose, InFindParents(Result.BaselineMeshId), Result.Pose);
		bMeasured = !Result.Pose.bHasNaN;
	}

	if (bMeasured)
	{
		if (InOutRoots.bValid)
		{
			CompareRootDelta(InOutRoots.Baseline, BaselinePose[0], InOutRoots.Candidate, CandidatePose[0], Result.Pose);
		}
		InOutRoots.Baseline = BaselinePose[0];
		InOutRoots.Candidate = CandidatePose[0];
	}
	InOutRoots.bValid = bMeasured;

	return Result;
}

} // namespace UE::AnimParity::Editor
