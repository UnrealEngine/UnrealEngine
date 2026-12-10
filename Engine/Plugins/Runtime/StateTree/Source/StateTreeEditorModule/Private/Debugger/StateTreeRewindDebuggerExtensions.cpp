// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debugger/StateTreeRewindDebuggerExtensions.h"

#if WITH_STATETREE_TRACE_DEBUGGER
#include "Debugger/StateTreeTraceProvider.h"
#include "StateTreeDelegates.h"
#include "IRewindDebugger.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Frames.h"

namespace UE::StateTreeDebugger
{

//----------------------------------------------------------------------//
// FRewindDebuggerPlaybackExtension
//----------------------------------------------------------------------//
void FRewindDebuggerPlaybackExtension::LoadUnresolvedStateTreeAssets(const TraceServices::IAnalysisSession& AnalysisSession, IRewindDebugger& RewindDebugger)
{
	// Resolving adds instances the track discovery has already passed over,
	// and analysis may be complete by now, so the refresh has to be asked for.
	// The generation is compared rather than this call's result since the standalone StateTree debugger may have resolved first.
	const uint32 ResolveGeneration = FStateTreeTraceProvider::LoadAndResolveUnresolvedAssets(AnalysisSession);
	if (ResolveGeneration != LastResolveGeneration)
	{
		LastResolveGeneration = ResolveGeneration;
		RewindDebugger.RequestTracksRefresh();
	}
}

void FRewindDebuggerPlaybackExtension::Update(float DeltaTime, IRewindDebugger* RewindDebugger)
{
	const TraceServices::IAnalysisSession* AnalysisSession = RewindDebugger->GetAnalysisSession();
	if (AnalysisSession == nullptr)
	{
		return;
	}

	LoadUnresolvedStateTreeAssets(*AnalysisSession, *RewindDebugger);

	bool bFrameFound;
	TraceServices::FFrame Frame;
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		const TraceServices::IFrameProvider& FrameProvider = TraceServices::ReadFrameProvider(*AnalysisSession);
		bFrameFound = FrameProvider.GetFrameFromTime(TraceFrameType_Game, RewindDebugger->CurrentTraceTime(), Frame);
	}

	// Require some debug frame to exist before doing any processing, currently the frame itself is not used
	if (bFrameFound)
	{
		auto SetScrubberTimeline = [&]()
		{
			if (RewindDebugger->IsPIESimulating())
			{
				return;
			}

			const double CurrentScrubTime = RewindDebugger->GetScrubTime();
			if (LastScrubTime != CurrentScrubTime)
			{
				StateTree::Delegates::OnTracingTimelineScrubbed.Broadcast(CurrentScrubTime);
				LastScrubTime = CurrentScrubTime;
			}
		};
		SetScrubberTimeline();
	}
}

void FRewindDebuggerPlaybackExtension::AnalysisSessionOpened(IRewindDebugger* RewindDebugger)
{
	// Each session has its own provider, whose generation starts over.
	LastResolveGeneration = 0;
	StateTree::Delegates::OnTraceAnalysisStateChanged.Broadcast(EStateTreeTraceAnalysisStatus::Started);
}

void FRewindDebuggerPlaybackExtension::AnalysisSessionClosed(IRewindDebugger* RewindDebugger)
{
	StateTree::Delegates::OnTraceAnalysisStateChanged.Broadcast(EStateTreeTraceAnalysisStatus::Stopped);
}

void FRewindDebuggerPlaybackExtension::Clear(IRewindDebugger* RewindDebugger)
{
	// Selecting another existing session clears without AnalysisSessionOpened,
	// so start over here too, at the cost of one extra refresh when the session stays the same.
	LastResolveGeneration = 0;
	StateTree::Delegates::OnTraceAnalysisStateChanged.Broadcast(EStateTreeTraceAnalysisStatus::Cleared);
}

} // UE::StateTreeDebugger

#endif // WITH_STATETREE_TRACE_DEBUGGER
