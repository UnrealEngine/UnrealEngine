// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Modules/ModuleInterface.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_RECORDING_ENABLED
#include "RewindDebuggerVLogRuntime.h"
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
#include "VLogImmediateRenderSink.h"
#endif // UE_DEBUG_RENDERING_ENABLED

class FRewindDebuggerVLogRuntimeModule : public IModuleInterface
{
public:
	//~ IModuleInterface interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
#if UE_DEBUG_RECORDING_ENABLED
	UE::RewindDebugger::FRewindDebuggerVLogRuntime VLogExtension;
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
	/**
	 * Owns the IVisualLoggerImmediateRenderSink registered with FVisualLogger so the immediate-render mode renders shapes via UE::DebugDraw in any target where this runtime module loads - including standalone game builds.
	 */
	UE::RewindDebugger::VLog::FVLogImmediateRenderSink ImmediateRenderSink;

	/**
	 * Drain hook for the immediate-render label pool.
	 * Fires once per frame on the game thread: snapshots the pool, computes the distance / top-N culls anchored at the cached primary-view origin, and dispatches surviving labels through UE::DebugDraw::Text.
	 */
	FDelegateHandle EndFrameHandle;

	void OnEndFrame_GameThread();
#endif // UE_DEBUG_RENDERING_ENABLED
};
