// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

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
	 * Owns the IVisualLoggerImmediateRenderSink registered with FVisualLogger so the immediate-render mode renders shapes via UE::DebugDraw
	 * in any target where this runtime module loads - including standalone game builds. Labels route through UE::DebugDraw::EnqueueLabel
	 * (DebugDraw plugin) so the top-N keep-nearest cull and drain are owned end-to-end by the DebugDraw plugin.
	 */
	UE::RewindDebugger::VLog::FVLogImmediateRenderSink ImmediateRenderSink;
#endif // UE_DEBUG_RENDERING_ENABLED
};
