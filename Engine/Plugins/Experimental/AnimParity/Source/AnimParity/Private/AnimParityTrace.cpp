// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityTrace.h"

#if ANIMPARITY_TRACE_ENABLED

#include "AnimParityComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "HAL/PlatformTime.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"

UE_TRACE_CHANNEL(AnimParityChannel)

UE_TRACE_EVENT_BEGIN(AnimParity, FrameMarker)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_EVENT_FIELD(uint64, SubjectId)
	UE_TRACE_EVENT_FIELD(uint64, BaselineComponentId)
	UE_TRACE_EVENT_FIELD(uint64, CandidateComponentId)
	UE_TRACE_EVENT_FIELD(uint16, FrameCounter)
	UE_TRACE_EVENT_FIELD(uint16, BaselineLod)
	UE_TRACE_EVENT_FIELD(uint16, CandidateLod)
UE_TRACE_EVENT_END()

namespace UE::AnimParity
{

bool IsTraceChannelEnabled()
{
	return UE_TRACE_CHANNELEXPR_IS_ENABLED(AnimParityChannel);
}

void SetTraceChannelEnabled(bool bEnabled)
{
	UE::Trace::ToggleChannel(TEXT("AnimParity"), bEnabled);
}

void TraceFrameMarker(const UAnimParityComponent& InSubject, const USkeletalMeshComponent& InBaselineMesh, const USkeletalMeshComponent& InCandidateMesh)
{
	if (!IsTraceChannelEnabled() || CANNOT_TRACE_OBJECT(InSubject.GetWorld()))
	{
		return;
	}

	// The marker names these objects by id, so each is described in the trace first.
	TRACE_OBJECT(&InSubject);
	TRACE_OBJECT(&InBaselineMesh);
	TRACE_OBJECT(&InCandidateMesh);

	UE_TRACE_LOG(AnimParity, FrameMarker, AnimParityChannel)
		<< FrameMarker.Cycle(FPlatformTime::Cycles64())
		<< FrameMarker.RecordingTime(FObjectTrace::GetWorldElapsedTime(InSubject.GetWorld()))
		<< FrameMarker.SubjectId(FObjectTrace::GetObjectId(&InSubject))
		<< FrameMarker.BaselineComponentId(FObjectTrace::GetObjectId(&InBaselineMesh))
		<< FrameMarker.CandidateComponentId(FObjectTrace::GetObjectId(&InCandidateMesh))
		<< FrameMarker.FrameCounter(FObjectTrace::GetObjectWorldTickCounter(&InSubject))
		<< FrameMarker.BaselineLod(static_cast<uint16>(InBaselineMesh.GetPredictedLODLevel()))
		<< FrameMarker.CandidateLod(static_cast<uint16>(InCandidateMesh.GetPredictedLODLevel()));
}

} // namespace UE::AnimParity

#endif // ANIMPARITY_TRACE_ENABLED
