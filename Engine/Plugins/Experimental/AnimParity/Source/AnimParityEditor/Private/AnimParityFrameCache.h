// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityPoseDiff.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Transform.h"
#include "Templates/Function.h"

/** One traced frame of a comparison. */
struct FAnimParityFrameMarker
{
	/** Trace time, the clock the pose timelines are keyed on. */
	double ProfileTime = 0.0;

	/** World time, the clock the Rewind Debugger timeline shows. */
	double RecordingTime = 0.0;

	uint64 BaselineComponentId = 0;
	uint64 CandidateComponentId = 0;
	uint16 FrameCounter = 0;
	uint16 BaselineLod = 0;
	uint16 CandidateLod = 0;
};

/** A frame marker with the two poses it paired and how far apart they are. */
struct FAnimParityFrameResult
{
	FAnimParityFrameMarker Marker;

	/** Set when both meshes traced a pose of the same mesh asset on the marker's frame. */
	bool bPaired = false;

	uint64 BaselineMeshId = 0;
	UE::AnimParity::FPoseDivergence Pose;
};

namespace UE::AnimParity::Editor
{

/** Reads one side's final pose on a marker's frame: its mesh asset id and its component-space transforms. */
using FReadMarkerPose = TFunctionRef<bool(uint64 InComponentId, const FAnimParityFrameMarker& InMarker, uint64& OutMeshId, TArray<FTransform>& OutPose)>;

/** The mesh asset's bone parents, or an empty view while the trace has yet to describe it. */
using FFindMeshParents = TFunctionRef<TConstArrayView<int32>(uint64 InMeshId)>;

/** One comparison's measured frames. Frames past the settled time are measured on every read, since their poses can still arrive. */
class FAnimParityFrameCache
{
public:
	/** Calls back with every frame whose marker falls in the time range, in marker order. InMarkers grows at its end only. */
	void Enumerate(
		TConstArrayView<FAnimParityFrameMarker> InMarkers,
		double InStartTime,
		double InEndTime,
		double InSettledTime,
		FReadMarkerPose InReadPose,
		FFindMeshParents InFindParents,
		TFunctionRef<void(const FAnimParityFrameResult&)> InCallback);

	int32 GetNumCached() const;

private:
	/** Each side's root bone on the last measured frame, for the next frame's root delta. */
	struct FRoots
	{
		FTransform Baseline;
		FTransform Candidate;
		bool bValid = false;
	};

	static FAnimParityFrameResult Measure(const FAnimParityFrameMarker& InMarker, FRoots& InOutRoots, FReadMarkerPose InReadPose, FFindMeshParents InFindParents);

	TArray<FAnimParityFrameResult> Results;
	FRoots CachedRoots;
};

} // namespace UE::AnimParity::Editor
