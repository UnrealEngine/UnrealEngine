// Copyright Epic Games, Inc. All Rights Reserved.

// A custom fast boot path for UnrealEditor.exe, reached via the -unrealconsole command-line switch
// that allows modular editor builds to act like UnrealConsole.exe. It loads fewer modules, does
// not start up GEngine/GEditor/GUnrealEd, and generally skips a lot of initialization and loading.
// It allows for editor code to be ready run in a couple of seconds.
// It is only used in editor builds, so we wrap it all in WITH_EDITOR, and shares most startup code
// with UnrealConsole, but there are some differences for modular/monolithic, etc. See:
//   UE::UnrealConsole::BringUpUnrealConsole

#if WITH_EDITOR

#include "CoreMinimal.h"

#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/UProjectInfo.h"
#include "Modules/ModuleManager.h"

#include "IUnrealConsoleRuntimeModule.h"
#include "UnrealConsolePrologue.h"

DEFINE_LOG_CATEGORY_STATIC(LogUnrealConsoleBoot, Log, All);

// returns true when a project file path is set AND the .uproject actually exists on disk. 
static bool UnrealConsoleHasValidProjectFile()
{
	return FPaths::IsProjectFilePathSet()
		&& FPaths::FileExists(FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()));
}

int32 RunUnrealConsoleBoot(const TCHAR* InCmdLine)
{
	const double BootStart = FPlatformTime::Seconds();
	auto LogTime = [BootStart](const TCHAR* Phase)
	{
		UE_LOGF(LogUnrealConsoleBoot, Display, ":::::: [%ls] +%.1fms", Phase, (FPlatformTime::Seconds() - BootStart) * 1000.0);
	};

	// set the GameName - it must be here, not in the shared code, because this is Launch module code that the
	// shared code can't call
	{
		extern bool LaunchSetGameName(const TCHAR* InCmdLine, FString& OutGameProjectFilePathUnnormalized);
		FString ProjectFilePathUnnormalized;
		LaunchSetGameName(InCmdLine, ProjectFilePathUnnormalized);

		// handle short game names, like Lyra, and find the project file
		if (FApp::HasProjectName() && !UnrealConsoleHasValidProjectFile())
		{
			const FString ResolvedProjectFile = FUProjectDictionary::GetDefault().GetRelativeProjectPathForGame(
				FApp::GetProjectName(), FPlatformProcess::BaseDir());
			if (!ResolvedProjectFile.IsEmpty())
			{
				FPaths::SetProjectFilePath(ResolvedProjectFile);
			}
		}
	}

	// run the shared UnrealConsole startup functionality
	// since a failed pak layer is non-fatal (the in-tree tree always has loose files to fall back on), and there is no 
	// need for foreign-content remap, the hook function is empty
	// this is in a header so we don't have to load a module too early
	UE::UnrealConsole::FPrologueParams PrologueParams{ /*CommandLine*/ InCmdLine, /*OnPostCoreUObjectLoaded*/ {} };
	UE::UnrealConsole::BringUpUnrealConsole(UE::UnrealConsole::EUnrealConsoleBootMode::EditorHost, PrologueParams, LogTime);

	// now that logging is active, handle bad project errors
	if (FApp::HasProjectName() && !UnrealConsoleHasValidProjectFile())
	{
		UE_LOGF(LogUnrealConsoleBoot, Error, "Could not resolve project '%ls' to a .uproject (checked the command line and every .uprojectdirs root). Pass the full path to the .uproject, or verify Engine/*.uprojectdirs.", 
			FApp::GetProjectName());
		GLog->Flush();
		RequestEngineExit(TEXT("UnrealConsole: unresolved project"));
		return 1;
	}

	// register every discovered plugin's binaries directory on the DLL search path BEFORE loading the UnrealConsole runtime 
	// module, so its DLL (and the plugin DLLs it load-time-links), resolve. 
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		const FString PluginBinaries = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory());
		FModuleManager::Get().AddBinariesDirectory(*PluginBinaries, Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project);
	}
	LogTime(TEXT("plugin binaries dirs"));

	// now perform the actual UnrealConsole run, which lives in the Runtime module
	if (IUnrealConsoleRuntimeModule* Runtime = FModuleManager::LoadModulePtr<IUnrealConsoleRuntimeModule>(TEXT("UnrealConsoleRuntime")))
	{
		const int32 RunResult = Runtime->RunConsole(FCommandLine::Get(), UE::UnrealConsole::EUnrealConsoleBootMode::EditorHost);
		RequestEngineExit(TEXT("UnrealConsole run complete"));
		return RunResult;
	}

	UE_LOGF(LogUnrealConsoleBoot, Warning, "UnrealConsoleRuntime module not available — nothing to run");
	RequestEngineExit(TEXT("UnrealConsole complete, no UnrealConsoleRuntime available"));
	return 1;
}

#endif // WITH_EDITOR
