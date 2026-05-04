// Copyright Epic Games, Inc. All Rights Reserved.
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"

namespace UE::UAF
{
	void TraceTimelineState(FUAFAnimGraphUpdateContext& Context, FUAFAnimNode* Node)
	{
		if (const IUAFAnimNodeTimeline* Timeline=Cast<IUAFAnimNodeTimeline>(Node))
		{
			FUAFAnimNodeTimelineState TimelineState;
			Timeline->GetTimelineState(TimelineState);
			UAF_TRACE_ANIMNODE_VALUE(Context, Node, "CurrentTime", TimelineState.CurrentTime);
			UAF_TRACE_ANIMNODE_VALUE(Context, Node, "Duration", TimelineState.Duration);
			UAF_TRACE_ANIMNODE_VALUE(Context, Node, "CurrentPhase", TimelineState.CurrentPhase);
			UAF_TRACE_ANIMNODE_VALUE(Context, Node, "PhaseVelocity", TimelineState.PhaseVelocity);
			UAF_TRACE_ANIMNODE_VALUE(Context, Node, "IsLooping", TimelineState.bIsLooping);
			UAF_TRACE_ANIMNODE_VALUE(Context, Node, "HasLooped", TimelineState.bHasLooped);
			UAF_TRACE_ANIMNODE_VALUE(Context, Node, "HasFinished", TimelineState.bHasFinished);
		}
	}
	
	void FUAFAnimNodeTimelineState::Combine(const FUAFAnimNodeTimelineState& TimelineStateA, const FUAFAnimNodeTimelineState& TimelineStateB, float AlphaValue,
												FUAFAnimNodeTimelineState& OutTimelineState)
	{
		OutTimelineState.bIsLooping = TimelineStateA.bIsLooping || TimelineStateB.bIsLooping;
		OutTimelineState.bHasLooped = TimelineStateA.bHasLooped || TimelineStateB.bHasLooped;
		OutTimelineState.bHasFinished = TimelineStateA.bHasFinished || TimelineStateB.bHasFinished;
		
		// Linear blend of Phase Velocity
		OutTimelineState.PhaseVelocity = FMath::Lerp(TimelineStateA.PhaseVelocity, TimelineStateB.PhaseVelocity, AlphaValue);
		
		// This should also be blended, however it needs to do a more complex blend involving only the fractional part
		// so for now assuming children are in phase sync in which case it doesn't matter which one we copy
		OutTimelineState.CurrentPhase = TimelineStateA.CurrentPhase;
		
		// to match with how linear interpolation of phase velocity affects playback duration, blended Duration inverse blended.
		if (TimelineStateA.Duration > UE_SMALL_NUMBER && TimelineStateB.Duration > UE_SMALL_NUMBER)
		{
			OutTimelineState.Duration = 1.0/FMath::Lerp(1.0/TimelineStateA.Duration, 1.0/TimelineStateB.Duration, AlphaValue);
			
			// then we blend current time linearly based on duration... this value is useful really only for "branch when X seconds are left in the animation" type use cases
			// current time will not blend very nicely in cases where there are multiple cycles out of sync and we are not in the same cycle in both anims
			// as a result we will pick either the A or B version (they will be the same except when Sync Marker based phase, and/or multiple loops get involved)
			if (AlphaValue < 0.5)
			{
				OutTimelineState.CurrentTime = TimelineStateA.CurrentTime * OutTimelineState.Duration / TimelineStateA.Duration;
			}
			else
			{
				OutTimelineState.CurrentTime = TimelineStateB.CurrentTime * OutTimelineState.Duration / TimelineStateB.Duration;
			}
		}
		else
		{
			// if either timeline had 0 duration fallback to a linear blend
			OutTimelineState.Duration = FMath::Lerp(TimelineStateA.Duration, TimelineStateB.Duration, AlphaValue);
			OutTimelineState.CurrentTime = FMath::Lerp(TimelineStateA.CurrentTime, TimelineStateB.CurrentTime, AlphaValue);
		}
	}
}
