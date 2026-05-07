// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebuggerVLogRuntimeModule.h"
#include "Modules/ModuleManager.h"

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED
#include "Features/IModularFeatures.h"
#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
#include "VisualLogger/VisualLogger.h"
#endif // UE_DEBUG_RENDERING_ENABLED

void FRewindDebuggerVLogRuntimeModule::StartupModule()
{
#if UE_DEBUG_RECORDING_ENABLED
	IModularFeatures::Get().RegisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &VLogExtension);
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
	// Install the UE::DebugDraw-backed sink so the FVisualLogger immediate-render mode produces shapes via the shader pipeline whenever this runtime module is loaded (including in standalone game builds).
	// FVisualLogger lives in the Engine module and starts with no sinks; this is the canonical registration point.
	IModularFeatures::Get().RegisterModularFeature(IVisualLoggerImmediateRenderSink::GetModularFeatureName(), &ImmediateRenderSink);
#endif // UE_DEBUG_RENDERING_ENABLED
}

void FRewindDebuggerVLogRuntimeModule::ShutdownModule()
{
#if UE_DEBUG_RECORDING_ENABLED
	IModularFeatures::Get().UnregisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &VLogExtension);
#endif // UE_DEBUG_RECORDING_ENABLED

#if UE_DEBUG_RENDERING_ENABLED
	// FVisualLogger outlives this module on shutdown; unregister the sink before our member destructs so the next macro fire does not dispatch into freed memory.
	IModularFeatures::Get().UnregisterModularFeature(IVisualLoggerImmediateRenderSink::GetModularFeatureName(), &ImmediateRenderSink);
#endif // UE_DEBUG_RENDERING_ENABLED
}

IMPLEMENT_MODULE(FRewindDebuggerVLogRuntimeModule, RewindDebuggerVLogRuntime);
