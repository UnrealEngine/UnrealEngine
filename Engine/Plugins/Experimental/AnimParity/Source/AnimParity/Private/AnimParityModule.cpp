// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityLog.h"
#include "AnimParityTrace.h"
#include "Features/IModularFeatures.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"

DEFINE_LOG_CATEGORY(LogAnimParity);

namespace UE::AnimParity::Private
{

#if ANIMPARITY_TRACE_ENABLED
class FRewindDebuggerRuntimeExtension : public IRewindDebuggerRuntimeExtension
{
public:
	virtual void RecordingStarted() override
	{
		SetTraceChannelEnabled(true);
	}

	virtual void RecordingStopped() override
	{
		SetTraceChannelEnabled(false);
	}
};
#endif // ANIMPARITY_TRACE_ENABLED

class FAnimParityModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if ANIMPARITY_TRACE_ENABLED
		IModularFeatures::Get().RegisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &RewindDebuggerExtension);
#endif
	}

	virtual void ShutdownModule() override
	{
#if ANIMPARITY_TRACE_ENABLED
		IModularFeatures::Get().UnregisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &RewindDebuggerExtension);
#endif
	}

private:
#if ANIMPARITY_TRACE_ENABLED
	FRewindDebuggerRuntimeExtension RewindDebuggerExtension;
#endif
};

} // namespace UE::AnimParity::Private

IMPLEMENT_MODULE(UE::AnimParity::Private::FAnimParityModule, AnimParity)
