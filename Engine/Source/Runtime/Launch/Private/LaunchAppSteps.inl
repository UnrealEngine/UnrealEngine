// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// The middle of FEngineLoop::PreInitPreStartupScreen as step tables: what runs before FEngineLoop::AppInit, AppInit
// itself, and what runs after it up to the engine steps. A table runs top to bottom.

#if UE_LAUNCH_RENDER_STEPS
// LaunchLoop.cpp has these includes for Engine builds only
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Scalability.h"
#endif

#if WITH_ENGINE
// The modules, config and plugins loaded before the FPlatformSplash::Show() call below take many seconds in a large editor build
static void ShowEarlySplash(UE::MainLoop::FContext& Context)
{
	const FLaunchMode& Mode = *Context.Find<FLaunchMode>(GLaunchModeStep);
	if (Mode.bHasEditorToken && FPlatformProcess::SupportsMultithreading() && !FParse::Param(FCommandLine::Get(), TEXT("RenderOffScreen")))
	{
		SCOPED_BOOT_TIMING("FPlatformSplash::ShowEarly()");
		FPlatformSplash::ShowEarly();
	}
}
#endif // WITH_ENGINE

// Load Core modules required for everything else to work (needs to be loaded before InitializeRenderingCVarsCaching)
static void LoadCoreModules(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("LoadCoreModules");
	if (!GEngineLoop.LoadCoreModules())
	{
		UE_LOGF(LogInit, Error, "Failed to load Core modules.");
		// We will crash at some point. Try to reach log initialization to record the buffered logs and then exit.
		GLaunch.bErrorExitAfterSettingUpLogging = true;
	}
}

static void RecordEarlyReads(UE::MainLoop::FContext&)
{
	GLaunch.PreInit.bDumpEarlyConfigReads = FParse::Param(FCommandLine::Get(), TEXT("DumpEarlyConfigReads"));
	GLaunch.PreInit.bDumpEarlyPakFileReads = FParse::Param(FCommandLine::Get(), TEXT("DumpEarlyPakFileReads"));
	GLaunch.PreInit.bForceQuitAfterEarlyReads = FParse::Param(FCommandLine::Get(), TEXT("ForceQuitAfterEarlyReads"));

	if (GLaunch.PreInit.bDumpEarlyConfigReads)
	{
		UE::ConfigUtilities::RecordConfigReadsFromIni();
	}

	if (GLaunch.PreInit.bDumpEarlyPakFileReads)
	{
		RecordFileReadsFromPaks();
	}

#if WITH_CONFIG_PATCHING
	GLaunch.PreInit.bWithConfigPatching = true;
	UE_LOGF(LogInit, Verbose, "Begin recording CVar changes for config patching.");

	UE::ConfigUtilities::RecordApplyCVarSettingsFromIni();
#endif
}

#if WITH_ENGINE
static void InitRenderingCVarsCaching(UE::MainLoop::FContext&)
{
	extern ENGINE_API void InitializeRenderingCVarsCaching();
	InitializeRenderingCVarsCaching();
}
#endif

#if WITH_EDITOR && WITH_ENGINE
// If we're running as a game or server but don't have a project, inform the user and exit.
static void RequireProjectFile(UE::MainLoop::FContext& Context)
{
	const FLaunchMode& Mode = *Context.Find<FLaunchMode>(GLaunchModeStep);
	if (Mode.bHasEditorToken == false && Mode.bHasCommandletToken == false)
	{
		if (!FPaths::IsProjectFilePathSet())
		{
			//@todo this is too early to localize
			FMessageDialog::Open(EAppMsgType::Ok, NSLOCTEXT("Engine", "UERequiresProjectFiles", "Unreal Engine games require a project file as the first parameter."));
			// We will crash at some point. Try to reach log initialization to record the buffered logs and then exit.
			GLaunch.bErrorExitAfterSettingUpLogging = true;
		}
	}
}
#endif

#if WITH_APPLICATION_CORE
// Get a pointer to the log output device
static void SetLogConsole(UE::MainLoop::FContext&)
{
	GLogConsole = GScopedLogConsole.Get();
}
#endif

static void InitCompression(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitCompression();
}

static void LoadPreInitModules(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("LoadPreInitModules");
	GEngineLoop.LoadPreInitModules();
}

#if WITH_ENGINE
#if CSV_PROFILER
static void InitCsvProfiler(UE::MainLoop::FContext&)
{
	FCsvProfiler::Get()->Init();
}
#endif

static void InitAppLifetimeEventCapture(UE::MainLoop::FContext&)
{
	AppLifetimeEventCapture::Init();
}

static void SetEditorWarn(UE::MainLoop::FContext& Context)
{
	if (Context.Find<FLaunchMode>(GLaunchModeStep)->bHasEditorToken)
	{
#if WITH_EDITOR
		GWarn = &UnrealEdWarn;
#else //WITH_EDITOR
		FMessageDialog::Open(EAppMsgType::Ok, NSLOCTEXT("Engine", "EditorNotSupported", "Editor not supported in this mode."));
		FPlatformMisc::RequestExit(false, TEXT("FEngineLoop::PreInitPreStartupScreen.bHasEditorToken"));
		// We will crash at some point. Try to reach log initialization to record the buffered logs and then exit.
		GLaunch.bErrorExitAfterSettingUpLogging = true;
#endif //WITH_EDITOR
	}
}

#if FRAMEPRO_ENABLED
static void InitFramePro(UE::MainLoop::FContext&)
{
	FFrameProProfiler::Initialize();
}
#endif
#endif // WITH_ENGINE

// Before FEngineLoop::AppInit: core modules, early read recording and what the editor needs to report a bad start.
static const UE::MainLoop::FStep GLaunchPreAppInitSteps[] =
{
#if WITH_ENGINE
	{ .Id = "Launch.EarlySplash", .Function = ShowEarlySplash },
#endif
	{ .Id = "Launch.CoreModules", .Function = LoadCoreModules },
	{ .Id = "Launch.EarlyReads", .Function = RecordEarlyReads },
#if WITH_ENGINE
	{ .Id = "Launch.RenderingCVarsCaching", .Function = InitRenderingCVarsCaching },
#endif
#if WITH_EDITOR && WITH_ENGINE
	{ .Id = "Launch.RequireProjectFile", .Function = RequireProjectFile },
#endif
#if WITH_APPLICATION_CORE
	{ .Id = "Launch.SetLogConsole", .Function = SetLogConsole },
#endif
	{ .Id = "Launch.Compression", .Function = InitCompression },
	{ .Id = "Launch.PreInitModules", .Function = LoadPreInitModules },
#if WITH_ENGINE
#if CSV_PROFILER
	{ .Id = "Launch.CsvProfilerInit", .Function = InitCsvProfiler },
#endif
	{ .Id = "Launch.AppLifetimeEventCapture", .Function = InitAppLifetimeEventCapture },
	{ .Id = "Launch.EditorWarn", .Function = SetEditorWarn },
#if FRAMEPRO_ENABLED
	{ .Id = "Launch.FramePro", .Function = InitFramePro },
#endif
#endif // WITH_ENGINE
};

static void InitPlatform(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitPlatform();
}

#if WITH_APPLICATION_CORE
static void PreInitPlatformApplication(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("FPlatformApplicationMisc::PreInit");
	FPlatformApplicationMisc::PreInit();
}
#endif

static void InitLogging(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitLogging();
}

// FEngineLoop::AppInitLoggingOnly: the start of AppInit, far enough to record the buffered logs.
static const UE::MainLoop::FStep GLaunchLoggingSteps[] =
{
	{ .Id = "Launch.Platform", .Function = InitPlatform },
#if WITH_APPLICATION_CORE
	{ .Id = "Launch.PlatformApplicationPreInit", .Function = PreInitPlatformApplication },
#endif
	{ .Id = "Launch.Logging", .Function = InitLogging },
};

static void InitConfig(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitConfig();
}

#if WITH_EDITOR
static void ReserveNameTable(UE::MainLoop::FContext&)
{
	if (GIsEditor)
	{
		int32 NumPreallocateNames = 0;
		GConfig->GetInt(TEXT("NameTable"), TEXT("PreallocateNames"), NumPreallocateNames, GEditorIni);
		int32 PreAllocateNameMB = 0;
		GConfig->GetInt(TEXT("NameTable"), TEXT("PreallocateNameMemoryMB"), PreAllocateNameMB, GEditorIni);
		if (NumPreallocateNames || PreAllocateNameMB)
		{
			FName::Reserve(PreAllocateNameMB * 1024 * 1024, NumPreallocateNames);
		}
	}
}
#endif

static void ApplyBootConfig(UE::MainLoop::FContext&)
{
	UE::MainLoop::ApplyBootConfig();
}

static constexpr UE::MainLoop::FStepId GEarliestPossiblePluginsStep("Launch.EarliestPossiblePlugins");

static void LoadEarliestPossiblePlugins(UE::MainLoop::FContext& Context)
{
	// Load "asap" plugin modules
	if (!UE::Projects::LoadModulesForPhase(ELoadingPhase::EarliestPossible))
	{
		Context.RequestExit(TEXT("Failed to load the earliest possible plugin modules"), 1);
		return;
	}
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::EarliestPossiblePluginsLoaded);
}

// Now that configs have been initialized, setup stack walking options
static void InitStackWalk(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("FPlatformStackWalk::Init");
	FPlatformStackWalk::Init();
}

static void InitLogTimes(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitLogTimes();
}

#if UE_EDITOR
//Standardize paths when deciding  if running the proper editor exe. 
void CleanUpPath(FString& InPath)
{
	//Converts to full path will also replace '\' with '/' and will collapse relative directories (C:\foo\..\bar to C:\bar)
	InPath = FPaths::ConvertRelativePathToFull(InPath);
	FPaths::RemoveDuplicateSlashes(InPath);
}

bool DoesCurrentTargetRequireUpgrade(const FString& EditorTargetFileName, FString& InTargetName)
{
	FTargetReceipt Receipt;

	if (!FPaths::FileExists(EditorTargetFileName))
	{
		return false;
	}

	// We do not return on Receipt.Read returning false, as Target upgrade requirements occur before a full target receipt can be emitted.
	// Only partial target receipts exist, of which the most important properties are BuildSettingsVersion && TargetBuildEnvironment.
	Receipt.Read(EditorTargetFileName);

	// Handle backwards compatibility before we added these properties to the receipt at 5.7.
	if (Receipt.BuildSettingsVersion.IsEmpty() || Receipt.TargetBuildEnvironment.IsEmpty())
	{
		UE_LOGF(
			LogInit,
			Log,
			"Unable to discern build settings version & build environment used for target - target may require upgrade. Target file: %ls",
			*EditorTargetFileName
		);
		return false;
	}

	InTargetName = Receipt.TargetName;
	const bool bIsShared = (Receipt.TargetBuildEnvironment == TEXT("Shared"));
	const bool bIsUpToDate = (Receipt.BuildSettingsVersion == FString::Printf(TEXT("V%d"), BuildSettings::GetLatestBuildSettingsVersion()));

	if (!bIsUpToDate && bIsShared)
	{
		UE_LOGF(
			LogInit,
			Warning,
			"Current target requires upgrade to V%d, as it is not a unique build environment. File: %ls, BuildSettingsVersion: %ls, TargetBuildEnvironment: %ls",
			BuildSettings::GetLatestBuildSettingsVersion(),
			*EditorTargetFileName,
			*Receipt.BuildSettingsVersion,
			*Receipt.TargetBuildEnvironment
		);

		return true;
	}

	return false;
}

bool DoesCurrentExecutableMatch(const FString& EditorTargetFileName)
{
	FTargetReceipt Receipt;
	if (!FPaths::FileExists(EditorTargetFileName) || !Receipt.Read(EditorTargetFileName))
	{
		return false;
	}

	// Returning false for -Cmd matches legacy behavior; do we want to change this?
	const bool bCheckLaunch_true = true, bCheckCmd_false = false;
	return Receipt.LaunchesCurrentExecutable(bCheckLaunch_true, bCheckCmd_false);
}

// A host that opens projects without being their editor (e.g. a test runner) builds the handoff out.
#ifndef UE_ALLOW_EDITOR_EXECUTABLE_HANDOFF
	#define UE_ALLOW_EDITOR_EXECUTABLE_HANDOFF 1
#endif

bool LaunchCorrectEditorExecutable(const FString& EditorTargetFileName)
{
#if !UE_ALLOW_EDITOR_EXECUTABLE_HANDOFF
	return false;
#else
	// Don't allow relaunching the executable if we're running some unattended scripted process.
	if(FApp::IsUnattended())
	{
		return false;
	}

	// Figure out the executable that we should be running
	FString LaunchExecutableName;
	if(EditorTargetFileName.Len() == 0)
	{
		LaunchExecutableName = FPlatformProcess::GenerateApplicationPath(TEXT("UnrealEditor"), FApp::GetBuildConfiguration());
		if(const TCHAR* ArchitectureSuffix = FPlatformProcess::GetArchitectureSuffix())
		{
			// GenerateApplicationPath does not add the architecture suffix; insert it where UBT places it, immediately before the extension.
			const FString Extension = FPaths::GetExtension(LaunchExecutableName, /*bIncludeDot*/ true);
			LaunchExecutableName.InsertAt(LaunchExecutableName.Len() - Extension.Len(), ArchitectureSuffix);
		}
	}
	else
	{
		FTargetReceipt Receipt;
		if(!FPaths::FileExists(EditorTargetFileName) || !Receipt.Read(EditorTargetFileName))
		{
			return false;
		}
		LaunchExecutableName = Receipt.Launch;
	}
	CleanUpPath(LaunchExecutableName);

	// Get the current executable name. Don't allow relaunching if we're running the console app.
	FString CurrentExecutableName = FPlatformProcess::ExecutablePath();
	if(FPaths::GetBaseFilename(CurrentExecutableName).EndsWith(TEXT("-Cmd")))
	{
		return false;
	}
	CleanUpPath(CurrentExecutableName);

	// Nothing to do if they're the same
	if(FPaths::IsSamePath(LaunchExecutableName, CurrentExecutableName))
	{
		return false;
	}

	// Relaunch the correct executable
	UE_LOGF(LogInit, Display, "Running incorrect executable for target (%ls). Launching %ls instead...", *CurrentExecutableName, *LaunchExecutableName);
	FPlatformProcess::CreateProc(*IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*LaunchExecutableName), FCommandLine::GetOriginal(), true, false, false, nullptr, 0, nullptr, nullptr, nullptr);
	return true;
#endif
}

#if !IS_MONOLITHIC
// Check whether the project or any of its plugins are missing or are out of date
static bool PrepareEditorProject()
{
	IProjectManager& ProjectManager = IProjectManager::Get();
	IPluginManager& PluginManager = IPluginManager::Get();

	if(!GIsBuildMachine && !FApp::IsUnattended() && FPaths::IsProjectFilePathSet() && !PluginManager.GetPreloadBinaries())
	{
		// Check all the plugins are present
		if(!PluginManager.AreRequiredPluginsAvailable())
		{
			return false;
		}

		// Find the editor target
		FString EditorTargetFileName;
		FString DefaultEditorTarget;
		bool bIsRunningExe = false;
		GConfig->GetString(TEXT("/Script/BuildSettings.BuildSettings"), TEXT("DefaultEditorTarget"), DefaultEditorTarget, GEngineIni);

		// If we have multiple targets for the same code, then try to find a target that matches the running executable.  Otherwise
		// we use the first matching target.
		for (const FTargetInfo& Target : FDesktopPlatformModule::Get()->GetTargetsForProject(FPaths::GetProjectFilePath()))
		{
			if (Target.Type == EBuildTargetType::Editor)
			{
				const TCHAR* ArchitectureSuffix = FPlatformProcess::GetArchitectureSuffix();

				FString ScratchEditorTargetFileName;
				if (FPaths::IsUnderDirectory(Target.Path, FPlatformMisc::ProjectDir()))
				{
					ScratchEditorTargetFileName = FTargetReceipt::GetDefaultPath(FPlatformMisc::ProjectDir(), *Target.Name, FPlatformProcess::GetBinariesSubdirectory(), FApp::GetBuildConfiguration(), ArchitectureSuffix);
				}
				else if (FPaths::IsUnderDirectory(Target.Path, FPaths::EngineDir()))
				{
					ScratchEditorTargetFileName = FTargetReceipt::GetDefaultPath(*FPaths::EngineDir(), *Target.Name, FPlatformProcess::GetBinariesSubdirectory(), FApp::GetBuildConfiguration(), ArchitectureSuffix);
				}

				if (DoesCurrentExecutableMatch(ScratchEditorTargetFileName))
				{
					EditorTargetFileName = MoveTemp(ScratchEditorTargetFileName);
					bIsRunningExe = true;
					break;
				}
				else if (DefaultEditorTarget.Len() == 0 || Target.Name == DefaultEditorTarget)
				{
					if (EditorTargetFileName.Len() == 0)
					{
						EditorTargetFileName = MoveTemp(ScratchEditorTargetFileName);
					}
				}
			}
		}

		// If we're not running the correct executable for the current target, and the listed executable exists, run that instead
		if (!bIsRunningExe && LaunchCorrectEditorExecutable(EditorTargetFileName))
		{
			return false;
		}

		// Check if we need to compile
		bool bNeedCompile = false;
		GConfig->GetBool(TEXT("/Script/UnrealEd.EditorLoadingSavingSettings"), TEXT("bForceCompilationAtStartup"), bNeedCompile, GEditorPerProjectIni);
		if(FParse::Param(FCommandLine::Get(), TEXT("SKIPCOMPILE")) || FParse::Param(FCommandLine::Get(), TEXT("MULTIPROCESS")))
		{
			bNeedCompile = false;
		}
		if(!bNeedCompile)
		{
			// Check if any of the target, project or plugin modules are out of date, and the user wants to compile them.
			FString targetName;
			bool TargetRequiresUpgrade = DoesCurrentTargetRequireUpgrade(EditorTargetFileName, targetName);

			if (TargetRequiresUpgrade)
			{
				FString TargetRequiresUpgradeMessage = FString::Printf(
					TEXT("The last build used an outdated BuildSettingsVersion, or the target still requires upgrading."
						"\n\nPlease upgrade %s.Target.cs:"
						"\n\n  Update the build settings version (Installed Engine Build & Source Build):"
						"\n    DefaultBuildSettings = BuildSettingsVersion.V%d;"
						"\n\n  OR"
						"\n\n  Declare a unique build environment (Source Build only):"
						"\n    BuildEnvironment = TargetBuildEnvironment.Unique;"
						"\n\nIf you have already updated the target, would you like to rebuild & open the project?"),
					*targetName,
					BuildSettings::GetLatestBuildSettingsVersion()
				);

				if (FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *TargetRequiresUpgradeMessage, TEXT("Target Upgrade Required")) == EAppReturnType::No)
				{
					return false;
				}
				
				// Rebuilding should update the target receipt file, and prevent subsequent checks.
				bNeedCompile = true;
			}

			TArray<FString> IncompatibleFiles;
			ProjectManager.CheckModuleCompatibility(IncompatibleFiles);

			TArray<FString> IncompatibleEngineFiles;
			PluginManager.CheckModuleCompatibility(IncompatibleFiles, IncompatibleEngineFiles);

			if (IncompatibleFiles.Num() > 0)
			{
				// Log the modules which need to be rebuilt
				for (int Idx = 0; Idx < IncompatibleFiles.Num(); Idx++)
				{
					UE_LOGF(LogInit, Warning, "Incompatible or missing module: %ls", *IncompatibleFiles[Idx]);
				}

				// Build the error message for the dialog box
				FString ModulesList = "The following modules are missing or built with a different engine version:\n\n";

				int NumModulesToDisplay = (IncompatibleFiles.Num() <= 20)? IncompatibleFiles.Num() : 15;
				for (int Idx = 0; Idx < NumModulesToDisplay; Idx++)
				{
					ModulesList += FString::Printf(TEXT("  %s\n"), *IncompatibleFiles[Idx]);
				}
				if(IncompatibleFiles.Num() > NumModulesToDisplay)
				{
					ModulesList += FString::Printf(TEXT("  (+%d others, see log for details)\n"), IncompatibleFiles.Num() - NumModulesToDisplay);
				}

				// If we're running with -stdout, assume that we're a non interactive process and about to fail
				if (FApp::IsUnattended() || FParse::Param(FCommandLine::Get(), TEXT("stdout")))
				{
					return false;
				}

				// If there are any engine modules that need building, force the user to build through the IDE
				if(IncompatibleEngineFiles.Num() > 0)
				{
					FString CompileForbidden = ModulesList + TEXT("\nEngine modules cannot be compiled at runtime. Please build through your IDE.");
					FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *CompileForbidden, TEXT("Missing Modules"));
					return false;
				}

				// Ask whether to compile before continuing
				FString CompilePrompt = ModulesList + TEXT("\nWould you like to rebuild them now?");
				if (FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *CompilePrompt, *FString::Printf(TEXT("Missing %s Modules"), FApp::GetProjectName())) == EAppReturnType::Yes)
				{
					bNeedCompile = true;
				}
				else
				{
					FString ProceedWithoutCompilePrompt = ModulesList + TEXT("\nWould you like to proceed anyway? Code and content that depends on these modules may not work correctly. Enter at your own risk.");
					if (FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *ProceedWithoutCompilePrompt, *FString::Printf(TEXT("Missing %s Modules"), FApp::GetProjectName())) == EAppReturnType::No)
					{
						return false;
					}
				}
			}
			else if(EditorTargetFileName.Len() > 0 && !FPaths::FileExists(EditorTargetFileName))
			{
				// Prompt to compile. The target file isn't essential, but we 
				if (FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *FString::Printf(TEXT("The %s file does not exist. Would you like to build the editor?"), *FPaths::GetCleanFilename(EditorTargetFileName)), TEXT("Missing target file")) == EAppReturnType::Yes)
				{
					bNeedCompile = true;
				}
			}
		}

		FEmbeddedCommunication::ForceTick(16);
		
		if(bNeedCompile)
		{
			// Try to compile it
			FFeedbackContext *Context = (FFeedbackContext*)FDesktopPlatformModule::Get()->GetNativeFeedbackContext();
			Context->BeginSlowTask(FText::FromString(TEXT("Starting build...")), true, true);
			ECompilationResult::Type CompilationResult = ECompilationResult::Unknown;
			bool bCompileResult = FDesktopPlatformModule::Get()->CompileGameProject(FPaths::RootDir(), FPaths::GetProjectFilePath(), Context, &CompilationResult);
			Context->EndSlowTask();

			// Check if we're running the wrong executable now
			if(bCompileResult && LaunchCorrectEditorExecutable(EditorTargetFileName))
			{
				return false;
			}

			// Check if we needed to modify engine files
			if (!bCompileResult && CompilationResult == ECompilationResult::FailedDueToEngineChange)
			{
				FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, TEXT("Engine modules are out of date, and cannot be compiled while the engine is running. Please build through your IDE."), TEXT("Missing Modules"));
				return false;
			}

			// Get a list of modules which are still incompatible
			TArray<FString> StillIncompatibleFiles;
			ProjectManager.CheckModuleCompatibility(StillIncompatibleFiles);

			TArray<FString> StillIncompatibleEngineFiles;
			PluginManager.CheckModuleCompatibility(StillIncompatibleFiles, StillIncompatibleEngineFiles);

			if(!bCompileResult || StillIncompatibleFiles.Num() > 0)
			{
				for (int Idx = 0; Idx < StillIncompatibleFiles.Num(); Idx++)
				{
					UE_LOGF(LogInit, Warning, "Still incompatible or missing module: %ls", *StillIncompatibleFiles[Idx]);
				}
				if (!FApp::IsUnattended())
				{
					FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *FString::Printf(TEXT("%s could not be compiled. Try rebuilding from source manually."), FApp::GetProjectName()), TEXT("Error"));
				}
				return false;
			}
		}
	}
	return true;
}

static void PrepareEditorProject(UE::MainLoop::FContext& Context)
{
	if (!PrepareEditorProject())
	{
		Context.RequestExit(TEXT("The editor project is missing, out of date or runs in another executable"), 1);
	}
}
#endif // !IS_MONOLITHIC
#endif // UE_EDITOR

// Put the command line and config info into the suppression system (before plugins start loading)
static void InitLogSuppression(UE::MainLoop::FContext&)
{
	FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();
}

#if WITH_APPLICATION_CORE && (PLATFORM_IOS || PLATFORM_TVOS)
// Now that the config system is ready, init the audio system.
static void InitAudioSession(UE::MainLoop::FContext&)
{
	[[IOSAppDelegate GetDelegate] InitializeAudioSession];
}
#endif

// Show log if wanted.
static void ShowLogConsole(UE::MainLoop::FContext&)
{
	if (GLogConsole && FParse::Param(FCommandLine::Get(), TEXT("LOG")))
	{
		GLogConsole->Show(true);
	}
}

	// NOTE: This is the earliest place to init the online subsystems (via plugins)
	// Code needs GConfigFile to be valid
	// Must be after FThreadStats::StartThread();
	// Must be before Render/RHI subsystem D3DCreate() for platform services that need D3D hooks like Steam
static void LoadPostConfigInitModules(UE::MainLoop::FContext& Context)
{
	SCOPED_BOOT_TIMING("Load pre-init plugin modules");
	UE_SCOPED_ENGINE_ACTIVITY(TEXT("Loading Plugins (PreInit)"));

	// Load "pre-init" plugin modules
	if (!UE::Projects::LoadModulesForPhase(ELoadingPhase::PostConfigInit))
	{
		Context.RequestExit(TEXT("Failed to load the PostConfigInit modules"), 1);
		return;
	}

	FEmbeddedCommunication::ForceTick(17);
}

// after the above has run we now have the REQUIRED set of engine .INIs  (all of the other .INIs)
// that are gotten from .h files' config() are not requires and are dynamically loaded when the .u files are loaded
static void InitErrorHandling(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitErrorHandling();
}

static void PrintStartupLog(UE::MainLoop::FContext&)
{
	UE::MainLoop::PrintStartupLog();
}

#if !UE_BUILD_SHIPPING
static void InitSession(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("FApp::InitializeSession");
	FApp::InitializeSession();
}
#endif

// Checks.
static_assert(sizeof(uint8) == 1);
static_assert(sizeof(int8) == 1);
static_assert(sizeof(uint16) == 2);
static_assert(sizeof(uint32) == 4);
static_assert(sizeof(uint64) == 8);
static_assert(sizeof(ANSICHAR) == 1);
static_assert(sizeof(TCHAR) == 2);
static_assert(sizeof(int16) == 2);
static_assert(sizeof(int32) == 4);
static_assert(sizeof(int64) == 8);
static_assert(sizeof(bool) == 1);
static_assert(sizeof(float) == 4);
static_assert(sizeof(double) == 8);

// Init list of common colors.
static void CreateColorMap(UE::MainLoop::FContext&)
{
	GColorList.CreateColorMap();
}

static void InitSmokeTests(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitSmokeTests();

	FEmbeddedCommunication::ForceTick(18);
}

// Init other systems.
static void BroadcastOnInit(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("FCoreDelegates::OnInit");
	FCoreDelegates::OnInit.Broadcast();

#if WITH_COREUOBJECT
	// Plugins keep their redirects in Config/CoreRedirects.ini, outside the config branches that InitUObject read.
	{
		SCOPED_BOOT_TIMING("ReadPluginCoreRedirects");
		TArray<FName> PluginNames;
		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
		{
			PluginNames.Add(FName(Plugin->GetName()));
		}
		FCoreRedirects::ReadRedirectsFromRegisteredPlugins(PluginNames);
	}
#endif

	FEmbeddedCommunication::ForceTick(19);
}

// FEngineLoop::AppInit after GLaunchLoggingSteps: config, the earliest plugins, error handling and the startup log.
static const UE::MainLoop::FStep GLaunchAppInitSteps[] =
{
	{ .Id = "Launch.Config", .Function = InitConfig },
#if WITH_EDITOR
	{ .Id = "Launch.NameTable", .Function = ReserveNameTable },
#endif
	{ .Id = "Launch.BootConfig", .Function = ApplyBootConfig },
	{ .Id = GEarliestPossiblePluginsStep, .Function = LoadEarliestPossiblePlugins },
	{ .Id = "Launch.StackWalk", .Function = InitStackWalk },
	{ .Id = "Launch.LogTimes", .Function = InitLogTimes },
#if UE_EDITOR && !IS_MONOLITHIC
	{ .Id = "Launch.EditorProject", .Function = PrepareEditorProject },
#endif
	{ .Id = "Launch.LogSuppression", .Function = InitLogSuppression },
#if WITH_APPLICATION_CORE && (PLATFORM_IOS || PLATFORM_TVOS)
	{ .Id = "Launch.AudioSession", .Function = InitAudioSession },
#endif
	{ .Id = "Launch.ShowLogConsole", .Function = ShowLogConsole },
	{ .Id = "Launch.PostConfigInitModules", .Function = LoadPostConfigInitModules },
	{ .Id = "Launch.ErrorHandling", .Function = InitErrorHandling },
	{ .Id = "Launch.StartupLog", .Function = PrintStartupLog },
#if !UE_BUILD_SHIPPING
	{ .Id = "Launch.Session", .Function = InitSession },
#endif
	{ .Id = "Launch.ColorMap", .Function = CreateColorMap },
	{ .Id = "Launch.SmokeTests", .Function = InitSmokeTests },
	{ .Id = "Launch.OnInit", .Function = BroadcastOnInit },
};

static void StartLogThread(UE::MainLoop::FContext&)
{
	UE::MainLoop::StartLogThread();
}

static void CreateIoThreadPool(UE::MainLoop::FContext&)
{
	if (FPlatformProcess::SupportsMultithreading())
	{
		{
			SCOPED_BOOT_TIMING("GIOThreadPool->Create");
			GIOThreadPool = FQueuedThreadPool::Allocate();
			int32 NumThreadsInThreadPool = FPlatformMisc::NumberOfIOWorkerThreadsToSpawn();
			if (FPlatformProperties::IsServerOnly())
			{
				NumThreadsInThreadPool = 2;
			}
			verify(GIOThreadPool->Create(NumThreadsInThreadPool, 96 * 1024, TPri_AboveNormal, TEXT("IOThreadPool")));
		}
	}

	FEmbeddedCommunication::ForceTick(1);
}

#if WITH_ENGINE
static void InitSystemSettings(UE::MainLoop::FContext& Context)
{
	const FLaunchMode& Mode = *Context.Find<FLaunchMode>(GLaunchModeStep);
	SCOPED_BOOT_TIMING("System settings and cvar init");
	// Initialize system settings before anyone tries to use it...
	GSystemSettings.Initialize(Mode.bHasEditorToken);

	// Apply renderer settings from console variables stored in the INI.
	UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.RendererSettings"), *GEngineIni, ECVF_SetByProjectSetting);
	UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.RendererOverrideSettings"), *GEngineIni, ECVF_SetByProjectSetting);
	UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.StreamingSettings"), *GEngineIni, ECVF_SetByProjectSetting);
	UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.GarbageCollectionSettings"), *GEngineIni, ECVF_SetByProjectSetting);
	UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/Engine.NetworkSettings"), *GEngineIni, ECVF_SetByProjectSetting);
#if WITH_EDITOR
	UE::ConfigUtilities::ApplyCVarSettingsFromIni(TEXT("/Script/UnrealEd.CookerSettings"), *GEngineIni, ECVF_SetByProjectSetting);
#endif // WITH_EDITOR

#if !UE_SERVER
	if (!Mode.bIsRunningAsDedicatedServer)
	{
		if (!Mode.bHasCommandletToken)
		{
			// Note: It is critical that resolution settings are loaded before the movie starts playing so that the window size and fullscreen state is known
			UGameUserSettings::PreloadResolutionSettings();
		}
	}
#endif // !UE_SERVER
}

#if UE_WITH_CONSTINIT_UOBJECT
static void ConstructCompiledInObjectsEarly(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("ConstructCompiledInObjects Early");
	UE::CoreUObject::ConstructCompiledInObjects();
}
#endif // UE_WITH_CONSTINIT_UOBJECT
#endif // WITH_ENGINE

#if WITH_ENGINE || UE_LAUNCH_RENDER_STEPS
// Init scalability system and defaults
static void InitScalability(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("InitScalabilitySystem");
	Scalability::InitScalabilitySystem();
}

static void InitDeviceProfileCVars(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("InitializeCVarsForActiveDeviceProfile");
	// Set all CVars which have been setup in the device profiles.
	// This may include scalability group settings which will override
	// the defaults set above which can then be replaced below when
	// the game user settings are loaded and applied.
	UDeviceProfileManager::InitializeCVarsForActiveDeviceProfile();
}
#endif

#if WITH_ENGINE
static void LoadScalabilityState(UE::MainLoop::FContext& Context)
{
	const FLaunchMode& Mode = *Context.Find<FLaunchMode>(GLaunchModeStep);
	SCOPED_BOOT_TIMING("Scalability::LoadState");
	// As early as possible to avoid expensive re-init of subsystems,
	// after SystemSettings.ini file loading so we get the right state,
	// before ConsoleVariables.ini so the local developer can always override.
	// after InitializeCVarsForActiveDeviceProfile() so the user can override platform defaults
	Scalability::LoadState((Mode.bHasEditorToken && !GEditorSettingsIni.IsEmpty()) ? GEditorSettingsIni : GGameUserSettingsIni);
}

static void InitThreadedRendering(UE::MainLoop::FContext&)
{
	if (FPlatformMisc::UseRenderThread())
	{
		GUseThreadedRendering = true;
	}
}
#endif // WITH_ENGINE

static void LoadConsoleVariables(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("LoadConsoleVariablesFromINI");
	FConfigCacheIni::LoadConsoleVariablesFromINI();
}

#if PLATFORM_USE_PLATFORM_FILE_MANAGED_STORAGE_WRAPPER
static void InitPersistentStorage(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("FPersistentStorageManager::Initialize");
	// Delay initialization of FPersistentStorageManager to a point where GConfig and device profiles are initialized
	FPersistentStorageManager::MakeReady();
	FPersistentStorageManager::Get().Initialize();
}
#endif

static void InitPlatformAfterSettings(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("Platform Initialization");
	DECLARE_SCOPE_CYCLE_COUNTER(TEXT("Platform Initialization"), STAT_PlatformInit, STATGROUP_LoadTime);

	// platform specific initialization now that the SystemSettings are loaded
	FPlatformMisc::PlatformInit();
#if WITH_APPLICATION_CORE
	FPlatformApplicationMisc::Init();
#endif
	FPlatformMemory::Init();
}

AUTORTFM_DISABLE static void InitAutoRTFM(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("AutoRTFM");
#if WITH_VERSE_VM
	AutoRTFM::InitializeForUE(Verse::RollbackAutoRTFMWrite);
#else
	AutoRTFM::InitializeForUE(nullptr);
#endif
}

#if WITH_ENGINE
static void InitDerivedDataIoStore(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("InitDerivedData");
	UE::DerivedData::IoStore::InitializeIoDispatcher();
}
#endif // WITH_ENGINE

#if !UE_BUILD_SHIPPING
static void SetExtraDevelopmentMemoryMetadata(UE::MainLoop::FContext&)
{
	int32 ExtraDevelopmentMemoryMB = (int32)(FPlatformMemory::GetExtraDevelopmentMemorySize() / 1024ull / 1024ull);
	CSV_METADATA(TEXT("ExtraDevelopmentMemoryMB"), *FString::FromInt(ExtraDevelopmentMemoryMB));
}
#endif

#if USE_IO_DISPATCHER
static void InitIoDispatcherPostSettings(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("InitIoDispatcher");
	FIoDispatcher::InitializePostSettings();
}

static void LoadIoStoreModules(UE::MainLoop::FContext&)
{
	FModuleManager::Get().LoadModule("IoStoreOnDemandCore");
#if UE_WITH_IOSTOREONDEMAND
	FModuleManager::Get().LoadModule("IoStoreOnDemand");
#endif // UE_WITH_IOSTOREONDEMAND

#if UE_USE_DOWNLINK_BANDWIDTH_TOOLS
	FModuleManager::Get().LoadModule("BandwidthDebugDelegates");
	FModuleManager::Get().LoadModule("DownlinkBandwidthMeasurementTool");
	FModuleManager::Get().LoadModule("DownlinkBandwidthAllocator");
#endif // UE_USE_DOWNLINK_BANDWIDTH_TOOLS
}
#endif // USE_IO_DISPATCHER

// Let LogConsole know what ini file it should use to save its setting on exit.
// We can't use GGameIni inside log console because it's destroyed in the global
// scoped pointer and at that moment GGameIni may already be gone.
static void SetLogConsoleIni(UE::MainLoop::FContext&)
{
	if (GLogConsole != nullptr)
	{
		GLogConsole->SetIniFilename(*GGameIni);
	}
}

static void CheckPureVirtuals(UE::MainLoop::FContext&)
{
#if CHECK_PUREVIRTUALS
	FMessageDialog::Open(EAppMsgType::Ok, NSLOCTEXT("Engine", "Error_PureVirtualsEnabled", "The game cannot run with CHECK_PUREVIRTUALS enabled.  Please disable CHECK_PUREVIRTUALS and rebuild the executable."));
	FPlatformMisc::RequestExit(false, TEXT("FEngineLoop::PreInitPreStartupScreen.Check_PureVirtuals"));
#endif

	FEmbeddedCommunication::ForceTick(2);
}

static void CreateStartupSlowTask(UE::MainLoop::FContext&)
{
	GLaunch.PreInit.SlowTaskPtr = new FScopedSlowTask(100, NSLOCTEXT("EngineLoop", "EngineLoop_Initializing", "Initializing..."));
}

// After FEngineLoop::AppInit: threads, system settings, cvars and the platform, now that config and plugins are there.
static const UE::MainLoop::FStep GLaunchPostAppInitSteps[] =
{
	{ .Id = "Launch.LogThread", .Function = StartLogThread },
	{ .Id = "Launch.IoThreadPool", .Function = CreateIoThreadPool },
#if WITH_ENGINE
	{ .Id = "Launch.SystemSettings", .Function = InitSystemSettings },
#endif
#if WITH_ENGINE || UE_LAUNCH_RENDER_STEPS
	{ .Id = "Launch.Scalability", .Function = InitScalability },
#endif
#if WITH_ENGINE && UE_WITH_CONSTINIT_UOBJECT
	{ .Id = "Launch.CompiledInObjectsEarly", .Function = ConstructCompiledInObjectsEarly },
#endif
#if WITH_ENGINE || UE_LAUNCH_RENDER_STEPS
	{ .Id = "Launch.DeviceProfileCVars", .Function = InitDeviceProfileCVars },
#endif
#if WITH_ENGINE
	{ .Id = "Launch.ScalabilityState", .Function = LoadScalabilityState },
	{ .Id = "Launch.ThreadedRendering", .Function = InitThreadedRendering },
#endif // WITH_ENGINE
	{ .Id = "Launch.ConsoleVariables", .Function = LoadConsoleVariables },
#if PLATFORM_USE_PLATFORM_FILE_MANAGED_STORAGE_WRAPPER
	{ .Id = "Launch.PersistentStorage", .Function = InitPersistentStorage },
#endif
	{ .Id = "Launch.PlatformAfterSettings", .Function = InitPlatformAfterSettings },
	{ .Id = "Launch.AutoRTFM", .Function = InitAutoRTFM },
#if WITH_ENGINE
	{ .Id = "Launch.DerivedDataIoStore", .Function = InitDerivedDataIoStore },
#endif
#if !UE_BUILD_SHIPPING
	{ .Id = "Launch.ExtraDevelopmentMemory", .Function = SetExtraDevelopmentMemoryMetadata },
#endif
#if USE_IO_DISPATCHER
	{ .Id = "Launch.IoDispatcherPostSettings", .Function = InitIoDispatcherPostSettings },
	{ .Id = "Launch.IoStoreModules", .Function = LoadIoStoreModules },
#endif
	{ .Id = "Launch.LogConsoleIni", .Function = SetLogConsoleIni },
	{ .Id = "Launch.PureVirtuals", .Function = CheckPureVirtuals },
	{ .Id = "Launch.StartupSlowTask", .Function = CreateStartupSlowTask },
};

// What FEngineLoop::PreInitPostStartupScreen reads of the launch mode
static void SavePreInitContext(UE::MainLoop::FContext& Context)
{
	const FLaunchMode& Mode = *Context.Find<FLaunchMode>(GLaunchModeStep);
	GLaunch.PreInit.bHasEditorToken = Mode.bHasEditorToken;
#if WITH_ENGINE
	GLaunch.PreInit.bIsRegularClient = Mode.bIsRegularClient;
#endif // WITH_ENGINE
	GLaunch.PreInit.bIsPossiblyUnrecognizedCommandlet = Mode.bIsRegularClient && Mode.TokenToForward.Len() && !Mode.TokenToForward.Contains(TEXT("-"));
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	GLaunch.PreInit.bTokenDoesNotHaveDash = GLaunch.PreInit.bIsPossiblyUnrecognizedCommandlet;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
	GLaunch.PreInit.Token = Mode.TokenToForward;
#if UE_EDITOR || WITH_ENGINE
	GLaunch.PreInit.CommandletCommandLine = Mode.CommandletCommandLine;
#endif // UE_EDITOR || WITH_ENGINE
}

#if WITH_COREUOBJECT
static void StartupVerseRuntime(UE::MainLoop::FContext&)
{
	Verse::StartupRuntime();
}
#endif

// The end of FEngineLoop::PreInitPreStartupScreen
static const UE::MainLoop::FStep GLaunchPreStartupScreenEndSteps[] =
{
	{ .Id = "Launch.PreInitContext", .Function = SavePreInitContext },
#if WITH_COREUOBJECT
	{ .Id = "Launch.VerseRuntime", .Function = StartupVerseRuntime },
#endif
};
