// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationInsightsRuntimePrivate.h"
#if WITH_EDITOR
#include "Editor/EditorEngineDelegates.h"
#endif

#include "Features/IModularFeatures.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "NavigationPolygonRecordingControl.h"
#include "Trace/Trace.h"

#if WITH_NAVIGATION_INSIGHTS_REWIND
#include "RewindDebuggerRuntime/RewindDebuggerRuntime.h"
#endif

class FNavigationInsightsRuntimeModule : public IModuleInterface
{
public:
	FNavigationInsightsRuntimeModule()
#if WITH_NAVIGATION_INSIGHTS_REWIND
		: PolygonRecordingExtension(UE::Navigation::EPolygonRecordingChannelOwner::Rewind, []()
		{
			const RewindDebugger::FRewindDebuggerRuntime* const Runtime = RewindDebugger::FRewindDebuggerRuntime::Instance();
			return Runtime && Runtime->IsRecording();
		})
#endif
	{
	}

	virtual void StartupModule() override
	{
		ShutdownHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FNavigationInsightsRuntimeModule::ShutdownModule);
#if WITH_EDITOR
		BeginPIEHandle = UE::Editor::PIE::OnBegin.AddLambda([](bool)
		{
			// Rewind has finished its PreBegin channel wait, and BeginPlay has not started.
			UE::Navigation::PollNavigationInsightsGates();
		});
#endif
		IModularFeatures::Get().RegisterModularFeature(
			UE::Navigation::FNavigationPolygonRecordingExtension::LocalControlFeatureName, &PolygonRecordingExtension);
		IModularFeatures::Get().RegisterModularFeature(
			IRewindDebuggerRuntimeExtension::ModularFeatureName, &PolygonRecordingExtension);
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		UE::Navigation::InitializeNavigationInsightsGates();
#endif
	}

	virtual void ShutdownModule() override
	{
		if (bShutdown)
		{
			return;
		}
		bShutdown = true;
		FCoreDelegates::OnEnginePreExit.Remove(ShutdownHandle);
#if WITH_EDITOR
		UE::Editor::PIE::OnBegin.Remove(BeginPIEHandle);
#endif
		IModularFeatures::Get().UnregisterModularFeature(
			IRewindDebuggerRuntimeExtension::ModularFeatureName, &PolygonRecordingExtension);
		IModularFeatures::Get().UnregisterModularFeature(
			UE::Navigation::FNavigationPolygonRecordingExtension::LocalControlFeatureName, &PolygonRecordingExtension);
#if UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED
		UE::Navigation::ShutdownNavigationInsightsGates();
#endif
		PolygonRecordingExtension.Shutdown();
	}

	// Trace callbacks can enter until FTraceAuxiliary::Shutdown, after automatic module shutdown.
	virtual bool SupportsAutomaticShutdown() override
	{
		return false;
	}

	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

private:
	FDelegateHandle ShutdownHandle;
	bool bShutdown = false;
#if WITH_EDITOR
	FDelegateHandle BeginPIEHandle;
#endif
	UE::Navigation::FNavigationPolygonRecordingExtension PolygonRecordingExtension;
};

IMPLEMENT_MODULE(FNavigationInsightsRuntimeModule, NavigationInsightsRuntime)
