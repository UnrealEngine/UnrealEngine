// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Shared low-level engine bring-up for the two Fuel entry paths:
//   * UnrealEditor.exe -fuel -> RunFuelBoot (Launch module, FuelBoot.cpp)
//   * standalone Fuel.exe    -> FFuel::Startup (FuelRuntime plugin)
// Those two live on opposite sides of the engine/plugin boundary and can't call into each other, and the
// program never links the Launch module — so the common bring-up lives here as a header-only function that
// each side compiles into its own translation unit and links against the engine modules it already has.
//
// FuelRuntimeAPI stays link-light: it never compiles this header itself, only the two includers do.
// Keep this header free of any symbol *defined* in FuelRuntimeAPI's .cpp (e.g. a DEFINE'd log
// category) — the Launch module references this module include-only (PrivateIncludePathModuleNames) without
// linking it, so an out-of-line symbol here would be an unresolved external in the editor build. (This is why
// pak-init failure uses checkf / LogTemp rather than a module-specific log category.)
//
// Scope: message-box suppression + platform/output-device setup + pak layer, then taskgraph + thread pools
// through the CoreUObject/Projects/AssetRegistry loads. The two mode differences are folded in via
// EFuelBootMode. The genuinely divergent, module-bound steps stay with each caller: the editor's
// command-line project resolution (LaunchSetGameName, a Launch symbol) as a pre-step, and the standalone's
// /Engine + /Game foreign-content remap (a plugin symbol) via the OnPostCoreUObjectLoaded hook. Callers must
// set the command line + project identity before calling this.

#include "CoreMinimal.h"

#if WITH_EDITOR
#include "Async/TaskGraphInterfaces.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/PackageLocalizationManager.h"
#include "Logging/LogSuppressionInterface.h"
#include "Internationalization/TextLocalizationManagerGlobals.h"
#include "IO/IoDispatcher.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/QueuedThreadPool.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "RenderingThread.h"
#include "RHIFeatureLevel.h"
#include "RHIGlobals.h"
#include "RHIShaderPlatform.h"
#include "RHIStrings.h"
#include "Serialization/BulkDataRegistry.h"
#include "Styling/StarshipCoreStyle.h"
#include "Templates/Function.h"
#include "UObject/PackageResourceManager.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectGlobals.h"
#endif // WITH_EDITOR

namespace UE::Fuel
{
	// Which entry point is driving the boot. Every difference between the two paths co-varies with this one
	// bit, so it (plus the two module-bound caller steps noted in the file header) is the entire parameterization.
	enum class EFuelBootMode : uint8
	{
		// UnrealEditor.exe -fuel. GuardedMain already tagged the game thread; content is loose in-tree
		// so a failed pak layer is non-fatal; no foreign-content remap (in-tree binary).
		EditorHost,
		// Standalone Fuel.exe. Nothing initialized yet; the install ships content in a pak so a failed
		// pak layer is fatal; the relocated binary remaps /Engine + /Game via the params hook.
		Standalone,
	};

	// Everything below is editor-only. Both real consumers compile with WITH_EDITOR (the editor DLL and the
	// Editor-type standalone target), so neither loses anything; gating keeps this header's editor-only engine
	// symbols (e.g. IBulkDataRegistry) from breaking game/client builds that pull in this module only for the
	// EFuelBootMode enum above (via IFuelRuntimeModule.h).
#if WITH_EDITOR
	// Per-phase timing sink; each caller wires this to its own timing table / log line.
	using FPhaseLogger = TFunctionRef<void(const TCHAR* Phase)>;

	struct FPrologueParams
	{
		// The raw incoming command line. BringUpFuel augments it (mode-specific: -nullrhi for both,
		// plus -ddc/-pakdir for Standalone) and publishes it via FCommandLine::Set, so callers pass their
		// unmodified command line here. A caller that must read the command line earlier publishes it
		// itself via BuildFuelCommandLine and still passes the raw line here.
		FString CommandLine;

		// Run after CoreUObject is loaded + FCoreDelegates::OnInit broadcast, before Projects/AssetRegistry.
		// The standalone program remaps /Engine + /Game foreign-content mount points here (plugin-side code
		// the Launch module can't see); the editor passes an empty hook.
		//
		// Owning TFunction, NOT TFunctionRef: this struct is aggregate-initialized from a temporary lambda
		// and then outlives that full-expression (passed to BringUpFuel on a later statement), so a
		// non-owning ref would dangle for any stateful closure. TFunction copies the callable.
		TFunction<void()> OnPostCoreUObjectLoaded;
	};

	// Common low-level bring-up shared by the editor fast-boot and the standalone program; mirrors the
	// equivalent middle of FEngineLoop::PreInit. GThreadPool is created here.
	/**
	 * The effective command line for a boot mode. Both modes force -nullrhi (headless, never render);
	 * the standalone install also layers its pak DDC and content-pak directory.
	 *
	 * Split out so a caller that must read the command line before BringUpFuel - resolving a
	 * short project name goes through FUProjectDictionary, which reads a file, which notifies the
	 * loading state, which reads FCommandLine - can publish the same string this would, without the two
	 * drifting. Such a caller sets it and BringUpFuel then sets it again, identically.
	 *
	 * Publish the whole line, never a provisional one: FApp::CanEverRender caches whether -nullrhi is
	 * present in a function-local static on first call, so a line missing it poisons that answer for
	 * the life of the process.
	 */
	inline FString BuildFuelCommandLine(EFuelBootMode Mode, const TCHAR* InCommandLine)
	{
		FString CommandLine = InCommandLine;
		CommandLine += TEXT(" -nullrhi");
		if (Mode == EFuelBootMode::Standalone)
		{
			CommandLine += TEXT(" -ddc=(ProjectPak,EnginePak,Local)");
			const FString InstallPaksDir = FPaths::ConvertRelativePathToFull(
				FPaths::Combine(FPlatformProcess::BaseDir(), TEXT("../../Programs/Fuel/Content/Paks")));
			CommandLine += FString::Printf(TEXT(" -pakdir=\"%s\""), *InstallPaksDir);
		}
		return CommandLine;
	}

	inline void BringUpFuel(EFuelBootMode Mode, const FPrologueParams& Params, FPhaseLogger LogPhase)
	{
		// Publish the effective command line before anything reads FCommandLine (e.g. pak init below).
		// Callers pass their unmodified command line via Params; one that already published it through
		// BuildFuelCommandLine sets the identical string here.
		FCommandLine::Set(*BuildFuelCommandLine(Mode, *Params.CommandLine));

		// Every module's registrations are made, but only the modules this boot starts should run theirs. Registrations
		// that name their module wait for its StartupModule, so every phase can run without running the registrations
		// of modules that never start. Before the first phase, which is next.
		FDelayedAutoRegisterHelper::SetModuleHold(EDelayedAutoRegisterModuleHold::On);
		FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StartOfEnginePreInit);

		// Headless: suppress the OS message box the standalone exe would otherwise pop on a failed check/ensure.
		// The editor host leaves its own dialog behavior untouched.
		if (Mode == EFuelBootMode::Standalone)
		{
			if (IConsoleVariable* DisableMsgBox = IConsoleManager::Get().FindConsoleVariable(TEXT("WindowsPlatform.DisableMessageBox")))
			{
				DisableMsgBox->Set(true, ECVF_SetByCode);
			}
		}

		// Platform + output-device bring-up (project identity is already set by the caller).
		FMemory::SetupTLSCachesOnCurrentThread();
		FPlatformMisc::SetUTF8Output();
		FPlatformOutputDevices::SetupOutputDevices();
		GLog->SetCurrentThreadAsPrimaryThread();
		GLog->EnableBacklog(true);
		// FDebug::ProcessFatalError logs the assertion and its callstack only through GError, so without it a fatal
		// exits with nothing in the log
		GError = FPlatformOutputDevices::GetError();
		// FScopedSlowTask (plugin discovery, module loading, ...) pushes onto the feedback context's scope
		// stack, so GWarn must point at a real context or the first slow task crashes.
		GWarn = FPlatformOutputDevices::GetFeedbackContext();

		// Only when a trace is asked for: setting up the tracer costs ~80-125ms of startup even when it records
		// nothing. After the output devices, as in FEngineLoop: the trace worker thread can log from the start. No
		// TryAutoConnect: a trace server that happens to be running locally shouldn't start a trace nobody asked for.
		const TCHAR* const TraceCommandLine = FCommandLine::Get();
		const bool bTraceRequested = FParse::Param(TraceCommandLine, TEXT("trace")) || FCString::Strifind(TraceCommandLine, TEXT("-trace="))
			|| FParse::Param(TraceCommandLine, TEXT("tracefile")) || FCString::Strifind(TraceCommandLine, TEXT("-tracefile="))
			|| FCString::Strifind(TraceCommandLine, TEXT("-tracehost"));
		if (bTraceRequested)
		{
			FTraceAuxiliary::Initialize(TraceCommandLine);
		}

		// Layer pak support over the base platform file. Must precede config init and the data-driven platform
		// scan below so both can read from the pak. Fatal for the standalone install (content exists only in
		// the pak); non-fatal for the editor (the in-tree tree always has loose files to fall back on).
		if (IPlatformFile* PakPlatformFile = FPlatformFileManager::Get().GetPlatformFile(TEXT("PakFile")))
		{
			if (PakPlatformFile->Initialize(&FPlatformFileManager::Get().GetPlatformFile(), FCommandLine::Get()))
			{
				FPlatformFileManager::Get().SetPlatformFile(*PakPlatformFile);
			}
			else if (Mode == EFuelBootMode::Standalone)
			{
				UE_LOGF(LogTemp, Fatal, "PakFile platform-file layer failed to initialize (commandline: %ls)", FCommandLine::Get());
			}
			else
			{
				UE_LOGF(LogTemp, Warning, "Fuel: PakFile platform-file layer failed to initialize");
			}
		}
		FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::FileSystemReady);

		// Scans Engine/Config/**/DataDrivenPlatformInfo.ini via IFileManager exactly once and caches the file
		// list forever (FDataDrivenPlatformInfoRegistry). Must come after the pak layer above: the standalone
		// install's Config tree exists only inside the pak, so an earlier scan would permanently cache an empty
		// platform list and the target platform manager would later report "No target platforms found".
		FGenericDataDrivenShaderPlatformInfo::Initialize();
		LogPhase(TEXT("platform setup"));

		FTaskGraphInterface::Startup(FPlatformMisc::NumberOfWorkerThreadsToSpawn());
		FTaskGraphInterface::Get().AttachToThread(ENamedThreads::GameThread);

		// Match FEngineLoop::PreInit's editor thread-pool setup: GThreadPool is a concurrency-limited wrapper
		// over GLargeThreadPool (WITH_EDITOR-only, see QueuedThreadPool.h). A bare GThreadPool would leave
		// GLargeThreadPool null and trip check(GLargeThreadPool != nullptr) in async paths like Interchange import.
		const int32 NumThreadsInThreadPool = FPlatformMisc::NumberOfWorkerThreadsToSpawn();
		GLargeThreadPool = new FQueuedLowLevelThreadPool();
		GThreadPool = new FQueuedThreadPoolWrapper(GLargeThreadPool, NumThreadsInThreadPool);
		FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::TaskGraphSystemReady);
		// FEngineLoop starts the stats system here; this boot doesn't, but runs the phase at the same point
		FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StatSystemReady);
		LogPhase(TEXT("taskgraph"));

		// The platform pre-init, as FEngineLoop runs it: before the config system, because it registers handlers for
		// config becoming ready, such as the one that writes the project's crash report client settings. It initializes
		// the crash context on every platform. On Unix it also sets up the crash report client slots, without which the
		// first ensure that launches the client waits forever for a free slot. On Windows it loads the bundled dbghelp
		// for callstacks and installs the pure virtual call handler; its message boxes are only for a screen below
		// 640x480 or a CPU without SSE4.2, where this can't run anyway.
		FPlatformMisc::PlatformPreInit();
		LogPhase(TEXT("platform pre-init"));

		FConfigCacheIni::InitializeConfigSystem();
		if (bTraceRequested)
		{
			FTraceAuxiliary::InitializePresets(TraceCommandLine);
		}

		// No RHI exists until rendering is first needed, and the RHI is what fills these. Content loaded before then
		// reads them (a lightmap asks whether its feature level is mobile), so set them as the null RHI would. After the
		// config system: on Linux the null RHI's format comes from the project's targeted RHIs. The RHI created later
		// sets its own.
		GMaxRHIShaderPlatform = ShaderFormatToLegacyShaderPlatform(FName(FPlatformMisc::GetNullRHIShaderFormat()));
		GMaxRHIFeatureLevel = GetMaxSupportedFeatureLevel(GMaxRHIShaderPlatform);
		GShaderPlatformForFeatureLevel[GMaxRHIFeatureLevel] = GMaxRHIShaderPlatform;
		LogPhase(TEXT("config"));

		// -LogCmds= and [Core.Log] are applied here and nowhere else: the only other caller reacts to that
		// section changing, so skipping this leaves both silently ignored rather than merely late. Needs the
		// config system, and runs before anything worth filtering is logged.
		FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();

		// With ICU enabled (the modular editor build), internationalization must be initialized before any
		// culture query or FICUInternationalization::AllowedCulturesFilter is null. Needs config only; the
		// localization cache that walks package dirs is populated after IPackageResourceManager, below.
		BeginInitTextLocalization();
		LogPhase(TEXT("localization init"));

		InitRenderingThread();
		LogPhase(TEXT("render thread"));

		const FIoStatus IoStatus = FIoDispatcher::Initialize();
		checkf(IoStatus.IsOk(), TEXT("Failed to init IoDispatcher: %s"), *IoStatus.ToString());
		IPackageResourceManager::Initialize();
		FIoDispatcher::InitializePostSettings();
		IBulkDataRegistry::Initialize();
		FStarshipCoreStyle::ResetToDefault(false);
		LogPhase(TEXT("io/resources"));

		// Built on first lookup, as in FEngineLoop. Package loads don't localize once GIsEditor is set, so nothing walks
		// the package directories at boot.
		FPackageLocalizationManager::Get().InitializeFromLazyCallback([](FPackageLocalizationManager& Manager)
		{
			Manager.InitializeFromDefaultCache();
		});

		// CDOs are created lazily on first GetDefault<T>(). Must precede the first LoadModule. Load-bearing:
		// eager CDO creation faults in the curated headless editor, so keep it lazy.
		SetPreCreateCompiledInClassDefaultObjects(false);
		RegisterModularObjectsProcessing();
		LogPhase(TEXT("uobject init"));

		FModuleManager::Get().LoadModule(TEXT("CoreUObject"));
		FCoreDelegates::OnInit.Broadcast();

		// Divergent, plugin-side: the standalone program remaps /Engine + /Game here. Empty for the editor.
		if (Params.OnPostCoreUObjectLoaded)
		{
			Params.OnPostCoreUObjectLoaded();
		}

		FModuleManager::Get().LoadModule(TEXT("Projects"));
		FModuleManager::Get().LoadModule(TEXT("AssetRegistry"));
		LogPhase(TEXT("core modules"));
	}
#endif // WITH_EDITOR
}
