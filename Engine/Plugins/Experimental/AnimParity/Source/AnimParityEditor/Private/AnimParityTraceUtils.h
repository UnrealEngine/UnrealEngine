// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"

class IAnimationProvider;
class IGameplayProvider;
struct FAnimParityFrameMarker;
struct FSkeletalMeshPoseMessage;

namespace TraceServices
{
	class IAnalysisSession;
	struct FFrame;
}

namespace UE::AnimParity::Editor
{

const IAnimationProvider* FindAnimationProvider(const TraceServices::IAnalysisSession& InSession);
const IGameplayProvider* FindGameplayProvider(const TraceServices::IAnalysisSession& InSession);

/** The game frame at a trace time. Takes the session read lock, so call it before taking any provider lock. */
bool FindGameFrame(const TraceServices::IAnalysisSession& InSession, double InTraceTime, TraceServices::FFrame& OutFrame);

/** A frame's poses land within this time of its marker. The window is far shorter than the frame counter's wrap. */
inline constexpr double PoseSearchWindowSeconds = 0.25;

/** The component's final pose on the marker's frame. Callers hold the animation provider's read lock. */
bool FindFramePose(const IAnimationProvider& InAnimationProvider, uint64 InComponentId, const FAnimParityFrameMarker& InMarker, FSkeletalMeshPoseMessage& OutMessage);

/** Trace time analyzed so far. Views keyed on it refresh when late events arrive. */
double GetAnalyzedDuration(const TraceServices::IAnalysisSession& InSession);

/** Reads a traced pose in component space. False when the trace describes no mesh with the pose's bone count. */
bool ReadPose(const IAnimationProvider& InAnimationProvider, const FSkeletalMeshPoseMessage& InMessage, FTransform& OutComponentToWorld, TArray<FTransform>& OutPose);

/** Every bone name of the traced skeletal mesh asset, or an empty array when the asset fails to load. */
TArray<FName> GetTracedBoneNames(const TraceServices::IAnalysisSession& InSession, uint64 InMeshId);

} // namespace UE::AnimParity::Editor
