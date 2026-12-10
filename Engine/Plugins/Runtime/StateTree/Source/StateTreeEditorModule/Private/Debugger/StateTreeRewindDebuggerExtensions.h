// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_STATETREE_TRACE_DEBUGGER
#include "IRewindDebuggerExtension.h"

class IRewindDebugger;
namespace TraceServices { class IAnalysisSession; }

namespace UE::StateTreeDebugger
{

class FRewindDebuggerPlaybackExtension final : public IRewindDebuggerExtension
{
	virtual void Update(float DeltaTime, IRewindDebugger* RewindDebugger) override;
	virtual void AnalysisSessionOpened(IRewindDebugger* RewindDebugger) override;
	virtual void AnalysisSessionClosed(IRewindDebugger* RewindDebugger) override;
	virtual void Clear(IRewindDebugger* RewindDebugger) override;

	/**
	 * Loads and resolves the StateTree assets the trace references but that were not resident during analysis,
	 * then asks the Rewind Debugger to refresh its tracks when held events were replayed, by this call or another consumer.
	 */
	void LoadUnresolvedStateTreeAssets(const TraceServices::IAnalysisSession& AnalysisSession, IRewindDebugger& RewindDebugger);

	/** Last scrub time we received. Used to avoid redundant updates. */
	double LastScrubTime = 0.0;

	/** Provider resolve generation seen at the last track refresh request. */
	uint32 LastResolveGeneration = 0;
};

} // UE::StateTreeDebugger

#endif // WITH_STATETREE_TRACE_DEBUGGER
