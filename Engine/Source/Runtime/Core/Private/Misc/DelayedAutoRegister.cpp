// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/DelayedAutoRegister.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Delegates/Delegate.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"

DECLARE_MULTICAST_DELEGATE_OneParam(FDelayedAutoRegisterDelegate, EDelayedRegisterRunPhase);

static TSet<EDelayedRegisterRunPhase> GPhasesAlreadyRun;
static std::atomic<uint32> GCompletedEngineInitPhases = 0; // Each set bit indicates a set phase
static_assert((uint8)EDelayedRegisterRunPhase::NumPhases < (sizeof(GCompletedEngineInitPhases) * 8), "EDelayedRegisterRunPhase values are used as bit indices into GCompletedEngineInitPhases");

// A registration for a phase that already ran, made from a module library's static initialization, is held until the
// module manager has processed that library's objects, so it doesn't run before the library's classes exist.
namespace UE::DelayedAutoRegister::Private
{
	static int32 GModuleLibraryLoadDepth = 0;
	static TArray<TTuple<EDelayedRegisterRunPhase, TFunction<void(const EDelayedRegisterRunPhase)>>> GRegistrationsDeferredByLibraryLoad;

	static void OnModuleLibraryLoadStarting(FName ModuleName)
	{
		++GModuleLibraryLoadDepth;
	}

	static void OnModuleLibraryObjectsProcessed(FName ModuleName)
	{
		check(GModuleLibraryLoadDepth > 0);
		if (--GModuleLibraryLoadDepth > 0)
		{
			return;
		}
		// A registration may load another module, which can queue more
		while (!GRegistrationsDeferredByLibraryLoad.IsEmpty())
		{
			TArray<TTuple<EDelayedRegisterRunPhase, TFunction<void(const EDelayedRegisterRunPhase)>>> Deferred = MoveTemp(GRegistrationsDeferredByLibraryLoad);
			for (TTuple<EDelayedRegisterRunPhase, TFunction<void(const EDelayedRegisterRunPhase)>>& Registration : Deferred)
			{
				Registration.Value(Registration.Key);
			}
		}
	}

	// Holding only matters once a phase has run, so the first run-once phase binds. Module libraries load on the game
	// thread, as do the phases.
	static void TrackModuleLibraryLoads()
	{
		static bool bTracking = false;
		if (!bTracking)
		{
			bTracking = true;
			FCoreDelegates::GetOnModuleLibraryLoadStarting().AddStatic(&OnModuleLibraryLoadStarting);
			FCoreDelegates::GetOnModuleLibraryObjectsProcessed().AddStatic(&OnModuleLibraryObjectsProcessed);
		}
	}
}

static FDelayedAutoRegisterDelegate& GetDelayedAutoRegisterDelegate(EDelayedRegisterRunPhase Phase)
{
	static FDelayedAutoRegisterDelegate Singleton[(uint8)EDelayedRegisterRunPhase::NumPhases];
	return Singleton[(uint8)Phase];
}

FDelayedAutoRegisterHelper::FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase Phase, TFunction<void()> RegistrationFunction, const bool bRerunOnLiveCodingReload)
	: FDelayedAutoRegisterHelper(
		Phase,
		[RegistrationFunction](const EDelayedRegisterRunPhase) { RegistrationFunction(); },
		bRerunOnLiveCodingReload)
{
}

FDelayedAutoRegisterHelper::FDelayedAutoRegisterHelper(
	EDelayedRegisterRunPhase Phase,
	TFunction<void(const EDelayedRegisterRunPhase)> RegistrationFunction,
	const bool bRerunOnLiveCodingReload)
{
#if WITH_EDITOR && WITH_LIVE_CODING
	// We can use both the provided phase AND LiveCodingReload
	if (bRerunOnLiveCodingReload && Phase != EDelayedRegisterRunPhase::LiveCodingReload)
	{
		GetDelayedAutoRegisterDelegate(EDelayedRegisterRunPhase::LiveCodingReload).AddLambda(RegistrationFunction);
	}
#endif

	// if the phase has already passed, we just run the function immediately - or, from the static initialization of a
	// module library being loaded, once the module manager has processed its objects
	if (Phase < EDelayedRegisterRunPhase::NumRunOncePhases && GPhasesAlreadyRun.Contains(Phase))
	{
		if (UE::DelayedAutoRegister::Private::GModuleLibraryLoadDepth > 0 && IsInGameThread())
		{
			UE::DelayedAutoRegister::Private::GRegistrationsDeferredByLibraryLoad.Emplace(Phase, MoveTemp(RegistrationFunction));
		}
		else
		{
			RegistrationFunction(Phase);
		}
	}
	else
	{
		GetDelayedAutoRegisterDelegate(Phase).AddLambda(RegistrationFunction);
	}
}

namespace
{
	const TCHAR* LexToString(EDelayedRegisterRunPhase Phase)
	{
		switch (Phase)
		{
		case EDelayedRegisterRunPhase::StartOfEnginePreInit: return TEXT("StartOfEnginePreInit");
		case EDelayedRegisterRunPhase::FileSystemReady: return TEXT("FileSystemReady");
		case EDelayedRegisterRunPhase::TaskGraphSystemReady: return TEXT("TaskGraphSystemReady");
		case EDelayedRegisterRunPhase::StatSystemReady: return TEXT("StatSystemReady");
		case EDelayedRegisterRunPhase::IniSystemReady: return TEXT("IniSystemReady");
		case EDelayedRegisterRunPhase::EarliestPossiblePluginsLoaded: return TEXT("EarliestPossiblePluginsLoaded");
		case EDelayedRegisterRunPhase::PreRHIInit: return TEXT("PreRHIInit");
		case EDelayedRegisterRunPhase::ShaderTypesReady: return TEXT("ShaderTypesReady");
		case EDelayedRegisterRunPhase::PreObjectSystemReady: return TEXT("PreObjectSystemReady");
		case EDelayedRegisterRunPhase::ObjectSystemReady: return TEXT("ObjectSystemReady");
		case EDelayedRegisterRunPhase::DeviceProfileManagerReady: return TEXT("DeviceProfileManagerReady");
		case EDelayedRegisterRunPhase::PostEngineInit: return TEXT("PostEngineInit");
		case EDelayedRegisterRunPhase::EndOfEngineInit: return TEXT("EndOfEngineInit");
		case EDelayedRegisterRunPhase::LiveCodingReload: return TEXT("LiveCodingReload");

		case EDelayedRegisterRunPhase::NumRunOncePhases:
		case EDelayedRegisterRunPhase::NumPhases: return TEXT("UnprintableValue");

		default: checkf(false, TEXT("Add Phase to LexToString(EDelayedRegisterRunPhase) [int value: %d]"), (int)Phase); break;
		}

		return TEXT("Unknown");
	}
}

void FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase RunPhase)
{
	const bool bIsRunOncePhase = RunPhase < EDelayedRegisterRunPhase::NumRunOncePhases;
	if (bIsRunOncePhase)
	{
		checkf(!GPhasesAlreadyRun.Contains(RunPhase), TEXT("Delayed Startup phase %s has already run - it is not expected to be run again!"), LexToString(RunPhase));
		UE::DelayedAutoRegister::Private::TrackModuleLibraryLoads();
	}

	UE_LOGF(LogInit, Log, "Running DelayedAutoRegister Phase %ls", LexToString(RunPhase));

	// look in .ini for modules to load at this phase (only after ini system is ready!)
	if (RunPhase >= EDelayedRegisterRunPhase::IniSystemReady)
	{
		EDelayedRegisterRunPhase FirstPhase = RunPhase;
		EDelayedRegisterRunPhase LastPhase = RunPhase;

		// this phase needs to catch up
		if (RunPhase == EDelayedRegisterRunPhase::IniSystemReady)
		{
			FirstPhase = EDelayedRegisterRunPhase::StartOfEnginePreInit;
		}

		// Lambda to load modules from a specific config property
		auto LoadModulesFromConfigProperty = [RunPhase](EDelayedRegisterRunPhase IniPhase, const TCHAR* ConfigPropertyName)
		{
			TArray<FString> ModuleNames;
			GConfig->GetArray(ConfigPropertyName, LexToString(IniPhase), ModuleNames, GEngineIni);
			for (const FString& ModuleName : ModuleNames)
			{
				UE_LOGF(LogInit, Verbose, "Auto-loading module %ls during startup phase %ls", *ModuleName, LexToString(RunPhase));
				if (FModuleManager::Get().LoadModule(*ModuleName) == nullptr)
				{
					UE_LOGF(LogInit, Log, "Failed to auto-load module %ls during startup phase %ls", *ModuleName, LexToString(RunPhase));
				}
			}
		};

		for (EDelayedRegisterRunPhase IniPhase = FirstPhase; IniPhase <= LastPhase; IniPhase = (EDelayedRegisterRunPhase)((int)IniPhase + 1))
		{
			// Load modules from the standard config property
			LoadModulesFromConfigProperty(IniPhase, TEXT("AutoLoadModulesByPhase"));

			// Load editor-specific modules when running in editor
			if (GIsEditor)
			{
				LoadModulesFromConfigProperty(IniPhase, TEXT("AutoLoadModulesByPhase_Editor"));
			}
		}
	}


	// Marked before the phase's own functions run, so a function registered by one of them is called right away: a
	// broadcast doesn't call bindings added during it, and the Clear below would drop them
	if (bIsRunOncePhase)
	{
		GPhasesAlreadyRun.Add(RunPhase);
	}

	// run all the delayed functions!
	GetDelayedAutoRegisterDelegate(RunPhase).Broadcast(RunPhase);

	// Record the phase as completed
	GCompletedEngineInitPhases.fetch_or(1u << (uint32)RunPhase, std::memory_order_release);

	if (bIsRunOncePhase)
	{
		GetDelayedAutoRegisterDelegate(RunPhase).Clear();
	}
}

bool FDelayedAutoRegisterHelper::HasCompletedEngineInitPhase(const EDelayedRegisterRunPhase Phase)
{
	return (GCompletedEngineInitPhases.load(std::memory_order_acquire) & (1u << (uint32)Phase)) != 0;
}
