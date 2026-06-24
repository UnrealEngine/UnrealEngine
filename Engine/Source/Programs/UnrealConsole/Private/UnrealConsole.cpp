// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealConsole.h"

#include "Commandlets/Commandlet.h"
#include "ContentStreaming.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Editor/EditorEngine.h"
#include "Elements/Framework/EngineElements.h"
#include "ForeignContentMount.h"
#include "GameplayTagsManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/Platform.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformStackWalk.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/PackageLocalizationManager.h"
#include "Materials/Material.h"
#include "MeshCardBuild.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Logging/LogSuppressionInterface.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Serialization/BulkDataRegistry.h"
#include "IO/IoDispatcher.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "IModelContextProtocolModule.h"
#include "MCP/UCMcpIntegration.h"
#include "MCP/UCHostToolset.h"
#include "MCP/UCAssetToolset.h"
#include "Serialization/DerivedData.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "Subsystems/ImportSubsystem.h"
#include "Styling/StarshipCoreStyle.h"
#include "UObject/CoreRedirects.h"
#include "UObject/PackageResourceManager.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogUnrealConsole);

// Records a startup timing sample. Desc is a 1-2 word label for the work done since the PREVIOUS
// LOG_TIME() call (i.e. it describes the lines of code above this one), printed against the delta.
#define LOG_TIME(Desc) StartupTimings.Add({ __LINE__, TEXT(Desc), (FPlatformTime::Seconds() - Start) * 1000.0 });

void FUnrealConsole::Startup(int32 ArgC, TCHAR* ArgV[])
{
	struct FTimingEntry { int32 Line; const TCHAR* Desc; double TimeMs; };
	TArray<FTimingEntry> StartupTimings;
	double Start = FPlatformTime::Seconds();

	LOG_TIME("start");

	FTaskTagScope Scope(ETaskTag::EGameThread);
	GGameThreadId = FPlatformTLS::GetCurrentThreadId();
	GIsGameThreadIdInitialized = true;

	// UnrealConsole is headless and must never attempt a modal dialog. On Windows,
	// MessageBoxExt synthesizes a real Win32 dialog from an embedded resource the
	// slim exported exe doesn't ship — CreateDialog fails (0x715) and a worker
	// thread that called it can crash. Force the engine's no-popup path so any
	// MessageBoxExt returns Cancel and logs the caption instead. Set by name: the
	// CVar lives in WindowsPlatformMisc.cpp's private namespace. No-op on Mac/Linux,
	// whose MessageBoxExt already degrades to the generic log-and-return path when
	// no GUI callback is registered (the headless case), so the CVar doesn't exist
	// there and FindConsoleVariable returns null.
	if (IConsoleVariable* DisableMsgBox = IConsoleManager::Get().FindConsoleVariable(TEXT("WindowsPlatform.DisableMessageBox")))
	{
		DisableMsgBox->Set(true, ECVF_SetByCode);
	}

	FString CommandLine = FCommandLine::BuildFromArgV(TEXT(""), ArgC, ArgV, TEXT(""));
	// force no RHI
	CommandLine += TEXT(" -nullrhi");
	// force no Zen
//	CommandLine += TEXT(" -nozen");
	CommandLine += TEXT(" -ddc=(ProjectPak,EnginePak,Local)");

	// When -projectdir points at a foreign project, the engine's hardcoded pak
	// search paths (<ProjectContent>/Paks, <ProjectSaved>/Paks, <EngineContent>/Paks)
	// don't include the install's own Programs/UnrealConsole/Content/Paks where
	// ExportUnrealConsole.bat puts UnrealConsole.pak. Without it the standalone
	// has no Engine/Config available and default-material resolution crashes.
	// Append a -pakdir= pointing at the binary's install location. FParse::Value
	// returns the first match, so any user-supplied -pakdir= still wins.
	{
		const FString InstallPaksDir = FPaths::ConvertRelativePathToFull(
			FPaths::Combine(FPlatformProcess::BaseDir(),
				TEXT("../../Programs/UnrealConsole/Content/Paks")));
		CommandLine += FString::Printf(TEXT(" -pakdir=\"%s\""), *InstallPaksDir);
	}
	FCommandLine::Set(*CommandLine);

	FString OverrideProjectDir;
	if (FParse::Value(*CommandLine, TEXT("projectdir="), OverrideProjectDir, false))
	{
		OverrideProjectDir = OverrideProjectDir.Replace(TEXT("\\"), TEXT("/"));
		if (!OverrideProjectDir.EndsWith(TEXT("/")))
		{
			OverrideProjectDir += TEXT("/");
		}
		FPlatformMisc::SetOverrideProjectDir(OverrideProjectDir);
	}

	// allow ini files, etc in a pak file
	IPlatformFile* PakFile = FPlatformFileManager::Get().GetPlatformFile(TEXT("PakFile"));
	// this is required to succeed or UnrealConsole won't run correctly, so fatal on failure
	if (!PakFile->Initialize(&FPlatformFileManager::Get().GetPlatformFile(), *CommandLine))
	{
		UE_LOGF(LogUnrealConsole, Fatal,
			"PakFile platform-file layer failed to initialize (commandline: %ls)", *CommandLine);
	}
	FPlatformFileManager::Get().SetPlatformFile(*PakFile);

	GLog->SetCurrentThreadAsPrimaryThread();
	GLog->EnableBacklog(true);
	GWarn = FPlatformOutputDevices::GetFeedbackContext();
#if PLATFORM_WINDOWS
	// Register a handler for Ctrl-C so we've effective signal handling from the outset.
	FWindowsPlatformMisc::SetGracefulTerminationHandler();
#endif // PLATFORM_WINDOWS

	FMemory::SetupTLSCachesOnCurrentThread();
	FPlatformMisc::SetUTF8Output();
	FGenericDataDrivenShaderPlatformInfo::Initialize();
	FApp::SetProjectName(TEXT("UnrealConsole"));
	FPlatformOutputDevices::SetupOutputDevices();
	LOG_TIME("platform setup");
	FTaskGraphInterface::Startup(FPlatformMisc::NumberOfWorkerThreadsToSpawn());
	FTaskGraphInterface::Get().AttachToThread(ENamedThreads::GameThread);
	GThreadPool = new FQueuedLowLevelThreadPool();
	FPackageLocalizationManager::Get().InitializeFromDefaultCache();
	LOG_TIME("taskgraph");
	FConfigCacheIni::InitializeConfigSystem();
	LOG_TIME("config");

	InitRenderingThread();
	LOG_TIME("render thread");

	// IoDispatcher must be live before IPackageResourceManager::Initialize(), so emit a fatal error
	// on failure. Further loading code will not work without it having initialized
	if (FIoStatus Status = FIoDispatcher::Initialize(); !Status.IsOk())
	{
		UE_LOGF(LogUnrealConsole, Fatal, "Failed to init IoDispatcher: %ls", *Status.ToString());
	}

	// init cvars
	IPackageResourceManager::Initialize();
	FIoDispatcher::InitializePostSettings();   // mirrors LaunchEngineLoop's second-phase init
	IBulkDataRegistry::Initialize();
	FStarshipCoreStyle::ResetToDefault(false);
	LOG_TIME("io/resources");

	// Skip proactive CDO construction. UClasses are still registered normally; CDOs are
	// created lazily on first GetDefault<T>() call, so any class actually used will work.
	// Must be set before RegisterModularObjectsProcessing() / first LoadModule().
	SetPreCreateCompiledInClassDefaultObjects(false);

	RegisterModularObjectsProcessing();
	LOG_TIME("uobject init");

	FModuleManager::Get().LoadModule(TEXT("CoreUObject"));
	FCoreDelegates::OnInit.Broadcast();

	// When this binary has no Engine/Content/ next to it (i.e. an exported
	// standalone install), remap /Engine/ to a foreign engine tree. Discovery
	// order (see DiscoverForeignEngineContentDir): asset-path hint wins when
	// supplied, then -enginedir=, then a walk up from -projectdir=. This
	// startup call passes no asset hint, so in practice only -enginedir= /
	// -projectdir= apply here; the asset-hint path is exercised by the
	// per-command call in UnrealConsoleRun.cpp. Doing this before
	// AssetRegistry loads ensures its initial mount-point view is correct, so
	// scans of /Engine work the same way as scans of /Game.
	UE::ForeignContent::MaybeRemapEngineMountPoint();

	// Likewise correct /Game/ for a relocated standalone export: a compiled-in project
	// module may have frozen the /Game mount to a binary-relative dir before -projectdir=
	// was applied. Must also precede the AssetRegistry load so its initial scan sees the
	// right project content root.
	UE::ForeignContent::MaybeRemapGameMountPoint();

	FModuleManager::Get().LoadModule(TEXT("Projects"));
	FModuleManager::Get().LoadModule("AssetRegistry");
	LOG_TIME("core modules");

	// Plugin discovery + content-mount registration. Has to run AFTER
	// AssetRegistry loads, so AR's OnContentPathMounted listener catches each
	// new mount and queues it for scanning (otherwise the mounts exist in
	// FPackageName but AR is blind to them). We use IPluginManager only for
	// the discovery walk — much faster than our manual recursive crawler —
	// and skip its enable-resolution step (which depends on .uproject load +
	// target rules we don't run). Every content-bearing plugin gets mounted
	// regardless of whether the project would have enabled it; for an
	// inspection/modify tool, over-mounting is cheaper than missing assets.
	{
		// IPluginManager walks FPaths::EngineDir() and FPaths::GetProjectFilePath()'s
		// parent for plugins. In our exported standalone install neither resolves to
		// a tree containing real plugin content — the binary's Engine/ is the empty
		// shipped Engine/Binaries+Programs scaffold, and we don't go through the
		// .uproject load path. Add the real engine and project Plugins dirs as
		// extra discovery roots so RefreshPluginsList sees something.
		TArray<FString> ExtraPluginRoots;
		FString ProjectDirArg;
		if (FParse::Value(*CommandLine, TEXT("projectdir="), ProjectDirArg, false))
		{
			const FString Plugins = FPaths::ConvertRelativePathToFull(FPaths::Combine(ProjectDirArg, TEXT("Plugins")));
			if (FPaths::DirectoryExists(Plugins))
			{
				ExtraPluginRoots.Add(Plugins);
			}
		}
		bool bAddedEnginePluginsRoot = false;
		FString EngineDirArg;
		if (FParse::Value(*CommandLine, TEXT("enginedir="), EngineDirArg, false))
		{
			const FString Plugins = FPaths::ConvertRelativePathToFull(FPaths::Combine(EngineDirArg, TEXT("Plugins")));
			if (FPaths::DirectoryExists(Plugins))
			{
				ExtraPluginRoots.Add(Plugins);
				bAddedEnginePluginsRoot = true;
			}
		}
		// Fall through to the projectdir walk-up whenever we didn't end up with
		// a usable Engine plugins root above — covers both "no -enginedir= was
		// passed" and "-enginedir= was passed but pointed somewhere that has
		// no Plugins/ subdir" (e.g. wrong directory level). 
		if (!bAddedEnginePluginsRoot && !ProjectDirArg.IsEmpty())
		{
			// Walk up from projectdir looking for a sibling Engine/Plugins.
			FString Cur = FPaths::ConvertRelativePathToFull(ProjectDirArg);
			while (!Cur.IsEmpty())
			{
				const FString Candidate = FPaths::Combine(Cur, TEXT("Engine"), TEXT("Plugins"));
				if (FPaths::DirectoryExists(Candidate))
				{
					ExtraPluginRoots.Add(Candidate);
					break;
				}
				const FString Parent = FPaths::GetPath(Cur);
				if (Parent == Cur) { break; }
				Cur = Parent;
			}
		}

		for (const FString& Root : ExtraPluginRoots)
		{
			UE_LOGF(LogUnrealConsole, Display, "IPluginManager: added search path %ls", *Root);
			IPluginManager::Get().AddPluginSearchPath(Root, /*bRefresh*/false);
		}

		const double T0 = FPlatformTime::Seconds();
		IPluginManager::Get().RefreshPluginsList();
		const double T1 = FPlatformTime::Seconds();
		int32 NumMounted = 0;
		const TArray<TSharedRef<IPlugin>> Discovered = IPluginManager::Get().GetDiscoveredPlugins();
		for (const TSharedRef<IPlugin>& Plugin : Discovered)
		{
			if (!Plugin->CanContainContent())
			{
				continue;
			}
			const FString ContentDir = Plugin->GetContentDir();
			if (!FPaths::DirectoryExists(ContentDir))
			{
				continue;
			}
			FPackageName::RegisterMountPoint(Plugin->GetMountedAssetPath(), ContentDir);
			UE::ForeignContent::MarkPluginMounted(
				Plugin->GetName(), FPaths::ConvertRelativePathToFull(ContentDir));
			++NumMounted;
		}
		const double T2 = FPlatformTime::Seconds();
		UE_LOGF(LogUnrealConsole, Display,
			"IPluginManager: discovered %d plugins in %.0fms, registered %d content mounts in %.0fms",
			Discovered.Num(), (T1 - T0) * 1000.0,
			NumMounted, (T2 - T1) * 1000.0);
	}
	LOG_TIME("plugin mounts");

	FModuleManager::Get().LoadModule(TEXT("UnrealEd"));

	LOG_TIME("unrealed");

	// DefaultMaterials expect to exist deep in some UMaterial code - and it's simpler to just make them point to a
	// fake material, instead of trying to change that code
	const FConfigSection* Section = GConfig->GetSection(TEXT("/Script/Engine.Engine"), false, GEngineIni);
	const TCHAR* MockMaterialName = TEXT("/Engine/Transient.MockDefaultMaterial");
	if (Section)
	{
		TArray<FString> KeysToSet;
		for (auto Pair : *Section)
		{
			FString Key = Pair.Key.ToString();
			if (Key.Contains(TEXT("Default")) && Key.Contains(TEXT("Material")) && !Key.Contains(TEXT("Color")))
			{
				KeysToSet.Add(Key);
			}
		}
		for (const FString& Key : KeysToSet)
		{
			GConfig->SetString(TEXT("/Script/Engine.Engine"), *Key, MockMaterialName, GEngineIni);
		}
	}
	UMaterial* MockMaterial = NewObject<UMaterial>(GetTransientPackage(), UMaterial::StaticClass(), TEXT("MockDefaultMaterial"), RF_Transient | RF_MarkAsRootSet);

	LOG_TIME("mock material");

	// load some other modules of note
	// Networking must be loaded before PythonScriptPlugin: with project configs
	// that set bRemoteExecution=True (FortniteGame does), PythonScriptPlugin's
	// FPythonScriptRemoteExecution::Start constructs an FIPv4Endpoint, which
	// asserts on the Networking module's CachedSocketSubsystem if Networking's
	// StartupModule hasn't run yet. Sockets is a transitive dep but listed
	// explicitly so the dependency is obvious to future readers.
	FModuleManager::Get().LoadModule(TEXT("Sockets"));
	FModuleManager::Get().LoadModule(TEXT("Networking"));
	FModuleManager::Get().LoadModule(TEXT("Engine"));
	// UAnimSequenceBase::PostLoad calls IAnimationDataControllerModule::GetController
	// via UAnimDataModel. Without this module loaded, GetModuleChecked returns a
	// reference-to-null and the vtable dispatch AVs. Hit when any AnimSequence is
	// PostLoad'd (e.g. as a transitive dependency of SkeletalMesh AR scans).
	FModuleManager::Get().LoadModule(TEXT("AnimationDataController"));
	// AnimBlueprint compilation (triggered via FScopedClassDependencyGather during
	// async package load) calls IModularFeatures::GetModularFeature<IPropertyAccessEditor>.
	// Same null-reference-dispatch pattern as above if the module isn't loaded.
	FModuleManager::Get().LoadModule(TEXT("PropertyAccessEditor"));
	LOG_TIME("engine modules");

	// Opt-in Perforce integration. Callers that need to write assets (e.g. the
	// asset-modify skill) pass `-p4` so UE's standard save path can auto-check-out
	// files via the user's existing p4 environment. Inspect-only sessions skip
	// this to avoid the SourceControl module load and provider handshake.
	if (FParse::Param(*CommandLine, TEXT("p4")))
	{
		// PerforceSourceControl is the plugin that registers the "Perforce" provider
		// via its StartupModule -> IModularFeatures::RegisterModularFeature. For this
		// to work in a Monolithic build, the plugin module must be listed as a
		// dependency in UnrealConsole.Build.cs so its IMPLEMENT_MODULE is linked in.
		// Without it, LoadModule below silently no-ops and SetProvider has nothing
		// to match against.
		FModuleManager::Get().LoadModule(TEXT("SourceControl"));
		FModuleManager::Get().LoadModule(TEXT("PerforceSourceControl"));
		ISourceControlModule::Get().SetProvider(FName(TEXT("Perforce")));

		// SetProvider selects the provider but deliberately does NOT connect
		// (it calls Init(bForceConnection=false) so the editor can defer the
		// synchronous handshake to a login dialog). UnrealConsole is headless, so
		// nobody completes that handshake and the connection never opens. We must
		// force it ourselves. Without this, IsEnabled() reports true (the Perforce
		// provider hardcodes it) while IsAvailable() is false, so auto-checkout on
		// save silently no-ops and SavePackage fails against the read-only file.
		const ISourceControlProvider::FInitResult InitResult =
			ISourceControlModule::Get().GetProvider().Init(ISourceControlProvider::EInitFlags::AttemptConnection);
		UE_LOGF(LogUnrealConsole, Display, "Source control: Perforce provider connection %ls",
			InitResult.bIsAvailable ? TEXT("established") : TEXT("FAILED (auto-checkout on save will not work)"));
	}
	LOG_TIME("source control");

	// @todo add all delayedautoregister phases?
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PreObjectSystemReady);
	ProcessNewlyLoadedUObjects();
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::ObjectSystemReady);
	LOG_TIME("uobject register");

	// Pre-init the GameplayTags manager on the game thread, before PythonScriptPlugin's parallel
	// type-wrapper generation runs. FPyWrapperTypeRegistry::GenerateWrappedClassType imports default
	// property values under a ParallelFor; FGameplayTag::ImportTextItem lazily calls
	// UGameplayTagsManager::Get(), whose InitializeManager() is an unguarded lazy singleton. Two
	// worker threads racing first-entry double-construct the manager (and trip the OnPostEngineInit
	// MTAccessDetector ensure). Forcing Get() here makes SingletonManager non-null up front so no
	// worker thread ever enters InitializeManager().
	UGameplayTagsManager::Get();
	LOG_TIME("gameplaytags");

	FModuleManager::Get().LoadModule(TEXT("PythonScriptPluginPreload"));
	FModuleManager::Get().LoadModule(TEXT("PythonScriptPlugin"));
	FModuleManager::Get().LoadModule(TEXT("InterchangeImport"));

	// this is just so we don't have to modify
	FModuleManager::Get().LoadModule(TEXT("TypedElementFramework"));
	RegisterEngineElements();
	LOG_TIME("python/elements");

	// MCP is only used by the -mcp run modes, so gate the module loads, MCP::Init(), and the full UClass
	// scan/registration on -mcp. Otherwise non-MCP invocations (-daemon, -interactive, -run=, the import
	// pipeline) would pay to load the MCP/HTTPServer/ToolsetRegistry modules and walk the entire UClass
	// table to register adapters that are never served. The command line is already set here. Mirror Run()'s
	// gate: -mcp is not serviced under -interactive (that loop blocks on stdin and never ticks), so skip it
	// there too — Run() likewise won't start the server in that case.
	const TCHAR* McpStartupCmdLine = FCommandLine::Get();
	if (FParse::Param(McpStartupCmdLine, TEXT("mcp")) && !FParse::Param(McpStartupCmdLine, TEXT("interactive")))
	{
		FModuleManager::Get().LoadModule(TEXT("HTTPServer"));
		FModuleManager::Get().LoadModule(TEXT("ToolsetRegistry"));
		FModuleManager::Get().LoadModule(TEXT("ModelContextProtocol"));
		FModuleManager::Get().LoadModule(TEXT("ModelContextProtocolEngine"));
		UE::UnrealConsole::MCP::Init();
		// Register every compiled-in toolset: UnrealConsole's own UCHost/UCAsset plus any engine Toolsets
		// plugin modules linked via Build.cs. Scanning (rather than listing classes explicitly) means newly
		// linked toolsets are picked up automatically. RegisterToolsetClass skips classes with no AICallable
		// tools, so abstract bases and non-tool UToolsetDefinition subclasses fall out on their own.
		for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
		{
			UClass* ToolsetClass = *ClassIt;
			if (ToolsetClass->HasAnyClassFlags(CLASS_Abstract))
			{
				continue;
			}
			if (ToolsetClass == UToolsetDefinition::StaticClass() || !ToolsetClass->IsChildOf(UToolsetDefinition::StaticClass()))
			{
				continue;
			}
			// Skip ToolsetRegistry's test fixtures (UFakeToolset*, UManifestBakerTestToolset, ...). They live in
			// the module's Private/Tests under unguarded UCLASS headers, so UHT registers them into every build
			// and this blanket scan would otherwise expose them as live MCP toolsets. The editor hides them via
			// its subsystem registry; we can't, so we filter by name. Scope the match to the ToolsetRegistry
			// package so a legitimate toolset elsewhere whose name happens to contain "Test"/"Fake" (e.g.
			// AutomationTestToolset, deliberately linked via Build.cs) is NOT filtered out.
			if (ToolsetClass->GetOutermost()->GetName() == TEXT("/Script/ToolsetRegistry"))
			{
				const FString ClassName = ToolsetClass->GetName();
				if (ClassName.Contains(TEXT("Test"), ESearchCase::CaseSensitive) ||
					ClassName.Contains(TEXT("Fake"), ESearchCase::CaseSensitive))
				{
					continue;
				}
			}
			UE::UnrealConsole::MCP::RegisterToolsetClass(ToolsetClass);
		}
	}
	LOG_TIME("mcp setup");

	// this oddly helps some checks in places
	GIsEditor = true;
	GIsImportingT3D = true;

	LOG_TIME("editor flags");

	// needed for either UStaticMesh::Build or UProceduralMeshComponent
	GCardRepresentationAsyncQueue = new FCardRepresentationAsyncQueue();

	FCoreDelegates::GetOnPostEngineInit().Broadcast();
	LOG_TIME("post-init");

	double PrevTimeMs = 0.0;
	for (const FTimingEntry& Entry : StartupTimings)
	{
		UE_LOGF(LogUnrealConsole, Display, ":::::: [%ls] Line %d, time: %.3fms (+%.3fms)", Entry.Desc, Entry.Line, Entry.TimeMs, Entry.TimeMs - PrevTimeMs);
		PrevTimeMs = Entry.TimeMs;
	}
}

void FUnrealConsole::Shutdown()
{
	RequestEngineExit(TEXT("Quitting"));

	// Tear down before module unload so route handles deregister against a live router.
	UE::UnrealConsole::MCP::Shutdown();
	if (IModelContextProtocolModule* MCP = IModelContextProtocolModule::Get())
	{
		MCP->StopServer();
	}

	FCoreDelegates::OnPreExit.Broadcast();
	FCoreDelegates::OnExit.Broadcast();


	GIsRunning = 0;
	GLogConsole = nullptr;


	FlushAsyncLoading();

	IBulkDataRegistry::Shutdown();
	IPackageResourceManager::Shutdown();
	FModuleManager::Get().UnloadModule("AssetRegistry", true);

	// Tear down IoDispatcher explicitly. Without this, GIoDispatcher gets destroyed at
	// global-destructor time — after CoreUObject and friends are already gone — and
	// hits use-after-free during teardown. LaunchEngineLoop does the equivalent at
	// LaunchEngineLoop.cpp:5269-5278.
#if WITH_ENGINE
	UE::DerivedData::IoStore::TearDownIoDispatcher();
#endif
	FIoDispatcher::Shutdown();

	// Stop the rendering thread.
	ShutdownRenderingThread();

	if (GCardRepresentationAsyncQueue != nullptr)
	{
		GCardRepresentationAsyncQueue->Shutdown();
		delete GCardRepresentationAsyncQueue;
		GCardRepresentationAsyncQueue = nullptr;
	}

	// Unload all modules.  Note that this doesn't actually unload the module DLLs (that happens at
	// process exit by the OS), but it does call ShutdownModule() on all loaded modules in the reverse
	// order they were loaded in, so that systems can unregister and perform general clean up.
	{
		SCOPED_BOOT_TIMING("UnloadModulesAtShutdown");
		FModuleManager::Get().UnloadModulesAtShutdown();
	}

	IStreamingManager::Shutdown();
	if (GThreadPool != nullptr)
	{
		GThreadPool->Destroy();
		delete GThreadPool;
		GThreadPool = nullptr;
	}

	// GLargeThreadPool and GBackgroundPriorityThreadPool aren't owned by this
	// program (some engine init code allocates them), so we only call their
	// Destroy() and trust whoever owns them to delete.
	if (GLargeThreadPool != nullptr)
	{
		GLargeThreadPool->Destroy();
	}

	if (GBackgroundPriorityThreadPool != nullptr)
	{
		GBackgroundPriorityThreadPool->Destroy();
	}

	FTaskGraphInterface::Shutdown();
}



// just make a fake FEngineLoop type since IMPLEMENT_APPLICATION uses it to make a global
using FEngineLoop = FUnrealConsole;
#if IS_PROGRAM
IMPLEMENT_APPLICATION(UnrealConsole, "UnrealConsole");
#elif defined(UE_PROJECT_NAME)
FEngineLoop GEngineLoop;
#else
IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultModuleImpl, UnrealConsole, "");
FEngineLoop GEngineLoop;
#endif

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
static LONG WINAPI UnrealConsoleCrashHandler(EXCEPTION_POINTERS* ExceptionInfo)
{
	static ANSICHAR StackTrace[65536];
	StackTrace[0] = 0;
	// MakeThreadContextWrapper wraps the CONTEXT* into the FWindowsThreadContextWrapper
	// that CaptureStackBackTrace requires — passing a raw CONTEXT* produces an empty trace.
	void* ContextWrapper = FPlatformStackWalk::MakeThreadContextWrapper(
		ExceptionInfo->ContextRecord, GetCurrentThread());
	FPlatformStackWalk::StackWalkAndDump(StackTrace, sizeof(StackTrace), 0, ContextWrapper);
	FPlatformStackWalk::ReleaseThreadContextWrapper(ContextWrapper);
	fprintf(stderr, "\n=== UnrealConsole Crash ===\nException: 0x%08lX at %p\n%s\n",
		ExceptionInfo->ExceptionRecord->ExceptionCode,
		ExceptionInfo->ExceptionRecord->ExceptionAddress,
		StackTrace);
	fflush(stderr);
	TerminateProcess(GetCurrentProcess(), 3);
	return EXCEPTION_CONTINUE_SEARCH;
}
#include "Windows/HideWindowsPlatformTypes.h"
#elif PLATFORM_UNIX
#include "Unix/UnixPlatformCrashContext.h"
static void UnrealConsoleCrashHandler(const FGenericCrashContext& GenericContext)
{
	static ANSICHAR StackTrace[65536];
	StackTrace[0] = 0;
	// Pass the context so CaptureStackBackTrace uses FirstCrashHandlerFrame for frame trimming.
	FPlatformStackWalk::StackWalkAndDump(StackTrace, sizeof(StackTrace), 0,
		const_cast<FGenericCrashContext*>(&GenericContext));
	const FUnixCrashContext& Context = static_cast<const FUnixCrashContext&>(GenericContext);
	fprintf(stderr, "\n=== UnrealConsole Crash ===\nSignal: %d\n%s\n", Context.Signal, StackTrace);
	fflush(stderr);
	_exit(3);
}
#elif PLATFORM_MAC
#include "Mac/MacPlatformCrashContext.h"
#include "unistd.h"
static void UnrealConsoleCrashHandler(const FGenericCrashContext& GenericContext)
{
	static ANSICHAR StackTrace[65536];
	StackTrace[0] = 0;
	FPlatformStackWalk::StackWalkAndDump(StackTrace, sizeof(StackTrace), 0,
		const_cast<FGenericCrashContext*>(&GenericContext));
	const FMacCrashContext& Context = static_cast<const FMacCrashContext&>(GenericContext);
	fprintf(stderr, "\n=== UnrealConsole Crash ===\nSignal: %d\n%s\n", Context.Signal, StackTrace);
	fflush(stderr);
	_exit(3);
}
#endif

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	int Result = 0;

#if PLATFORM_WINDOWS
	// Override the engine's crash handler so crashes print a callstack to stderr
	// instead of launching CrashReportClient. 
	::SetUnhandledExceptionFilter(UnrealConsoleCrashHandler);
#elif PLATFORM_UNIX || PLATFORM_MAC
	FPlatformMisc::SetCrashHandler(UnrealConsoleCrashHandler);
#endif

	GEngineLoop.Startup(ArgC, ArgV);
	Result = GEngineLoop.Run();
	GEngineLoop.Shutdown();
	return Result;
}
