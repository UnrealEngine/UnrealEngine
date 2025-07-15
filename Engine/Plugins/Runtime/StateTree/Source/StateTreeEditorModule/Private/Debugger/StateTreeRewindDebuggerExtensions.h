// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_STATETREE_TRACE
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#endif

#if WITH_STATETREE_TRACE_DEBUGGER
#include "IRewindDebuggerExtension.h"

class IRewindDebugger;
#endif

namespace UE::StateTreeDebugger
{

#if WITH_STATETREE_TRACE
class FRewindDebuggerRecordingExtension final : public IRewindDebuggerRuntimeExtension
{
	virtual void RecordingStarted() override;
	virtual void RecordingStopped() override;
	virtual void Clear() override;
};
#endif // WITH_STATETREE_TRACE

#if WITH_STATETREE_TRACE_DEBUGGER
class FRewindDebuggerPlaybackExtension final : public IRewindDebuggerExtension
{
	virtual void Update(float DeltaTime, IRewindDebugger* RewindDebugger) override;
	virtual void RecordingStarted(IRewindDebugger* RewindDebugger) override;
	virtual void RecordingStopped(IRewindDebugger* RewindDebugger) override;
	virtual void Clear(IRewindDebugger* RewindDebugger) override;

	/** Last scrub time we received. Used to avoid redundant updates. */
	double LastScrubTime = 0.0;
};
#endif // WITH_STATETREE_TRACE_DEBUGGER

} // UE::StateTreeDebugger