// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Features/IModularFeatures.h"
#include "Mass/Debugger.h"
#include "Mass/Element.h"
#include "MassEntityHooks.h"
#include "MassEntitySettings.h"
#include "MassCoreModuleState.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "MassLogging.h"
#include "Mass/ProcessingTypes.h"
#include "VisualLogger/VisualLogger.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Mass/Relations/ChildOf.h"
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#include "Trace/MassRewindDebuggerIntegration.h"

#define LOCTEXT_NAMESPACE "Mass"

// UE_MASS_RECORDING_ENABLED hand-mirrors the shape of UE_DEBUG_RECORDING_ENABLED (see MassLogging.h);
// catch the mirrors drifting apart in the direction that would silently stop Mass recording.
#if UE_DEBUG_RECORDING_ENABLED && !UE_MASS_RECORDING_ENABLED
#error UE_MASS_RECORDING_ENABLED evaluated to 0 while UE_DEBUG_RECORDING_ENABLED is 1 - update the mirror in MassLogging.h
#endif

#if UE_DEBUG_RECORDING_ENABLED
namespace UE::Mass::Private
{
	/** Bound to UE::Mass::Logging::FHooks::CategorizedLogFn; the message arrives preformatted from the macro front-end. */
	void VisualLogCategorizedLog(const UObject* LogOwner, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, const TCHAR* Message)
	{
		FVisualLogger::CategorizedLogf(LogOwner, Category, Verbosity, TEXT("%s"), Message);
	}

	// Not constexpr: the FVisualLogger members are dllimport functions, whose addresses are not
	// constant expressions (clang rejects them in constexpr initializers).
	static const UE::Mass::Logging::FHooks VisualLoggerHooks
	{
		.IsRecordingFn = &FVisualLogger::IsRecording,
		.CategorizedLogFn = &VisualLogCategorizedLog,
		.RedirectFn = &FVisualLogger::Redirect
	};
} // namespace UE::Mass::Private
#endif // UE_DEBUG_RECORDING_ENABLED

class FMassEntityModule : public IModuleInterface
{
	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	//~ RewindDebugger integration
	TUniquePtr<FMassRewindDebuggerRuntimeExtension> RuntimeExtension;
};

IMPLEMENT_MODULE(FMassEntityModule, MassEntity)

void FMassEntityModule::StartupModule()
{
#if MASS_DO_PARALLEL
	UE_LOGF(LogMass, Log, "MassEntity running with MULTITHREADING support.");
#else
	UE_LOGF(LogMass, Log, "MassEntity running in game thread.");
#endif // MASS_DO_PARALLEL

	RuntimeExtension = MakeUnique<FMassRewindDebuggerRuntimeExtension>();

	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	ModularFeatures.RegisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, RuntimeExtension.Get());


	UE::Mass::Relations::RegisterChildOfRelation();
	UE::Mass::FElementBitSet::OnModuleInitialized();

	UE::Mass::Utils::BindWorldUtilsHooks();
	UE::Mass::BindSystemAccessHooks();

	// Force the settings CDO into existence: its PostInitProperties pushes the configured ChunkMemorySize
	// into the MassCore-owned mass.DefaultChunkMemorySize console variable, and that has to happen before
	// any entity manager caches the value at Initialize time. The flag pins that ordering for the
	// load-order diagnostic in FMassEntityManager::Initialize - set it only after the push has happened.
	GetDefault<UMassEntitySettings>();
	UE::Mass::Private::bModuleDefaultsPublished.store(true, std::memory_order_release);

#if UE_DEBUG_RECORDING_ENABLED
	UE::Mass::Logging::BindHooks(&UE::Mass::Private::VisualLoggerHooks);
#endif // UE_DEBUG_RECORDING_ENABLED

#if WITH_UNREAL_DEVELOPER_TOOLS
	// Loaded last on purpose: everything the module publishes (hooks, settings-sourced console variables)
	// has to be in place before another module's startup can run against it.
	FModuleManager::Get().LoadModule("MassEntityTestSuite");
#endif // WITH_UNREAL_DEVELOPER_TOOLS
}

void FMassEntityModule::ShutdownModule()
{
	// Unregister RewindDebugger integration
	if (RuntimeExtension.IsValid())
	{
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		ModularFeatures.UnregisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, RuntimeExtension.Get());
		RuntimeExtension.Reset();
	}

#if WITH_MASSENTITY_DEBUG
	FMassDebugger::ShutdownDebugger();
#endif
	UE::Mass::FElementBitSet::OnModuleShutdown();

	UE::Mass::Private::bModuleDefaultsPublished.store(false, std::memory_order_release);
	UE::Mass::Utils::UnbindWorldUtilsHooks();
	UE::Mass::UnbindSystemAccessHooks();

#if UE_DEBUG_RECORDING_ENABLED
	UE::Mass::Logging::BindHooks(nullptr);
#endif // UE_DEBUG_RECORDING_ENABLED
}

#undef LOCTEXT_NAMESPACE
