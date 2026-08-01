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

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetExitRequestedHandler(FSimpleDelegate::CreateLambda([]()
		{
			RequestEngineExit(TEXT("ModularTestHub window closed"));
		}));
	}

	FGlobalTabmanager::Get()->SetApplicationTitle(NSLOCTEXT("ModularTestHub", "AppTitle", "Modular Test Hub"));

	const TSharedPtr<SDockTab> RunnerTab = FGlobalTabmanager::Get()->TryInvokeTab(FTabId("ModularTestRunnerWindow"));
	if (!RunnerTab.IsValid())
	{
		UE_LOGF(LogModularTestHub, Error, "Runner tab failed to spawn; exiting.");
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
