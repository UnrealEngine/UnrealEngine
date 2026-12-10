// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/DelayedAutoRegister.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Delegates/Delegate.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"

DECLARE_MULTICAST_DELEGATE_OneParam(FDelayedAutoRegisterDelegate, EDelayedRegisterRunPhase);

DEFINE_LOG_CATEGORY_STATIC(LogDelayedAutoRegister, Log, All);

static TSet<EDelayedRegisterRunPhase> GPhasesAlreadyRun;
static std::atomic<uint32> GCompletedEngineInitPhases = 0; // Each set bit indicates a set phase
static_assert((uint8)EDelayedRegisterRunPhase::NumPhases < (sizeof(GCompletedEngineInitPhases) * 8), "EDelayedRegisterRunPhase values are used as bit indices into GCompletedEngineInitPhases");

namespace
{
	const TCHAR* LexToString(EDelayedRegisterRunPhase Phase);
}

namespace UE::DelayedAutoRegister::Private
{
	struct FRegistration
	{
		EDelayedRegisterRunPhase Phase;
		TFunction<void(const EDelayedRegisterRunPhase)> Function;
		// UE_MODULE_NAME of the module the registration belongs to, or null for one that runs with its phase
		const ANSICHAR* ModuleName = nullptr;
		EDelayedAutoRegisterMode Mode = EDelayedAutoRegisterMode::Default;
		// The module whose library load made this registration, which may be another library's import: the import is
		// freed with that library if the module fails to initialize
		FName LoadedWithLibraryOf;
	};

	// Runs the registration, unless it is held for its module. With ReportOnly it runs either way.
	static void RunOrHold(FRegistration&& Registration);
	static void OnModuleLibraryUnloadingAfterFailedInit(FName ModuleName);
}

// A registration for a phase that already ran, made from a module library's static initialization, is held until the
// module manager has processed that library's objects, so it doesn't run before the library's classes exist.
namespace UE::DelayedAutoRegister::Private
{
	// The modules whose libraries are loading, innermost last
	static TArray<FName> GModuleLibraryLoadStack;
	static TArray<FRegistration> GRegistrationsDeferredByLibraryLoad;

	static void OnModuleLibraryLoadStarting(FName ModuleName)
	{
		GModuleLibraryLoadStack.Push(ModuleName);
	}

	static void OnModuleLibraryObjectsProcessed(FName ModuleName)
	{
		check(!GModuleLibraryLoadStack.IsEmpty());
		GModuleLibraryLoadStack.Pop();
		if (!GModuleLibraryLoadStack.IsEmpty())
		{
			return;
		}
		// A registration may load another module, which can queue more
		while (!GRegistrationsDeferredByLibraryLoad.IsEmpty())
		{
			TArray<FRegistration> Deferred = MoveTemp(GRegistrationsDeferredByLibraryLoad);
			for (FRegistration& Registration : Deferred)
			{
				RunOrHold(MoveTemp(Registration));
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
			FCoreDelegates::GetOnModuleLibraryUnloadingAfterFailedInit().AddStatic(&OnModuleLibraryUnloadingAfterFailedInit);
		}
	}
}

// Holding registrations until their module starts, for hosts that start modules on demand. Game thread only, like the
// phases: registrations made on other threads, and module loads on other threads, keep the old behaviour.
namespace UE::DelayedAutoRegister::Private
{

	static EDelayedAutoRegisterModuleHold GModuleHold = EDelayedAutoRegisterModuleHold::Off;
	static bool bModuleHoldSetByHost = false;
	static bool bModuleHoldCommandLineRead = false;
	static TSet<FName> GStartedModules;
	// With On these are held; with ReportOnly they already ran, and are only recorded for the report
	static TMap<FName, TArray<FRegistration>> GHeldRegistrations;
	static int32 GNumReleasedRegistrations = 0;

	static bool IsModuleHoldActive()
	{
		return GModuleHold != EDelayedAutoRegisterModuleHold::Off;
	}

	static bool WaitsForModule(const FRegistration& Registration)
	{
		if (!Registration.ModuleName || Registration.Phase >= EDelayedRegisterRunPhase::NumRunOncePhases)
		{
			return false;
		}
		if (Registration.Mode == EDelayedAutoRegisterMode::Default)
		{
			// Earlier phases run before most modules start, so holding them would hold nearly everything
			return Registration.Phase >= EDelayedRegisterRunPhase::ObjectSystemReady;
		}
		return true;
	}

	// The module a registration waits for, or None when it runs now
	static FName FindModuleToWaitFor(const FRegistration& Registration)
	{
		if (!WaitsForModule(Registration))
		{
			return NAME_None;
		}
		const FName ModuleName(Registration.ModuleName);
		if (GStartedModules.Contains(ModuleName))
		{
			return NAME_None;
		}
		return ModuleName;
	}

	static void HoldRegistration(FName ModuleName, FRegistration&& Registration)
	{
		UE_LOGF(LogDelayedAutoRegister, Verbose, "%ls %ls registration of module %ls until it starts",
			GModuleHold == EDelayedAutoRegisterModuleHold::On ? TEXT("Holding") : TEXT("Would hold"),
			LexToString(Registration.Phase), *ModuleName.ToString());
		GHeldRegistrations.FindOrAdd(ModuleName).Add(MoveTemp(Registration));
	}

	// The module manager broadcasts ModuleLoaded once StartupModule has returned
	static void OnModulesChanged(FName ModuleName, EModuleChangeReason Reason)
	{
		if (!IsInGameThread())
		{
			UE_CLOGF(Reason == EModuleChangeReason::ModuleLoaded, LogDelayedAutoRegister, Warning,
				"Module %ls started off the game thread; registrations held for it stay held", *ModuleName.ToString());
			return;
		}
		if (Reason == EModuleChangeReason::ModuleUnloaded)
		{
			GStartedModules.Remove(ModuleName);
			return;
		}
		if (Reason != EModuleChangeReason::ModuleLoaded)
		{
			return;
		}

		GStartedModules.Add(ModuleName);
		TArray<FRegistration> Released;
		if (!GHeldRegistrations.RemoveAndCopyValue(ModuleName, Released))
		{
			return;
		}
		GNumReleasedRegistrations += Released.Num();
		if (GModuleHold != EDelayedAutoRegisterModuleHold::On)
		{
			return;
		}
		UE_LOGF(LogDelayedAutoRegister, Log, "Module %ls started: running %d registration(s) held for it", *ModuleName.ToString(), Released.Num());
		for (FRegistration& Registration : Released)
		{
			UE_LOGF(LogDelayedAutoRegister, Verbose, "Running held %ls registration of module %ls", LexToString(Registration.Phase), *ModuleName.ToString());
			Registration.Function(Registration.Phase);
		}
	}

	// The code of registrations from this library's load may be in the library about to be freed, or in an import freed
	// with it, so those still waiting for the outer library load to finish, or for their module, are destroyed now, never run
	static void OnModuleLibraryUnloadingAfterFailedInit(FName ModuleName)
	{
		int32 NumDropped = GRegistrationsDeferredByLibraryLoad.RemoveAll([ModuleName](const FRegistration& Registration)
		{
			return Registration.LoadedWithLibraryOf == ModuleName;
		});
		// By where the registration was made, not the module it waits for: a registration for this module from an earlier
		// load of its library, still loaded as another library's import, stays valid
		for (auto It = GHeldRegistrations.CreateIterator(); It; ++It)
		{
			NumDropped += It.Value().RemoveAll([ModuleName](const FRegistration& Registration)
			{
				return Registration.LoadedWithLibraryOf == ModuleName;
			});
			if (It.Value().IsEmpty())
			{
				It.RemoveCurrent();
			}
		}
		UE_CLOGF(NumDropped > 0, LogDelayedAutoRegister, Warning, "Module %ls failed to initialize: dropping %d registration(s) made by its library load",
			*ModuleName.ToString(), NumDropped);
	}

	static void OnPreExit()
	{
		const int32 NumHeld = FDelayedAutoRegisterHelper::LogHeldRegistrations(TEXT("exit"));
		UE_LOGF(LogDelayedAutoRegister, Display, "At exit: %d registration(s) %ls for modules that never started; %d ran or would have run when their module started",
			NumHeld, GModuleHold == EDelayedAutoRegisterModuleHold::On ? TEXT("held and never run") : TEXT("would have been held"), GNumReleasedRegistrations);
	}

	static void StartTrackingModules()
	{
		static bool bTracking = false;
		if (bTracking)
		{
			return;
		}
		bTracking = true;

		// A module counts as started from here on only through the notification, so take those that already started
		TArray<FModuleStatus> ModuleStatuses;
		FModuleManager::Get().QueryModules(ModuleStatuses);
		for (const FModuleStatus& Status : ModuleStatuses)
		{
			if (Status.bIsLoaded)
			{
				GStartedModules.Add(FName(*Status.Name));
			}
		}
		FModuleManager::Get().OnModulesChanged().AddStatic(&OnModulesChanged);
		FCoreDelegates::OnPreExit.AddStatic(&OnPreExit);
	}

	static void ReadModuleHoldFromCommandLine()
	{
		if (bModuleHoldSetByHost || bModuleHoldCommandLineRead || !FCommandLine::IsInitialized())
		{
			return;
		}
		bModuleHoldCommandLineRead = true;
		if (FParse::Param(FCommandLine::Get(), TEXT("DelayedAutoRegisterReport")))
		{
			GModuleHold = EDelayedAutoRegisterModuleHold::ReportOnly;
			StartTrackingModules();
			UE_LOGF(LogDelayedAutoRegister, Display, "Reporting registrations that would wait for their module to start (-DelayedAutoRegisterReport)");
		}
	}
}

static FDelayedAutoRegisterDelegate& GetDelayedAutoRegisterDelegate(EDelayedRegisterRunPhase Phase)
{
	static FDelayedAutoRegisterDelegate Singleton[(uint8)EDelayedRegisterRunPhase::NumPhases];
	return Singleton[(uint8)Phase];
}

FDelayedAutoRegisterHelper::FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase Phase, TFunction<void()> RegistrationFunction, const bool bRerunOnLiveCodingReload)
	: FDelayedAutoRegisterHelper(Phase, nullptr, MoveTemp(RegistrationFunction), bRerunOnLiveCodingReload)
{
}

FDelayedAutoRegisterHelper::FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase Phase, TFunction<void(const EDelayedRegisterRunPhase)> RegistrationFunction, const bool bRerunOnLiveCodingReload)
	: FDelayedAutoRegisterHelper(Phase, nullptr, MoveTemp(RegistrationFunction), bRerunOnLiveCodingReload)
{
}

FDelayedAutoRegisterHelper::FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase Phase, const ANSICHAR* ModuleName, TFunction<void()> RegistrationFunction, const bool bRerunOnLiveCodingReload, EDelayedAutoRegisterMode Mode)
	: FDelayedAutoRegisterHelper(
		Phase,
		ModuleName,
		[RegistrationFunction](const EDelayedRegisterRunPhase) { RegistrationFunction(); },
		bRerunOnLiveCodingReload,
		Mode)
{
}

FDelayedAutoRegisterHelper::FDelayedAutoRegisterHelper(
	EDelayedRegisterRunPhase Phase,
	const ANSICHAR* ModuleName,
	TFunction<void(const EDelayedRegisterRunPhase)> RegistrationFunction,
	const bool bRerunOnLiveCodingReload,
	EDelayedAutoRegisterMode Mode)
{
	using namespace UE::DelayedAutoRegister::Private;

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
		FRegistration Registration{ Phase, MoveTemp(RegistrationFunction), ModuleName, Mode };
		if (!GModuleLibraryLoadStack.IsEmpty() && IsInGameThread())
		{
			Registration.LoadedWithLibraryOf = GModuleLibraryLoadStack.Last();
			GRegistrationsDeferredByLibraryLoad.Add(MoveTemp(Registration));
		}
		else
		{
			RunOrHold(MoveTemp(Registration));
		}
	}
	else if (Phase < EDelayedRegisterRunPhase::NumRunOncePhases)
	{
		GetDelayedAutoRegisterDelegate(Phase).AddLambda(
			[Registration = FRegistration{ Phase, MoveTemp(RegistrationFunction), ModuleName, Mode }](const EDelayedRegisterRunPhase RunPhase) mutable
			{
				RunOrHold(MoveTemp(Registration));
			});
	}
	else
	{
		GetDelayedAutoRegisterDelegate(Phase).AddLambda(MoveTemp(RegistrationFunction));
	}
}

namespace UE::DelayedAutoRegister::Private
{
	static void RunOrHold(FRegistration&& Registration)
	{
		if (IsModuleHoldActive() && IsInGameThread())
		{
			const FName ModuleName = FindModuleToWaitFor(Registration);
			if (!ModuleName.IsNone())
			{
				if (GModuleHold == EDelayedAutoRegisterModuleHold::On)
				{
					HoldRegistration(ModuleName, MoveTemp(Registration));
					return;
				}
				// ReportOnly records a copy and runs the registration as before
				HoldRegistration(ModuleName, FRegistration(Registration));
			}
		}

		Registration.Function(Registration.Phase);
	}
}

void FDelayedAutoRegisterHelper::SetModuleHold(EDelayedAutoRegisterModuleHold Hold)
{
	using namespace UE::DelayedAutoRegister::Private;

	check(IsInGameThread());
	ensureMsgf(GPhasesAlreadyRun.IsEmpty(), TEXT("SetModuleHold is called after a phase ran, so registrations of that phase weren't held"));
	GModuleHold = Hold;
	bModuleHoldSetByHost = true;
	if (Hold != EDelayedAutoRegisterModuleHold::Off)
	{
		StartTrackingModules();
	}
}

int32 FDelayedAutoRegisterHelper::LogHeldRegistrations(const TCHAR* When)
{
	using namespace UE::DelayedAutoRegister::Private;

	if (!IsModuleHoldActive())
	{
		return 0;
	}

	TArray<FName> ModuleNames;
	GHeldRegistrations.GetKeys(ModuleNames);
	ModuleNames.Sort(FNameLexicalLess());
	const TCHAR* Verb = GModuleHold == EDelayedAutoRegisterModuleHold::On ? TEXT("Held") : TEXT("Would hold");
	int32 NumHeld = 0;
	for (FName ModuleName : ModuleNames)
	{
		// A module with no StartupModule of its own that is only loaded as another library's import is never started by
		// name, so its registrations should leave the module out
		const bool bKnownModule = FModuleManager::Get().ModuleExists(*ModuleName.ToString());
		for (const FRegistration& Registration : GHeldRegistrations[ModuleName])
		{
			UE_LOGF(LogDelayedAutoRegister, Display, "%ls at %ls: phase=%ls module=%ls%ls", Verb, When,
				LexToString(Registration.Phase), *ModuleName.ToString(), bKnownModule ? TEXT("") : TEXT(" (unknown module)"));
			++NumHeld;
		}
	}
	UE_LOGF(LogDelayedAutoRegister, Display, "%ls at %ls: %d registration(s) for %d module(s) that haven't started", Verb, When, NumHeld, ModuleNames.Num());
	return NumHeld;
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
		UE::DelayedAutoRegister::Private::ReadModuleHoldFromCommandLine();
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

	if (RunPhase == EDelayedRegisterRunPhase::EndOfEngineInit)
	{
		LogHeldRegistrations(TEXT("end of engine init"));
	}
}

bool FDelayedAutoRegisterHelper::HasCompletedEngineInitPhase(const EDelayedRegisterRunPhase Phase)
{
	return (GCompletedEngineInitPhases.load(std::memory_order_acquire) & (1u << (uint32)Phase)) != 0;
}
