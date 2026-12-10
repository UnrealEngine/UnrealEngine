// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// The file system, the launch mode and the project, as one step table that runs top to bottom.

#if !UE_BUILD_SHIPPING
static void ExpandCommandLineAliases(UE::MainLoop::FContext& Context)
{
	UE::CommandLine::ExpandAliasesAndFiles();

	// The alias/file-expansion above may have called FCommandLine::Set/Append internally.
	Context.CommandLine = FCommandLine::Get();
}
#endif

#if USE_IO_DISPATCHER
static void InitIoDispatcher(UE::MainLoop::FContext& Context)
{
	if (FIoStatus Status = FIoDispatcher::Initialize(); !Status.IsOk())
	{
		UE_LOGF(LogInit, Error, "Failed to initialize I/O dispatcher: '%ls'", *Status.ToString());
		Context.RequestExit(TEXT("Failed to initialize the I/O dispatcher"), 1);
	}
}
#endif

static void BeginPreInitTextLocalizationStep(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("BeginPreInitTextLocalization");
	BeginPreInitTextLocalization();
}

// Before pak files mount, so the shader library sees every chunk.
#if WITH_ENGINE || UE_LAUNCH_RENDER_STEPS
static void PreInitShaderLibrary(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("PreInitShaderLibrary");
	FShaderCodeLibrary::PreInit();
}
#endif

// allow the command line to override the platform file singleton
static void InitPlatformFiles(UE::MainLoop::FContext& Context)
{
	SCOPED_BOOT_TIMING("LaunchCheckForFileOverride");
	if (!UE::MainLoop::InitPlatformFiles(*Context.CommandLine, HandlePakMountErrors))
	{
		// We will crash at some point. Try to reach log initialization to record the buffered logs and then exit.
		GLaunch.bErrorExitAfterSettingUpLogging = true;
	}
}

#if PLATFORM_DESKTOP && !IS_MONOLITHIC
static void AddExtraBinarySearchPaths(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("AddExtraBinarySearchPaths");
	FModuleManager::Get().AddExtraBinarySearchPaths();
}
#endif

// Initialize file manager
static void ProcessFileManagerCommandLine(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("IFileManager::Get().ProcessCommandLineOptions");
	IFileManager::Get().ProcessCommandLineOptions();
}

#if WITH_COREUOBJECT
static void InitNewAsyncIO(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("InitializeNewAsyncIO");
	FPlatformFileManager::Get().InitializeNewAsyncIO();
}
#endif

static void RunFileSystemReadyDelegates(UE::MainLoop::FContext&)
{
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::FileSystemReady);
}

static void CheckIncompleteGameName(UE::MainLoop::FContext&)
{
	if (GIsGameAgnosticExe)
	{
		// If we launched without a project file, but with a game name that is incomplete, warn about the improper use of a Game suffix
		if (LaunchHasIncompleteGameName())
		{
			// We did not find a non-suffixed folder and we DID find the suffixed one.
			// The engine MUST be launched with <GameName>Game.
			const FText GameNameText = FText::FromString(FApp::GetProjectName());
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(NSLOCTEXT("LaunchEngineLoop", "RequiresGamePrefix", "Error: UnrealEditor does not append 'Game' to the passed in game name.\nYou must use the full name.\nYou specified '{0}', use '{0}Game'."), GameNameText));
			// We will crash at some point. Try to reach log initialization to record the buffered logs and then exit.
			GLaunch.bErrorExitAfterSettingUpLogging = true;
		}
	}
}

static void InitGameThread(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitGameThread();
}

#if UE_EDITOR
static void LoadMostRecentProjectFile(UE::MainLoop::FContext& Context)
{
	if (Context.Find<FLaunchMode>(GLaunchModeStep)->bHasEditorToken && GIsGameAgnosticExe)
	{
		// If we launched the editor IDE (e.g. not commandlet or -game) without a game name or project name, try to load the most recently loaded project file.
		// We can not do this if we are using a FilePlatform override since the game directory may already be established.
		const bool bIsBuildMachine = FParse::Param(FCommandLine::Get(), TEXT("BUILDMACHINE"));
		const bool bLoadMostRecentProjectFileIfItExists = !FApp::HasProjectName() && !bIsBuildMachine && !FParse::Param(*Context.CommandLine, TEXT("norecentproject"));
		if (bLoadMostRecentProjectFileIfItExists)
		{
			LaunchUpdateMostRecentProjectFile();
		}
	}
}
#endif

static void InitDeterminism(UE::MainLoop::FContext&)
{
	UE::MainLoop::InitDeterminism();
}

#if !IS_PROGRAM
static void SetProjectFilePath(UE::MainLoop::FContext&)
{
	if (!GIsGameAgnosticExe && FApp::HasProjectName() && !FPaths::IsProjectFilePathSet())
	{
		// If we are using a non-agnostic exe where a name was specified but we did not specify a project path. Assemble one based on the game name.
		const FString ProjectFilePath = FPaths::Combine(*FPaths::ProjectDir(), *FString::Printf(TEXT("%s.%s"), FApp::GetProjectName(), *FProjectDescriptor::GetExtension()));
		FPaths::SetProjectFilePath(ProjectFilePath);
	}
}
#endif

// Initialize platform file with knowledge of the project file path before fixing the casing
static void InitPlatformFilesAfterProjectFilePath(UE::MainLoop::FContext&)
{
	FPlatformFileManager::Get().InitializeAfterProjectFilePath();
}

#if !IS_PROGRAM
// Now let the platform file fix the project file path case before we attempt to fix the game name
static void FixProjectPathCase(UE::MainLoop::FContext&)
{
	LaunchFixProjectPathCase();
}
#endif

// Now verify the project file if we have one
static void LoadStartupProject(UE::MainLoop::FContext& Context)
{
	const UE::Projects::FBinariesRoots& BinariesRoots = *Context.Find<UE::Projects::FBinariesRoots>(GLaunchBinariesRootsStep);
	if (!UE::Projects::LoadStartupProject({ BinariesRoots.Project, OriginalProjectModuleName, ReplacementProjectModuleName }))
	{
		// The project file was invalid or saved with a newer version of the engine. Exit.
		UE_LOGF(LogInit, Warning, "Could not find a valid project file, the engine will exit now.");
		// We will crash at some point. Try to reach log initialization to record the buffered logs and then exit.
		GLaunch.bErrorExitAfterSettingUpLogging = true;
	}
}

#if !IS_PROGRAM
static void FixGameNameCase(UE::MainLoop::FContext&)
{
	if (FApp::HasProjectName())
	{
		LaunchFixGameNameCase();
	}
}
#endif

#if WITH_ENGINE
static void AddShaderSourceDirectories(UE::MainLoop::FContext&)
{
	// Add the default engine shader dir
	AddShaderSourceDirectoryMapping(TEXT("/Engine"), FPlatformProcess::ShaderDir());

	// Add <PROJECT>/Shaders/ folder to virtual shader include directories
	const FString ProjectShaderPath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Shaders"));
	if (FPaths::DirectoryExists(ProjectShaderPath))
	{
		AddShaderSourceDirectoryMapping(TEXT("/Project"), ProjectShaderPath);
	}
}

#if WITH_EDITOR
static void AddShaderAutogenDirectory(UE::MainLoop::FContext&)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	FString ProjectIntermediateDir = FPaths::ProjectIntermediateDir();
	bool bCreateIntermediateSuccess = PlatformFile.CreateDirectoryTree(*ProjectIntermediateDir);
	if (!bCreateIntermediateSuccess)
	{
		UE_LOGF(LogInit, Fatal, "Failed to create Intermediate directory '%ls'.", *ProjectIntermediateDir);
	}

	FString AutogenAbsolutePath = FPaths::ConvertRelativePathToFull(ProjectIntermediateDir / TEXT("ShaderAutogen"));
	bool bCreateAutogenSuccess = PlatformFile.CreateDirectory(*AutogenAbsolutePath);
	if (!bCreateAutogenSuccess)
	{
		UE_LOGF(LogInit, Fatal, "Failed to create Intermediate/ShaderAutogen/ directory '%ls'. Make sure Intermediate exists.", *AutogenAbsolutePath);
	}

	AddShaderSourceDirectoryMapping(TEXT("/ShaderAutogen"), AutogenAbsolutePath);
}
#endif //WITH_EDITOR
#endif //WITH_ENGINE

static const UE::MainLoop::FStep GLaunchFileSystemSteps[] =
{
#if !UE_BUILD_SHIPPING
	{ .Id = "Launch.CommandLineAliases", .Function = ExpandCommandLineAliases },
#endif
#if USE_IO_DISPATCHER
	{ .Id = "Launch.IoDispatcher", .Function = InitIoDispatcher },
#endif
	{ .Id = "Launch.BeginPreInitTextLocalization", .Function = BeginPreInitTextLocalizationStep },
#if WITH_ENGINE || UE_LAUNCH_RENDER_STEPS
	{ .Id = "Launch.ShaderLibraryPreInit", .Function = PreInitShaderLibrary },
#endif
	{ .Id = "Launch.PlatformFiles", .Function = InitPlatformFiles },
#if PLATFORM_DESKTOP && !IS_MONOLITHIC
	{ .Id = "Launch.ExtraBinarySearchPaths", .Function = AddExtraBinarySearchPaths },
#endif
	{ .Id = "Launch.FileManagerCommandLine", .Function = ProcessFileManagerCommandLine },
#if WITH_COREUOBJECT
	{ .Id = "Launch.NewAsyncIO", .Function = InitNewAsyncIO },
#endif
	{ .Id = "Launch.FileSystemReady", .Function = RunFileSystemReadyDelegates },
	{ .Id = "Launch.IncompleteGameName", .Function = CheckIncompleteGameName },
	{ .Id = "Launch.GameThread", .Function = InitGameThread },
	{ .Id = GLaunchModeStep, .Function = InitLaunchMode },
#if UE_EDITOR
	{ .Id = "Launch.MostRecentProjectFile", .Function = LoadMostRecentProjectFile },
#endif
	{ .Id = "Launch.Determinism", .Function = InitDeterminism },
#if !IS_PROGRAM
	{ .Id = "Launch.ProjectFilePath", .Function = SetProjectFilePath },
#endif
	{ .Id = "Launch.PlatformFilesAfterProjectFilePath", .Function = InitPlatformFilesAfterProjectFilePath },
#if !IS_PROGRAM
	{ .Id = "Launch.ProjectPathCase", .Function = FixProjectPathCase },
#endif
	{ .Id = "Launch.StartupProject", .Function = LoadStartupProject },
#if !IS_PROGRAM
	{ .Id = "Launch.GameNameCase", .Function = FixGameNameCase },
#endif
#if WITH_ENGINE
	{ .Id = "Launch.ShaderSourceDirectories", .Function = AddShaderSourceDirectories },
#if WITH_EDITOR
	{ .Id = "Launch.ShaderAutogenDirectory", .Function = AddShaderAutogenDirectory },
#endif
#endif
};
