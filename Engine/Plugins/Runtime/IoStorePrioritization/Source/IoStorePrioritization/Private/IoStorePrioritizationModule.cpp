// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStorePrioritizationSystem.h"
#include "HAL/IConsoleManager.h"
#include "IO/HttpIoDispatcher.h"
#include "IO/IoChunkLifecycleSink.h"
#include "IO/IoChunkMetadataSink.h"
#include "IoStorePrioritizationLLM.h"
#include "IoStorePrioritizationLog.h"  // shared LogIoStorePrioritization category (unity-safe)
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

namespace UE::IoStore
{

class FIoStorePrioritizationModule final
	: public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/**
	 * Construct the system and publish it to the HTTP backend and the metadata
	 * sink. Idempotent — returns immediately if already active. Called from
	 * StartupModule when the startup config opts in, and from the CVar listener
	 * when a runtime 0→1 transition asks for lazy activation.
	 */
	void Activate();

	/** CVar listener — handles runtime IoStore.PrioritizationEnabled transitions. */
	void OnEnabledCVarChanged(IConsoleVariable* Var);

	// TSharedPtr (not TUniquePtr) so the same instance can be handed to
	// FHttpIoDispatcher::SetPrioritizer with shared ownership. That gives the
	// HTTP backend a strong reference for the duration of any in-flight
	// GetPriority call, closing the use-after-free window during plugin
	// shutdown.
	TSharedPtr<FIoStorePrioritizationSystem> PrioritizationSystem;

	/** Listener handle on IoStore.PrioritizationEnabled — released in ShutdownModule. */
	FDelegateHandle EnabledCVarHandle;
};

IMPLEMENT_MODULE(UE::IoStore::FIoStorePrioritizationModule, IoStorePrioritization);

void FIoStorePrioritizationModule::StartupModule()
{
	LLM_SCOPE_IOSTORE_PRIORITIZATION();

	// Install the runtime CVar listener unconditionally so a dev can flip
	// IoStore.PrioritizationEnabled 0→1 from the console later to lazily
	// activate the plugin (useful on platforms that didn't opt in via config,
	// and for in-process regression testing). Runtime 1->0 disables the active
	// system, which is how a hotfix turns it off.
	IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("IoStore.PrioritizationEnabled"));
	if (CVar)
	{
		EnabledCVarHandle = CVar->OnChangedDelegate().AddRaw(this, &FIoStorePrioritizationModule::OnEnabledCVarChanged);
	}

	// Startup-time gate. Read directly from GConfig rather than via the CVar,
	// because LaunchEngineLoop applies [ConsoleVariables] (LoadConsoleVariablesFromINI)
	// AFTER the PostConfigInit plugin-load phase that runs StartupModule — so at
	// this point the CVar's runtime value still reflects its C++ default, not the
	// platform/project ini opt-in. GConfig, by contrast, has already layered
	// platform configs (including this plugin's Config/Windows/WindowsEngine.ini)
	// into GEngineIni during AppInit, so the value here is the final per-platform
	// decision.
	//
	// When LoadConsoleVariablesFromINI runs shortly after this and applies the
	// same value to the CVar, the listener installed above will fire — but
	// Activate() is idempotent so the redundant 0→1 (already active) callback
	// is a no-op.
	//
	// ApplyCVarsFromBootHotfix runs before PostConfigInit, and the ini value applied
	// later can't override a hotfix, so a boot-hotfixed value wins over GConfig.
	// Only monolithic builds register this CVar in time; a modular non-editor build
	// drops the boot hotfix and falls back to GConfig.
	const bool bSetByBootHotfix = CVar && (CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByHotfix;
	int32 EnabledInt = 0;
	if (bSetByBootHotfix)
	{
		EnabledInt = CVar->GetInt();
	}
	else
	{
		GConfig->GetInt(TEXT("ConsoleVariables"), TEXT("IoStore.PrioritizationEnabled"), EnabledInt, GEngineIni);
	}
	if (EnabledInt != 0)
	{
		Activate();
	}
	else
	{
		UE_LOGF(LogIoStorePrioritization, Log,
			"IoStorePrioritization dormant: IoStore.PrioritizationEnabled=0 from %s. Console-set "
			"`IoStore.PrioritizationEnabled 1` at runtime to lazily activate.",
			bSetByBootHotfix ? "boot hotfix" : "GEngineIni (or unset; C++ default is 0)");
	}
}

void FIoStorePrioritizationModule::Activate()
{
	LLM_SCOPE_IOSTORE_PRIORITIZATION();

	if (PrioritizationSystem)
	{
		// Already active — Activate() is idempotent so the redundant CVar
		// transition callback (StartupModule's GConfig path already activated;
		// LoadConsoleVariablesFromINI later applies the same value) is a no-op.
		return;
	}

	// Initialize the system, then publish it through Core's three subscription
	// points:
	//   - FHttpIoDispatcher::SetPrioritizer — HTTP backend pulls priorities
	//   - IIoChunkMetadataSink::Set — producer-side metadata writes
	//   - IIoChunkLifecycleSink::Set — backend-generic chunk-completion hook
	// SetPrioritizer is safe to call before FHttpIoDispatcher::Initialize —
	// the facade holds the pointer and applies it on demand.
	PrioritizationSystem = MakeShared<FIoStorePrioritizationSystem>();
	PrioritizationSystem->Initialize();
	UE::FHttpIoDispatcher::SetPrioritizer(PrioritizationSystem);
	IIoChunkMetadataSink::Set(PrioritizationSystem.Get());
	IIoChunkLifecycleSink::Set(PrioritizationSystem.Get());
}

void FIoStorePrioritizationModule::OnEnabledCVarChanged(IConsoleVariable* Var)
{
	const bool bWantEnabled = Var->GetInt() != 0;

	if (bWantEnabled && !PrioritizationSystem)
	{
		UE_LOGF(LogIoStorePrioritization, Display,
			UTF8TEXT("IoStore.PrioritizationEnabled 0→1: lazily activating the prioritization plugin. ")
			UTF8TEXT("In-flight HTTP requests will not be re-prioritized — they keep whatever priority ")
			UTF8TEXT("they were issued with — but newly-issued requests and streaming-hook registrations ")
			UTF8TEXT("will flow through the prioritizer normally."));
		Activate();
	}
	else if (PrioritizationSystem)
	{
		// Disable rather than tear down: dispatcher threads may hold the raw IIoChunkMetadataSink pointer.
		PrioritizationSystem->SetEnabled(bWantEnabled);
	}
}

void FIoStorePrioritizationModule::ShutdownModule()
{
	// Detach the listener before anything else — once we're past this point
	// the module instance is going away and the raw `this` pointer baked
	// into the delegate must not be dispatched into.
	if (EnabledCVarHandle.IsValid())
	{
		if (IConsoleVariable* const CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("IoStore.PrioritizationEnabled")))
		{
			CVar->OnChangedDelegate().Remove(EnabledCVarHandle);
		}
		EnabledCVarHandle.Reset();
	}

	if (!PrioritizationSystem)
	{
		// Module never activated (dormant from startup and never console-enabled).
		// Nothing was registered, nothing to tear down.
		return;
	}

	// Drop the facade's strong reference first so no NEW IssueRequest /
	// Tick callers can pick the system up. Any in-flight caller holds its
	// own TSharedPtr from a prior GetPrioritizer() and will keep the system
	// alive until that handle goes out of scope.
	//
	// Guard every clear with an equality check so we never clobber a
	// different plugin's registration on any of the three subscription points.
	if (UE::FHttpIoDispatcher::GetPrioritizer().Get() == PrioritizationSystem.Get())
	{
		UE::FHttpIoDispatcher::SetPrioritizer(nullptr);
	}
	if (IIoChunkMetadataSink::Get() == PrioritizationSystem.Get())
	{
		IIoChunkMetadataSink::Set(nullptr);
	}
	if (IIoChunkLifecycleSink::Get() == PrioritizationSystem.Get())
	{
		IIoChunkLifecycleSink::Set(nullptr);
	}

	PrioritizationSystem->Shutdown();
	PrioritizationSystem.Reset();
}

} // namespace UE::IoStore
