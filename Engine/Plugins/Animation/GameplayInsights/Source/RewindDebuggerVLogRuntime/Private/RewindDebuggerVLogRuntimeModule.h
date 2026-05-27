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

#if UE_DEBUG_RENDERING_ENABLED
	UE::RewindDebugger::VLog::FImmediateRenderSink& GetImmediateRenderSink()
	{
		return ImmediateRenderSink;
	}
#endif // UE_DEBUG_RENDERING_ENABLED

private:
#if UE_DEBUG_RECORDING_ENABLED
	UE::RewindDebugger::FRewindDebuggerVLogRuntime VLogExtension;
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
	/**
	 * IVisualLoggerImmediateRenderSink registered with FVisualLogger.
	 * Routes shapes through UE::DebugDraw.
	 */
	UE::RewindDebugger::VLog::FImmediateRenderSink ImmediateRenderSink;
#endif // UE_DEBUG_RENDERING_ENABLED
};
