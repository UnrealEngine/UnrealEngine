// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

namespace UE::EditorTraceUtilities
{

/**
 * Runs the automatic actions the trace status bar offers - opening the session in Unreal Insights, revealing it
 * in the file explorer - in response to the FTraceAuxiliary trace lifecycle events.
 *
 * Handlers assume the game thread, matching the FTraceAuxiliary callers the editor drives.
 */
class FTraceAutoActions
{
public:
	FTraceAutoActions();
	~FTraceAutoActions();

	FTraceAutoActions(const FTraceAutoActions&) = delete;
	FTraceAutoActions& operator=(const FTraceAutoActions&) = delete;

private:
	void OnTraceStarted(FTraceAuxiliary::EConnectionType InTraceType, const FString& InTraceDestination);
	void OnTraceStopped(FTraceAuxiliary::EConnectionType InTraceType, const FString& InTraceDestination);
	void OnSnapshotSaved(FTraceAuxiliary::EConnectionType InTraceType, const FString& InTraceDestination);

	/** Opens the live session OnTraceStarted scheduled. Always returns false so the ticker runs a single time. */
	bool OpenLiveSession(float DeltaTime);

	FDelegateHandle TraceStartedHandle;
	FDelegateHandle TraceStoppedHandle;
	FDelegateHandle SnapshotSavedHandle;

	/** Valid while an OpenLiveSession tick is pending, so a further trace start replaces it instead of queuing another. */
	FTSTicker::FDelegateHandle OpenLiveSessionTickerHandle;
};

} // namespace UE::EditorTraceUtilities
