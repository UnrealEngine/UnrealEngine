// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestHubMain.h"

#include "RequiredProgramMainCPPInclude.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformSplash.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Docking/SDockTab.h"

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

int32 RunModularTestHub(const TCHAR* CommandLine)
{
	FTaskTagScope Scope(ETaskTag::EGameThread);
	FCommandLine::Set(CommandLine);

	const double BootStartSeconds = FPlatformTime::Seconds();

	FPlatformMisc::SetUBTTargetName(TEXT("ModularTestHub"));

	FPaths::SetProjectFilePath(FPaths::Combine(FPaths::EngineDir(), TEXT("Source/Programs/ModularTestHub/ModularTestHub.uproject")));

	int32 Result = GEngineLoop.PreInit(*FString::Printf(TEXT("\"%ls\" %ls"), *FPaths::GetProjectFilePath(), CommandLine));

	ON_SCOPE_EXIT
	{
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

	Result = GEngineLoop.Init();

	if (Result != 0)
	{
		UE_LOGF(LogModularTestHub, Error, "EngineLoop Init failed (%d).", Result);
		return Result;
	}

	if (GEditor != nullptr)
	{
		GEditor->SetMaxFPS(60);
	}

	// Register the game's plugin dir before the Runner opens; the test-config registry builds on the first tab invoke.
	FString TestProject;
	if (FParse::Value(FCommandLine::Get(), TEXT("-MTFProject="), TestProject))
	{
		const FString TestProjectDir = TestProject.EndsWith(TEXT(".uproject")) ? FPaths::GetPath(TestProject) : FPaths::Combine(FPaths::RootDir(), TestProject);
		const FString TestProjectPluginsDir = FPaths::Combine(TestProjectDir, TEXT("Plugins"));

		IPluginManager::Get().AddPluginSearchPath(TestProjectPluginsDir, true);
		UE_LOGF(LogModularTestHub, Display, "Discovering test plugins from '%ls'.", *TestProjectPluginsDir);
	}

	FPlatformSplash::Hide();

	// Without the Hub's own window the only windows left are the ones tests open, and closing those must not end the process.
	if (FSlateApplication::IsInitialized() && !bCommandLineRunRequested)
	{
		FSlateApplication::Get().SetExitRequestedHandler(FSimpleDelegate::CreateLambda([]()
		{
			RequestEngineExit(TEXT("ModularTestHub window closed"));
		}));
	}

	FGlobalTabmanager::Get()->SetApplicationTitle(NSLOCTEXT("ModularTestHub", "AppTitle", "Modular Test Hub"));

	// A live tab can mount plugins mid-run and re-register over the run's own filtered registration, so a command-line run gets no tab.
	if (bCommandLineRunRequested)
	{
		UE_LOGF(LogModularTestHub, Display, "Runner tab skipped for a command-line test run.");
	}
	else
	{
		const TSharedPtr<SDockTab> RunnerTab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId("ModularTestRunnerWindow"));
		if (!RunnerTab.IsValid())
		{
			UE_LOGF(LogModularTestHub, Error, "Runner tab failed to spawn; exiting.");
			return 1;
		}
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
