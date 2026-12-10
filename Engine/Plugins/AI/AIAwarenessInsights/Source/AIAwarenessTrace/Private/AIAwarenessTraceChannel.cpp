// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAwarenessTraceChannel.h"

#if UE_TRACE_AI_AWARENESS_ENABLED

#include "HAL/IConsoleManager.h"
#include "Trace/Trace.h"
#include <atomic>

namespace UE::AIAwarenessTrace::Private
{
	// Advanced from whichever thread enables the channel or starts a trace, read from the game thread.
	static std::atomic<uint32> GSessionSerial = 0;

	// Read on whichever thread enables the channel.
	static TAutoConsoleVariable<bool> CVarEnableObjectTracking(
		TEXT("Trace.AIAwareness.EnableObjectTracking"),
		true,
		TEXT("Enable the ObjectTracking trace channel whenever the AIAwareness channel is enabled. The viewer places agents with ObjectTracking positions."));

	void AdvanceSessionSerial()
	{
		GSessionSerial.fetch_add(1, std::memory_order_relaxed);
	}

	void HandleTraceStarted(FTraceAuxiliary::EConnectionType, const FString&)
	{
		AdvanceSessionSerial();
	}

	void EnableObjectTracking()
	{
		// By name: ObjectTracking is in another plugin module, which this one does not link to. Does nothing when that
		// channel is not registered yet; the module enables it again when the ObjectTracking module loads.
		if (CVarEnableObjectTracking.GetValueOnAnyThread())
		{
			UE::Trace::ToggleChannel(TEXT("ObjectTracking"), true);
		}
	}
}

uint32 FAIAwarenessTrace::GetSessionSerial()
{
	return UE::AIAwarenessTrace::Private::GSessionSerial.load(std::memory_order_relaxed);
}

void FAIAwarenessTraceChannel::OnToggled(bool bNewState)
{
	if (bNewState)
	{
		UE::AIAwarenessTrace::Private::AdvanceSessionSerial();
		// Only ever turned on: disabling AIAwareness leaves ObjectTracking as the user had it.
		// Toggling another channel here is safe; each channel has its own lock.
		UE::AIAwarenessTrace::Private::EnableObjectTracking();
	}
}

UE_TRACE_CHANNEL_CUSTOM_DEFINE(AIAwarenessChannel, FAIAwarenessTraceChannel, "AI awareness: noise, perception, alert levels and awareness sharing. Also enables ObjectTracking (Trace.AIAwareness.EnableObjectTracking).", false)

#endif // UE_TRACE_AI_AWARENESS_ENABLED
