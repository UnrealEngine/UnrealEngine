// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularTestHubMain.h"

#include "RequiredProgramMainCPPInclude.h"

#include "ModularTestHubMainFrame.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ModuleDescriptor.h"
#include "Modules/ModuleManager.h"
#include "PluginReferenceDescriptor.h"
#include "Subsystems/AssetEditorSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogModularTestHub, Log, All);

#if IS_PROGRAM
IMPLEMENT_APPLICATION(ModularTestHub, "ModularTestHub");
#else
FEngineLoop GEngineLoop;
#endif

static bool IsModularTestRunRequested()
{
	const TCHAR* const Cmdline = FCommandLine::Get();

	FString RunValue;
	return FParse::Value(Cmdline, TEXT("ModularTest.Run="), RunValue) || FParse::Param(Cmdline, TEXT("ModularTest.RunAll"));
}

static void CollectMountOrder(const TSharedRef<IPlugin>& Plugin, TSet<FString>& Visited, TArray<TSharedRef<IPlugin>>& OutMountOrder)
{
	Visited.Add(Plugin->GetName());

	for (const FPluginReferenceDescriptor& Reference : Plugin->GetDescriptor().Plugins)
	{
		if (!Reference.bEnabled || Visited.Contains(Reference.Name))
		{
			continue;
		}

		const TSharedPtr<IPlugin> DependencyPlugin = IPluginManager::Get().FindPlugin(Reference.Name);

		if (!DependencyPlugin.IsValid())
		{
			if (!Reference.bOptional)
			{
				UE_LOGF(LogModularTestHub, Warning, "Dependency '%ls' of '%ls' is not discovered.", *Reference.Name, *Plugin->GetName());
			}

			Visited.Add(Reference.Name);
			continue;
		}

		if (DependencyPlugin->IsEnabled() || DependencyPlugin->IsMounted())
		{
			Visited.Add(Reference.Name);
			continue;
		}

		CollectMountOrder(DependencyPlugin.ToSharedRef(), Visited, OutMountOrder);
	}

	OutMountOrder.Add(Plugin);
}

static bool AreModulesAvailableForMount(const IPlugin& Plugin, FString& OutMissingModule)
{
	FModuleManager& ModuleManager = FModuleManager::Get();

	const FString BinariesDir = FPaths::Combine(Plugin.GetBaseDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory());

	static TSet<FString> RegisteredBinariesDirs;
	bool bAlreadyRegistered = false;
	RegisteredBinariesDirs.Add(BinariesDir, &bAlreadyRegistered);
	if (!bAlreadyRegistered)
	{
		ModuleManager.AddBinariesDirectory(*BinariesDir, Plugin.GetLoadedFrom() == EPluginLoadedFrom::Project);
	}

	for (const FModuleDescriptor& Module : Plugin.GetDescriptor().Modules)
	{
		if (Module.LoadingPhase == ELoadingPhase::None || !Module.IsLoadedInCurrentConfiguration() || ModuleManager.IsModuleLoaded(Module.Name))
		{
			continue;
		}

		if (!ModuleManager.ModuleExists(*Module.Name.ToString()))
		{
			OutMissingModule = Module.Name.ToString();
			return false;
		}
	}

	return true;
}

// Twin of UE::MTF::RequiresBootTimeLoad; the launch module links no plugin modules, so it cannot call the framework's copy.
static bool RequiresBootTimeLoad(const IPlugin& Plugin, FString& OutEarlyModule)
{
	for (const FModuleDescriptor& Module : Plugin.GetDescriptor().Modules)
	{
		if (Module.LoadingPhase == ELoadingPhase::None || !Module.IsLoadedInCurrentConfiguration())
		{
			continue;
		}

		if (Module.LoadingPhase < ELoadingPhase::Default)
		{
			OutEarlyModule = Module.Name.ToString();
			return true;
		}
	}

	return false;
}

// Twin of UE::MTF::AreMountedModulesLoaded; the mount reports success even when a module fails to load.
static bool AreMountedModulesLoaded(const IPlugin& Plugin, FString& OutUnloadedModule)
{
	for (const FModuleDescriptor& Module : Plugin.GetDescriptor().Modules)
	{
		if (Module.LoadingPhase == ELoadingPhase::None || !Module.IsLoadedInCurrentConfiguration())
		{
			continue;
		}

		if (!FModuleManager::Get().IsModuleLoaded(Module.Name))
		{
			OutUnloadedModule = Module.Name.ToString();
			return false;
		}
	}

	return true;
}

static void MountPluginsRequestedOnCommandLine()
{
	FString MountList;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-HubMountPlugins="), MountList))
	{
		return;
	}

	TArray<FString> RequestedNames;
	MountList.ParseIntoArray(RequestedNames, TEXT("+"));

	int32 MountedCount = 0;
	int32 SkippedCount = 0;

	for (const FString& RequestedName : RequestedNames)
	{
		const TSharedPtr<IPlugin> RootPlugin = IPluginManager::Get().FindPlugin(RequestedName);

		if (!RootPlugin.IsValid())
		{
			UE_LOGF(LogModularTestHub, Warning, "Mount '%ls': not discovered.", *RequestedName);
			SkippedCount++;
			continue;
		}

		if (RootPlugin->IsEnabled() || RootPlugin->IsMounted())
		{
			UE_LOGF(LogModularTestHub, Display, "Mount '%ls': already enabled.", *RequestedName);
			continue;
		}

		// Per-request walk: a dep skipped in an earlier abandoned chain must be re-considered here, not silently dropped.
		TSet<FString> Visited;
		TArray<TSharedRef<IPlugin>> MountOrder;
		CollectMountOrder(RootPlugin.ToSharedRef(), Visited, MountOrder);

		// A broken dependency poisons everything above it; abandoning the chain avoids the module-load error dialog.
		bool bChainBroken = false;

		for (const TSharedRef<IPlugin>& Plugin : MountOrder)
		{
			if (bChainBroken)
			{
				UE_LOGF(LogModularTestHub, Warning, "Mount '%ls': skipped, dependency below it was not mountable.", *Plugin->GetName());
				SkippedCount++;
				continue;
			}

			FString MissingModule;
			if (!AreModulesAvailableForMount(*Plugin, MissingModule))
			{
				UE_LOGF(LogModularTestHub, Warning, "Mount '%ls': module '%ls' is not built for this target.", *Plugin->GetName(), *MissingModule);
				SkippedCount++;
				bChainBroken = true;
				continue;
			}

			FString EarlyModule;
			if (RequiresBootTimeLoad(*Plugin, EarlyModule))
			{
				// Startup enablement cannot resolve project-tree plugins without a discovery flag; compose the full working relaunch.
				FString RelaunchHint = FString::Printf(TEXT("-EnablePlugins=%s"), *RequestedName);
				if (RootPlugin->GetLoadedFrom() == EPluginLoadedFrom::Project)
				{
					RelaunchHint = FString::Printf(TEXT("-HubPluginDir=\"%s\" %s"), *FPaths::ConvertRelativePathToFull(RootPlugin->GetBaseDir()), *RelaunchHint);
				}

				UE_LOGF(LogModularTestHub, Warning, "Mount '%ls': module '%ls' declares a pre-Default loading phase; relaunch with %ls instead.", *Plugin->GetName(), *EarlyModule, *RelaunchHint);
				SkippedCount++;
				bChainBroken = true;
				continue;
			}

			if (Plugin->GetDescriptor().bExplicitlyLoaded)
			{
				IPluginManager::Get().MountExplicitlyLoadedPlugin(Plugin->GetName());
			}
			else
			{
				IPluginManager::Get().MountNewlyCreatedPlugin(Plugin->GetName());
			}

			const TSharedPtr<IPlugin> MountedPlugin = IPluginManager::Get().FindPlugin(Plugin->GetName());
			bool bMounted = MountedPlugin.IsValid() && MountedPlugin->IsEnabled() && MountedPlugin->IsMounted();

			FString UnloadedModule;
			if (bMounted && !AreMountedModulesLoaded(*MountedPlugin, UnloadedModule))
			{
				bMounted = false;
			}

			if (bMounted && MountedPlugin->CanContainContent())
			{
				if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
				{
					AssetRegistry->ScanPathsSynchronous({ MountedPlugin->GetMountedAssetPath() });
				}
			}

			if (bMounted)
			{
				UE_LOGF(LogModularTestHub, Display, "Mount '%ls': mounted.", *Plugin->GetName());
			}
			else
			{
				UE_LOGF(LogModularTestHub, Warning, "Mount '%ls': FAILED%ls%ls.", *Plugin->GetName(), UnloadedModule.IsEmpty() ? TEXT("") : TEXT(", module never loaded: "), *UnloadedModule);
			}

			if (bMounted)
			{
				MountedCount++;
			}
			else
			{
				SkippedCount++;
				bChainBroken = true;
			}
		}
	}

	UE_LOGF(LogModularTestHub, Display, "HubMountPlugins: %d mounted, %d skipped.", MountedCount, SkippedCount);
}

int32 RunModularTestHub(const TCHAR* CommandLine)
{
	FTaskTagScope Scope(ETaskTag::EGameThread);
	FCommandLine::Set(CommandLine);

	const double BootStartSeconds = FPlatformTime::Seconds();

	FPlatformMisc::SetUBTTargetName(*FApp::GetName());

	// Stock editor semantics: a project named on the command line passes straight through to PreInit.
	// A projectless launch gets the stub, which keeps engine-scope boots from probing the workspace for one.
	FString RequestedProjectFilePath;
	FString RequestedGameName;
	FString PreInitCommandLine(CommandLine);
	if (!ParseGameProjectFromCommandLine(CommandLine, RequestedProjectFilePath, RequestedGameName))
	{
		FPaths::SetProjectFilePath(FPaths::Combine(FPaths::EngineDir(), TEXT("Source/Programs/ModularTestHub/ModularTestHub.uproject")));
		PreInitCommandLine = FString::Printf(TEXT("\"%ls\" %ls"), *FPaths::GetProjectFilePath(), CommandLine);
	}

	// The marker rides the PreInit string because PreInit re-sets the process command line from it;
	// it lets hosted modules detect a hub without naming exes.
	PreInitCommandLine += TEXT(" -ModularTestHubHost");

	// The splash consumes the one foreground activation Windows grants a new process, leaving the main frame
	// behind the launching shell; a game scope boots long enough to need the splash as its progress feedback.
	if (RequestedGameName.IsEmpty())
	{
		PreInitCommandLine += TEXT(" -NoSplash");
	}

	// Startup enablement (-EnablePlugins=) resolves during PreInit; the env var is the discovery lever PreInit honors.
	FString EarlyPluginDir;
	if (FParse::Value(CommandLine, TEXT("-HubPluginDir="), EarlyPluginDir))
	{
		FString PluginPathsValue = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_ADDITIONAL_PLUGIN_PATHS"));
		if (!PluginPathsValue.IsEmpty())
		{
			PluginPathsValue += TEXT(";");
		}
		PluginPathsValue += EarlyPluginDir;

		FPlatformMisc::SetEnvironmentVar(TEXT("UE_ADDITIONAL_PLUGIN_PATHS"), *PluginPathsValue);
	}

	int32 Result = GEngineLoop.PreInit(*PreInitCommandLine);

	ON_SCOPE_EXIT
	{
		// Early returns reach here with the flag unset, and shutdown paths poll it to stop work.
		RequestEngineExit(TEXT("ModularTestHub shutdown"));
		GEngineLoop.Exit();
	};

	if (Result != 0)
	{
		UE_LOGF(LogModularTestHub, Error, "EngineLoop PreInit failed (%d).", Result);
		return Result;
	}

	if (IsEngineExitRequested())
	{
		return Result;
	}

	const bool bCommandLineRunRequested = IsModularTestRunRequested();

	// The run's own completion is the only thing that ends a tabless boot, and that exit is gated on -Unattended.
	if (bCommandLineRunRequested && !FParse::Param(FCommandLine::Get(), TEXT("Unattended")))
	{
		UE_LOGF(LogModularTestHub, Error, "A command-line test run requires -Unattended; without the Runner tab nothing would end the process.");
		FPlatformMisc::RequestExitWithStatus(true, 1);

		return 1;
	}

	// The scope in the title is the only way to tell two hub windows apart on a taskbar.
	const FText ScopeTitle = RequestedGameName.IsEmpty()
		? NSLOCTEXT("ModularTestHub", "AppTitleEngine", "Modular Test Hub - Engine")
		: FText::Format(NSLOCTEXT("ModularTestHub", "AppTitleProject", "Modular Test Hub - {0}"), FText::FromString(RequestedGameName));

	// Registered before EditorInit so the stock boot seeds the hub's root window instead of the level editor layout.
	FModularTestHubMainFrame MainFrameProvider(ScopeTitle);

	// The stock editor boot: every editor-global registration lands in the engine's own order.
	Result = EditorInit(GEngineLoop);

	// EditorInit returns 0 when the inner engine init fails; the exit request is the reliable failure signal.
	// The failed boot never reaches the editor-global setup EditorExit tears down, so only a booted editor arms it.
	if (Result != 0 || IsEngineExitRequested())
	{
		UE_LOGF(LogModularTestHub, Error, "EditorInit failed (%d).", Result);
		return Result != 0 ? Result : 1;
	}

	ON_SCOPE_EXIT
	{
		EditorExit();
	};

	if (GEditor != nullptr)
	{
		GEditor->SetMaxFPS(60);

		// Showing the frame queued a deferred restore of the user's previously open asset editors; a test host wants none of that.
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->SetAutoRestoreAndDisableSavingOverride(false);
	}

	// TraceInsights profiler managers re-enable the message log display whenever they initialize, which can land mid-run; the popup CVar wins over that, and failures surface in the run report.
	if (IConsoleVariable* DisableMessageLogPopup = IConsoleManager::Get().FindConsoleVariable(TEXT("MessageLog.DisablePopup")))
	{
		DisableMessageLogPopup->Set(true);
	}

	MountPluginsRequestedOnCommandLine();

	// Without the Hub's own window the only windows left are the ones tests open, and closing those must not end the process.
	if (FSlateApplication::IsInitialized() && !bCommandLineRunRequested)
	{
		FSlateApplication::Get().SetExitRequestedHandler(FSimpleDelegate::CreateLambda([]()
		{
			RequestEngineExit(TEXT("ModularTestHub window closed"));
		}));
	}

	// A live tab can mount plugins mid-run and re-register over the run's own filtered registration, so a command-line run gets no tab.
	if (bCommandLineRunRequested)
	{
		UE_LOGF(LogModularTestHub, Display, "Runner tab skipped for a command-line test run.");
	}
	else if (!MainFrameProvider.InstallRunnerTab().IsValid())
	{
		UE_LOGF(LogModularTestHub, Error, "Main frame or runner tab failed to spawn; exiting.");
		return 1;
	}

	TArray<FString> EnabledNames;
	for (const TSharedRef<IPlugin>& EnabledPlugin : IPluginManager::Get().GetEnabledPlugins())
	{
		EnabledNames.Add(EnabledPlugin->GetName());
	}

	UE_LOGF(LogModularTestHub, Display, "Enabled plugins (%d): %ls", EnabledNames.Num(), *FString::Join(EnabledNames, TEXT(", ")));
	UE_LOGF(LogModularTestHub, Display, "Interactive %.2fs after launch.", FPlatformTime::Seconds() - BootStartSeconds);

	while (!IsEngineExitRequested())
	{
		GEngineLoop.Tick();
	}

	return Result;
}
