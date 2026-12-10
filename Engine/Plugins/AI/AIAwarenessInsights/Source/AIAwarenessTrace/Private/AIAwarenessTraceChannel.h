// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AIAwarenessTrace.h"

#if UE_TRACE_AI_AWARENESS_ENABLED

#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Trace/Detail/Channel.h"

// Custom channel so emitters can detect each new trace session and re-send their name tables and agents.
class FAIAwarenessTraceChannel : public UE::Trace::FChannel
{
	virtual void OnToggled(bool bNewState) override;
};

UE_TRACE_CHANNEL_CUSTOM_EXTERN(AIAwarenessChannel, FAIAwarenessTraceChannel)

namespace UE::AIAwarenessTrace::Private
{
	/** Starts a new emitter session: emitters re-send their name tables and agents. */
	void AdvanceSessionSerial();

	/**
	 * Bound to FTraceAuxiliary::OnTraceStarted. Trace.Stop leaves channels enabled, so a later capture never toggles the
	 * channel; every new trace is still a new session.
	 */
	void HandleTraceStarted(FTraceAuxiliary::EConnectionType ConnectionType, const FString& TraceDestination);

	/** Enables the ObjectTracking channel unless Trace.AIAwareness.EnableObjectTracking is off. */
	void EnableObjectTracking();
}

#endif // UE_TRACE_AI_AWARENESS_ENABLED
