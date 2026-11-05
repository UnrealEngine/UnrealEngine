// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAwarenessTraceChannel.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

class FAIAwarenessTraceModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if UE_TRACE_AI_AWARENESS_ENABLED
		TraceStartedHandle = FTraceAuxiliary::OnTraceStarted.AddStatic(&UE::AIAwarenessTrace::Private::HandleTraceStarted);
		// AIAwareness can be enabled (e.g. from the command line) before the ObjectTracking channel is registered.
		ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda([](FName ModuleName, EModuleChangeReason Reason)
		{
			if (Reason == EModuleChangeReason::ModuleLoaded && ModuleName == TEXT("ObjectTracking") && FAIAwarenessTrace::IsTracing())
			{
				UE::AIAwarenessTrace::Private::EnableObjectTracking();
			}
		});
		if (FAIAwarenessTrace::IsTracing())
		{
			UE::AIAwarenessTrace::Private::EnableObjectTracking();
		}
#endif // UE_TRACE_AI_AWARENESS_ENABLED
	}

	virtual void ShutdownModule() override
	{
#if UE_TRACE_AI_AWARENESS_ENABLED
		FTraceAuxiliary::OnTraceStarted.Remove(TraceStartedHandle);
		FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
#endif // UE_TRACE_AI_AWARENESS_ENABLED
	}

private:
	FDelegateHandle TraceStartedHandle;
	FDelegateHandle ModulesChangedHandle;
};

IMPLEMENT_MODULE(FAIAwarenessTraceModule, AIAwarenessTrace);
