// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// Console commands and helpers the launch steps and FEngineLoop use.

#if WITH_ENGINE && WITH_EDITOR
static FAutoConsoleCommand CmdRunCommandlet(
	TEXT("RunCommandlet"),
	TEXT("<Commandlet> <Args...>. NOTE: This is for debugging/iteration purposes only! Running commandlets multiple times in an editor session may result in issues!"),
	FConsoleCommandWithArgsDelegate::CreateLambda( [](const TArray<FString>& Args) 
		{
			if ( Args.Num() == 0 )
			{
				UE_LOGF(LogInit, Error, "Need to specify a commandlet name to run!");
				return;
			}

			FString CommandletName = Args[0];
			UClass* CommandletClass = nullptr;

			CommandletClass = Cast<UClass>(StaticFindFirstObject(UClass::StaticClass(), *CommandletName, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("looking for commandlet")));
			int32 PeriodIdx;
			if (!CommandletClass && CommandletName.FindChar('.', PeriodIdx))
			{
				// try to load module for commandlet specified before a period.
				FModuleManager::Get().LoadModule(*CommandletName.Left(PeriodIdx));
				CommandletClass = FindFirstObject<UClass>(*CommandletName, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("Looking for commandlet class"));
			}
			if (!CommandletClass)
			{
				UE_LOGF(LogInit, Error, "Commandlet class '%ls' not found!", *CommandletName);
				return;
			}
			TStrongObjectPtr<UCommandlet> Commandlet( NewObject<UCommandlet>(GetTransientPackage(), CommandletClass) );

			// Execute the commandlet.
			double CommandletExecutionStartTime = FPlatformTime::Seconds();
			
			// Commandlets don't always handle -run= properly in the commandline so we'll provide them
			// with a custom version that doesn't have it.
			TArray<FString> CmdlineArgs = Args;
			CmdlineArgs.RemoveAt(0);
			FString CommandletCommandLine = FString::Join(CmdlineArgs, TEXT(" "));
			Commandlet->ParseParms(*CommandletCommandLine);

			PRIVATE_GRunningCommandletClass = CommandletClass;

			{
				SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnCommandletPreMain", CoreDelegatesColor);
				FCoreDelegates::OnCommandletPreMain.Broadcast();
			}

			int32 ErrorLevel;
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*WriteToString<512>(TEXT("Commandlet Main "), Commandlet->GetFName()));
				FTrackedActivityScope CommandletActivity(FTrackedActivity::GetEngineActivity(), *FString::Printf(TEXT("Running %s"), *Commandlet->GetName()), false, FTrackedActivity::ELight::Green);
				ErrorLevel = Commandlet->Main(CommandletCommandLine);
			}

			{
				SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnCommandletPostMain", CoreDelegatesColor);
				FCoreDelegates::OnCommandletPostMain.Broadcast();
			}

			PRIVATE_GRunningCommandletClass = nullptr;

			double CommandletExecutionTime = FPlatformTime::Seconds() - CommandletExecutionStartTime;
			UE_LOGF(LogInit, Display, LINE_TERMINATOR_ANSI "Commandlet returned %d. Execution time:  %.2f seconds", ErrorLevel, CommandletExecutionTime);
		})
	);
#endif

#if defined(WITH_LAUNCHERCHECK) && defined(WITH_LAUNCHERCHECK_PAKVERIFY) && WITH_LAUNCHERCHECK && WITH_LAUNCHERCHECK_PAKVERIFY
// False gives up on starting.
static bool HandlePakMountErrors(TConstArrayView<FString> PakMountErrors)
{
	UE_LOGF(LogInit, Warning, "Corrupt or missing files detected: %ls", *FString::Join(PakMountErrors, TEXT(", ")));
	const FText DialogTitle = NSLOCTEXT("LaunchEngineLoop", "Error.CorruptInstall.Title", "Corrupt/missing files detected");

	if (ILauncherCheckModule::Get().WasRanFromLauncher())
	{
		bool bRunVerifyInstallation = FMessageDialog::Open(
			EAppMsgCategory::Error,
			EAppMsgType::YesNo,
			EAppReturnType::No,
			NSLOCTEXT("LaunchEngineLoop", "Error.CorruptInstall.VerifyLauncher", "Corrupt or missing files detected. \n\nDo you want to verify your installation?"),
			DialogTitle
		) == EAppReturnType::Yes;
		
		if (bRunVerifyInstallation)
		{ 
			ILauncherCheckModule::Get().RunLauncher(ELauncherAction::AppVerifyInstallation);
		}
		RequestEngineExit(TEXT("Corrupt files detected; running verify in launcher"));
	}
	else
	{
#if UE_BUILD_SHIPPING
		FMessageDialog::Open(
			EAppMsgCategory::Error,
			EAppMsgType::Ok,
			NSLOCTEXT("LaunchEngineLoop", "Error.CorruptInstall", "Corrupt or missing files detected. Please verify your installation."),
			DialogTitle
		);
		RequestEngineExit(TEXT("Corrupt or missing files detected; exiting"));
#else
		constexpr int MAX_PAK_ERRORS { 10 };
		const FString TruncatedMessage = PakMountErrors.Num() > MAX_PAK_ERRORS ? FString::Format(TEXT("(showing first {0} errors)"), { MAX_PAK_ERRORS }) : TEXT("");
		const TConstArrayView<FString> PakMountErrorsSubset = MakeArrayView(PakMountErrors).Slice(0, FMath::Min(MAX_PAK_ERRORS, PakMountErrors.Num()));
		const FString Message = FString::Format(TEXT("Corrupt or missing files detected {0}:\n{1}\n\nWould you like to continue loading anyway?"),
			{ TruncatedMessage, FString::Join(PakMountErrorsSubset, TEXT("\n")) } );

		bool bRequestExit = FMessageDialog::Open(
			EAppMsgCategory::Error,
			EAppMsgType::YesNo,
			EAppReturnType::No,
			FText::FromString(Message),
			DialogTitle
		) == EAppReturnType::No;

		if (bRequestExit)
		{
			RequestEngineExit(TEXT("Corrupt or missing files detected; exiting"));
		}
#endif
	}
	return !IsEngineExitRequested();
}

#else
static bool HandlePakMountErrors(TConstArrayView<FString>)
{
	return true;
}

#endif

#if WITH_APPLICATION_CORE
static TUniquePtr<FOutputDeviceConsole>	GScopedLogConsole;
#endif
#if UE_ALLOW_ENGINE_STDIO_OUTPUT
static TUniquePtr<FOutputDeviceStdOutput> GScopedStdOut;
#endif

#if UE_ALLOW_ENGINE_STDIO_OUTPUT
/**
 * Initializes std out device and adds it to GLog
 **/
void InitializeStdOutDevice()
{
	// Check if something is trying to initialize std out device twice.
	check(!GScopedStdOut);

	GScopedStdOut = MakeUnique<FOutputDeviceStdOutput>();
	GLog->AddOutputDevice(GScopedStdOut.Get());
}
#endif // UE_ALLOW_ENGINE_STDIO_OUTPUT


bool ParseGameProjectFromCommandLine(const TCHAR* InCmdLine, FString& OutProjectFilePath, FString& OutGameName)
{
	if (UE::CommandLine::ParseProject(InCmdLine, OutProjectFilePath, OutGameName))
	{
		return true;
	}
#if WITH_EDITOR && WITH_ENGINE
	if (FEditorCommandLineUtils::ParseGameProjectPath(InCmdLine, OutProjectFilePath, OutGameName))
	{
		return true;
	}
#endif
	return false;
}

bool LaunchSetGameName(const TCHAR *InCmdLine, FString& OutGameProjectFilePathUnnormalized)
{
	FString ProjectFilePath;
	FString GameName;
	if (!ParseGameProjectFromCommandLine(InCmdLine, ProjectFilePath, GameName))
	{
		ProjectFilePath.Reset();
	}
	FString SetProjectFilePath = UE::Projects::SetStartupProject(ProjectFilePath, GameName);
	if (!SetProjectFilePath.IsEmpty())
	{
		OutGameProjectFilePathUnnormalized = MoveTemp(SetProjectFilePath);
	}
	return true;
}

void LaunchFixProjectPathCase()
{
	if (FPaths::IsProjectFilePathSet())
	{
		FString ProjectFilePath = FPaths::GetProjectFilePath();
		FString ProjectFilePathCorrectCase = FPaths::FindCorrectCase(ProjectFilePath);
		FPaths::SetProjectFilePath(ProjectFilePathCorrectCase);
	}
}

void LaunchFixGameNameCase()
{
#if PLATFORM_DESKTOP && !IS_PROGRAM
	// This is to make sure this function is not misused and is only called when the game name is set
	check(FApp::HasProjectName());

	// correct the case of the game name, if possible (unless we're running a program and the game name is already set)
	if (FPaths::IsProjectFilePathSet())
	{
		const FString GameName(FPaths::GetBaseFilename(FPaths::GetProjectFilePath()));

		const bool bGameNameMatchesProjectCaseSensitive = (FCString::Strcmp(*GameName, FApp::GetProjectName()) == 0);
		if (!bGameNameMatchesProjectCaseSensitive && (FApp::IsProjectNameEmpty() || GIsGameAgnosticExe || (GameName.Len() > 0 && GIsGameAgnosticExe)))
		{
			if (GameName == FApp::GetProjectName()) // case insensitive compare
			{
				FApp::SetProjectName(*GameName);
			}
			else
			{
				const FText Message = FText::Format(
					NSLOCTEXT("Core", "MismatchedGameNames", "The name of the .uproject file ('{0}') must match the name of the project passed in the command line ('{1}')."),
					FText::FromString(*GameName),
					FText::FromString(FApp::GetProjectName()));
				if (!GIsBuildMachine)
				{
					UE_LOGF(LogInit, Warning, "%ls", *Message.ToString());
					FMessageDialog::Open(EAppMsgType::Ok, Message);
				}
				FApp::SetProjectName(TEXT("")); // this disables part of the crash reporter to avoid writing log files to a bogus directory
				if (!GIsBuildMachine)
				{
					exit(1);
				}
				UE_LOGF(LogInit, Fatal, "%ls", *Message.ToString());
			}
		}
	}
#endif	//PLATFORM_DESKTOP
}


bool LaunchHasIncompleteGameName()
{
	if ( FApp::HasProjectName() && !FPaths::IsProjectFilePathSet() )
	{
		// Verify this is a legitimate game name
		// Launched with a game name. See if the <GameName> folder exists. If it doesn't, it could instead be <GameName>Game
		const FString NonSuffixedGameFolder = FPaths::RootDir() / FApp::GetProjectName();
		if (FPlatformFileManager::Get().GetPlatformFile().DirectoryExists(*NonSuffixedGameFolder) == false)
		{
			const FString SuffixedGameFolder = NonSuffixedGameFolder + TEXT("Game");
			if (FPlatformFileManager::Get().GetPlatformFile().DirectoryExists(*SuffixedGameFolder))
			{
				return true;
			}
		}
	}

	return false;
}


void LaunchUpdateMostRecentProjectFile()
{
	// If we are launching without a game name or project file, we should use the last used project file, if it exists
	const FString& AutoLoadProjectFileName = IProjectManager::Get().GetAutoLoadProjectFileName();
	FString RecentProjectFileContents;
	if ( FFileHelper::LoadFileToString(RecentProjectFileContents, *AutoLoadProjectFileName) )
	{
		if ( RecentProjectFileContents.Len() )
		{
			const FString AutoLoadInProgressFilename = AutoLoadProjectFileName + TEXT(".InProgress");
			if ( FPlatformFileManager::Get().GetPlatformFile().FileExists(*AutoLoadInProgressFilename) )
			{
				// We attempted to auto-load a project but the last run did not make it to UEditorEngine::InitEditor.
				// This indicates that there was a problem loading the project.
				// Do not auto-load the project, instead load normally until the next time the editor starts successfully.
				UE_LOGF(LogInit, Display, "There was a problem auto-loading %ls. Auto-load will be disabled until the editor successfully starts up with a project.", *RecentProjectFileContents);
			}
			else if ( FPlatformFileManager::Get().GetPlatformFile().FileExists(*RecentProjectFileContents) )
			{
				// The previously loaded project file was found. Change the game name here and update the project file path
				FApp::SetProjectName(*FPaths::GetBaseFilename(RecentProjectFileContents));
				FPaths::SetProjectFilePath(RecentProjectFileContents);
				UE_LOGF(LogInit, Display, "Loading recent project file: %ls", *RecentProjectFileContents);

				// Write a file indicating that we are trying to auto-load a project.
				// This file prevents auto-loading of projects for as long as it exists. It is a detection system for failed auto-loads.
				// The file is deleted in UEditorEngine::InitEditor, thus if the load does not make it that far then the project will not be loaded again.
				FFileHelper::SaveStringToFile(TEXT(""), *AutoLoadInProgressFilename);
			}
		}
	}
}

#if WITH_ENGINE
void OnStartupContentMounted(FInstallBundleRequestResultInfo Result, bool bDumpEarlyConfigReads, bool bDumpEarlyPakFileReads, bool bReloadConfig, bool bForceQuitAfterEarlyReads);
#endif
void DumpEarlyReads(bool bDumpEarlyConfigReads, bool bDumpEarlyPakFileReads, bool bForceQuitAfterEarlyReads);
void HandleConfigReload(bool bReloadConfig);

#if !UE_BUILD_SHIPPING
class FFileInPakFileHistoryHelper
{
private:
	struct FFileInPakFileHistory
	{
		FString PakFileName;
		FString FileName;
	};
	friend uint32 GetTypeHash(const FFileInPakFileHistory& H)
	{
		uint32 Hash = GetTypeHash(H.PakFileName);
		Hash = HashCombine(Hash, GetTypeHash(H.FileName));
		return Hash;
	}
	friend bool operator==(const FFileInPakFileHistory& A, const FFileInPakFileHistory& B)
	{
		return A.PakFileName == B.PakFileName && A.FileName == B.FileName;
	}

	TSet<FFileInPakFileHistory> History;
	FCriticalSection HistoryLock;

	void OnFileOpenedForRead(const TCHAR* PakFileName, const TCHAR* FileName)
	{
		//UE_LOGF(LogInit, Warning, "OnFileOpenedForRead %u: %ls - %ls", FPlatformTLS::GetCurrentThreadId(), PakFileName, FileName);

		FScopeLock ScopeLock(&HistoryLock);
		History.Emplace(FFileInPakFileHistory{ PakFileName, FileName });
	}

public:
	FFileInPakFileHistoryHelper()
	{
		FCoreDelegates::GetOnFileOpenedForReadFromPakFile().AddRaw(this, &FFileInPakFileHistoryHelper::OnFileOpenedForRead);
	}

	~FFileInPakFileHistoryHelper()
	{
		FCoreDelegates::GetOnFileOpenedForReadFromPakFile().RemoveAll(this);
	}

	void DumpHistory()
	{
		FScopeLock ScopeLock(&HistoryLock);

		History.Sort([](const FFileInPakFileHistory& A, const FFileInPakFileHistory& B)
		{
			if (A.PakFileName == B.PakFileName)
			{
				return A.FileName < B.FileName;
			}

			return A.PakFileName < B.PakFileName;
		});

		const FString SavePath = FPaths::ProjectLogDir() / TEXT("FilesLoadedFromPakFiles.csv");

		FArchive* Writer = IFileManager::Get().CreateFileWriter(*SavePath, FILEWRITE_NoFail);

		auto WriteLine = [Writer](FString&& Line)
		{
			UE_LOGF(LogInit, Display, "%ls", *Line);
			FTCHARToUTF8 UTF8String(*(MoveTemp(Line) + LINE_TERMINATOR));
			Writer->Serialize((UTF8CHAR*)UTF8String.Get(), UTF8String.Length());
		};

		UE_LOGF(LogInit, Display, "Dumping History of files read from Paks to %ls", *SavePath);
		UE_LOGF(LogInit, Display, "Begin History of files read from Paks");
		UE_LOGF(LogInit, Display, "------------------------------------------------------");
		WriteLine(FString::Printf(TEXT("PakFile, File")));
		for (const FFileInPakFileHistory& H : History)
		{
			WriteLine(FString::Printf(TEXT("%s, %s"), *H.PakFileName, *H.FileName));
		}
		UE_LOGF(LogInit, Display, "------------------------------------------------------");
		UE_LOGF(LogInit, Display, "End History of files read from Paks");

		delete Writer;
		Writer = nullptr;
	}
};
TUniquePtr<FFileInPakFileHistoryHelper> FileInPakFileHistoryHelper;
#endif // !UE_BUILD_SHIPPING

void RecordFileReadsFromPaks()
{
#if !UE_BUILD_SHIPPING
	FileInPakFileHistoryHelper = MakeUnique<FFileInPakFileHistoryHelper>();
#endif
}

void DumpRecordedFileReadsFromPaks()
{
#if !UE_BUILD_SHIPPING
	if (FileInPakFileHistoryHelper)
	{
		FileInPakFileHistoryHelper->DumpHistory();
	}
#endif
}

void DeleteRecordedFileReadsFromPaks()
{
#if !UE_BUILD_SHIPPING
	FileInPakFileHistoryHelper = nullptr;
#endif
}

#if WITH_ENGINE
bool IsServerDelegateForOSS(FName WorldContextHandle)
{
	if (IsRunningDedicatedServer())
	{
		return true;
	}

	UWorld* World = nullptr;
#if WITH_EDITOR
	if (GEngine && WorldContextHandle != NAME_None)
	{
		const FWorldContext* WorldContext = GEngine->GetWorldContextFromHandle(WorldContextHandle);
		if (WorldContext)
		{
			check(WorldContext->WorldType == EWorldType::Game || WorldContext->WorldType == EWorldType::PIE);
			World = WorldContext->World();
		}		
	}	
#endif

	if (!World)
	{
		UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
		if (GameEngine)
		{
			World = GameEngine->GetGameWorld();
		}
		else
		{
			// The calling code didn't pass in a world context and really should have
			if (GIsPlayInEditorWorld)
			{
				World = GWorld;
			}

#if !WITH_DEV_AUTOMATION_TESTS
			// Not having a world to make the right determination is a bad thing
			// In the editor during PIE this will confuse the individual PIE windows and their associated online components
			UE_CLOGF(World == nullptr, LogInit, Error, "Failed to determine if OSS is server in PIE, OSS requests will fail");
#endif
		}
	}

	ENetMode NetMode = World ? World->GetNetMode() : NM_Standalone;
	return (NetMode == NM_ListenServer || NetMode == NM_DedicatedServer);
}
#endif

#if WITH_ENGINE
namespace AppLifetimeEventCapture
{
	static void AppWillDeactivate()
	{
		UE_LOGF( LogCore, Display, "AppLifetime: Application will deactivate" );
		CSV_EVENT_GLOBAL(TEXT("App_WillDeactivate"));
	}

	static void AppHasReactivated()
	{
		UE_LOGF( LogCore, Display, "AppLifetime: Application has reactivated" );
		CSV_EVENT_GLOBAL(TEXT("App_HasReactivated"));
	}

	static void AppWillEnterBackground()
	{
		UE_LOGF( LogCore, Display, "AppLifetime: Application will enter background" );
		CSV_EVENT_GLOBAL(TEXT("App_WillEnterBackground"));
	}

	static void AppHasEnteredForeground()
	{
		UE_LOGF( LogCore, Display, "AppLifetime: Application has entered foreground" );
		CSV_EVENT_GLOBAL(TEXT("App_HasEnteredForeground"));
	}

	static void Init()
	{
		FCoreDelegates::ApplicationWillDeactivateDelegate.AddStatic(AppWillDeactivate);
		FCoreDelegates::ApplicationHasReactivatedDelegate.AddStatic(AppHasReactivated);
		FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddStatic(AppWillEnterBackground);
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddStatic(AppHasEnteredForeground);
	}
}
#endif //WITH_ENGINE

#if WITH_EDITOR && WITH_ENGINE
static void GenerateShaderHeaders()
{
	//Generate shader headers for all the shader platforms. It's necessary for the cook. I don't do it in the cook commandlet
	//because it's not early enough.
	ITargetPlatformManagerModule* PlatformModule = GetTargetPlatformManager();
	if (PlatformModule)
	{
		const TArray<ITargetPlatform*>& ActivePlatforms = PlatformModule->GetActiveTargetPlatforms();
		for (const ITargetPlatform* Platform : ActivePlatforms)
		{
			TArray<FName> ShaderPlatformNameArray;
			Platform->GetAllTargetedShaderFormats(ShaderPlatformNameArray);

			for (const FName& ShaderPlatformName : ShaderPlatformNameArray)
			{
				FShaderCompileUtilities::GenerateBrdfHeaders(ShaderPlatformName);
			}
		}
	}
}
#endif // #if WITH_EDITOR

#if WITH_ENGINE
//called via FCoreDelegates::StarvedGameLoop
void GameLoopIsStarved()
{
	FlushRenderingCommands();
}

#if WITH_ENGINE
void OnStartupContentMounted(FInstallBundleRequestResultInfo Result, bool bDumpEarlyConfigReads, bool bDumpEarlyPakFileReads, bool bReloadConfig, bool bForceQuitAfterEarlyReads)
{
	if (Result.bIsStartup && Result.Result == EInstallBundleResult::OK)
	{
		DumpEarlyReads(bDumpEarlyConfigReads, bDumpEarlyPakFileReads, bForceQuitAfterEarlyReads);
		HandleConfigReload(bReloadConfig);

		IInstallBundleManager::InstallBundleCompleteDelegate.RemoveAll(&GEngineLoop);
	}
}
#endif

void DumpEarlyReads(bool bDumpEarlyConfigReads, bool bDumpEarlyPakFileReads, bool bForceQuitAfterEarlyReads)
{
	if (bDumpEarlyConfigReads)
	{
		UE::ConfigUtilities::DumpRecordedConfigReadsFromIni();
		UE::ConfigUtilities::DeleteRecordedConfigReadsFromIni();
	}

	if (bDumpEarlyPakFileReads)
	{
		DumpRecordedFileReadsFromPaks();
		DeleteRecordedFileReadsFromPaks();
	}

	if (bForceQuitAfterEarlyReads)
	{
		GLog->Flush();
		if (GEngine)
		{
			GEngine->DeferredCommands.Emplace(TEXT("Quit force"));
		}
		else
		{
			FPlatformMisc::RequestExit(true, TEXT("DumpEarlyReads"));
		}
	}
}

void HandleConfigReload(bool bReloadConfig)
{
	if (bReloadConfig)
	{
		UE::ConfigUtilities::ReapplyRecordedCVarSettingsFromIni();
		UE::ConfigUtilities::DeleteRecordedCVarSettingsFromIni();
	}
}
#endif // WITH_ENGINE
