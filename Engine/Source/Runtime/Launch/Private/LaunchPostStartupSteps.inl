// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// What FEngineLoop::PreInitPostStartupScreen runs: a step table up to the commandlet, then the commandlet and the end of PreInit.

void ConditionallyEnsureOnCommandletErrors(int32 InNumErrors)
{
	bool bEnsureOnError = false;
	GConfig->GetBool(TEXT("Core.System"), TEXT("EnsureCommandletOnError"), bEnsureOnError, GEngineIni);
	if (bEnsureOnError)
	{
		ensureMsgf(InNumErrors == 0, TEXT("Commandlet generated %d errors!"), InNumErrors);
	}
}

static void InitializeConsoleExecutable()
{
	extern bool GIsConsoleExecutable;
#if PLATFORM_WINDOWS
	/*
	Note - ImageNtHeader must be called after DbgHelp is initialized.Failure to wait before initialization will cause calls to
	SymFromAddr for monolithic exes to fail. This results in callstacks not being written to the log.
	From discussion with Microsoft it is unclear when this time is and could be related to large pdbs. At this time here is an appropriate spot.
	*/
	if (PIMAGE_NT_HEADERS NtHeaders = ImageNtHeader(GetModuleHandle(nullptr)))
	{
		GIsConsoleExecutable = (NtHeaders->OptionalHeader.Subsystem == IMAGE_SUBSYSTEM_WINDOWS_CUI);
	}
	else
	{
		GIsConsoleExecutable = (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_CHAR);
	}
#endif // PLATFORM_WINDOWS
}

static int32 InitializeStartupGraphicsAndModules()
{
	check(GLaunch.PreInit.SlowTaskPtr);
	FScopedSlowTask& SlowTask = *GLaunch.PreInit.SlowTaskPtr;

#if WITH_ENGINE
	TSharedPtr<IInstallBundleManager> BundleManager = IInstallBundleManager::GetPlatformInstallBundleManager();

#if !UE_SERVER// && !UE_EDITOR
	if (!IsRunningDedicatedServer() && !IsRunningCommandlet())
	{
		SCOPED_BOOT_TIMING("PreInitPostStartupScreen_StartupGraphics");

		TSharedPtr<FSlateRenderer> SlateRenderer = GLaunch.PreInit.SlateRenderer;
		TSharedRef<FSlateRenderer> SlateRendererSharedRef = SlateRenderer.ToSharedRef();
		
		{
			SCOPED_BOOT_TIMING("LoadModulesForProject(ELoadingPhase::PreEarlyLoadingScreen)");
			// Load up all modules that need to hook into the loading screen
				if (!UE::Projects::LoadModulesForPhase(ELoadingPhase::PreEarlyLoadingScreen))
			{
				return 1;
			}
		}

		if (BundleManager != nullptr && !BundleManager->IsNullInterface())
		{
			IInstallBundleManager::InstallBundleCompleteDelegate.AddStatic(
				&OnStartupContentMounted, GLaunch.PreInit.bDumpEarlyConfigReads, GLaunch.PreInit.bDumpEarlyPakFileReads, 
				GLaunch.PreInit.bWithConfigPatching, GLaunch.PreInit.bForceQuitAfterEarlyReads);
		}
		// If not using the bundle manager, config will be reloaded after ESP, see below

		//If the PreLoadScreen is active, then we don't want to initialise the MoviePlayer from the same data.
		bool hasPreloadStartupMovie = false;
		//If true then we want the splash screen to be handled defaultly
		bool useDefaultSplash = true;

		UE_SCOPED_ENGINE_ACTIVITY(TEXT("Play Preload Screen"));
		SCOPED_BOOT_TIMING("PlayFirstPreLoadScreen");

		if (FPreLoadScreenManager::Get())
		{
			SCOPED_BOOT_TIMING("PlayFirstPreLoadScreen - FPreLoadScreenManager::Get()->Initialize");
			// initialize and play our first Early PreLoad Screen if one is setup
			FPreLoadScreenManager::Get()->Initialize(SlateRendererSharedRef.Get());

			//If either early/engine screen is present then the DefaultMoviePlayer should not be configured with the same data.
				hasPreloadStartupMovie = 
				FPreLoadScreenManager::Get()->HasRegisteredPreLoadScreenType(EPreLoadScreenTypes::EarlyStartupScreen) ||
				FPreLoadScreenManager::Get()->HasRegisteredPreLoadScreenType(EPreLoadScreenTypes::EngineLoadingScreen);

			if (FPreLoadScreenManager::Get()->HasRegisteredPreLoadScreenType(EPreLoadScreenTypes::EarlyStartupScreen))
			{
				// disable the splash before playing the early startup screen
				FPreLoadScreenManager::Get()->IsResponsibleForRenderingDelegate.AddLambda(
					[](bool bIsPreloadScreenManResponsibleForRendering)
					{
						FPlatformMisc::PlatformHandleSplashScreen(!bIsPreloadScreenManResponsibleForRendering);
					}
				);
				FPreLoadScreenManager::Get()->PlayFirstPreLoadScreen(EPreLoadScreenTypes::EarlyStartupScreen);

				useDefaultSplash = false;
			}
			else
			{
				useDefaultSplash = true;
			}
		}

		//If a PreLoadScreenManager is present, then MoviePlayer should not read the same configurable data and rely on a different configuration setup.
		if (IsMoviePlayerEnabled() && !hasPreloadStartupMovie)
		{
			SCOPED_BOOT_TIMING("GetMoviePlayer()->SetupLoadingScreenFromIni");
			// allow the movie player to load a sequence from the .inis (a PreLoadingScreen module could have already initialized a sequence, in which case
			// it wouldn't have anything in it's .ini file)
			GetMoviePlayer()->SetupLoadingScreenFromIni();
		}

		if (IsMoviePlayerEnabled() && GetMoviePlayer()->HasEarlyStartupMovie())
		{
			SCOPED_BOOT_TIMING("EarlyStartupMovie");
			GetMoviePlayer()->Initialize(SlateRendererSharedRef.Get(), FPreLoadScreenManager::Get() ? FPreLoadScreenManager::Get()->GetRenderWindow() : nullptr);

			// hide splash screen now before playing any movies
			FPlatformMisc::PlatformHandleSplashScreen(false);

			// only allowed to play any movies marked as early startup.  These movies or widgets can have no interaction whatsoever with uobjects or engine features
			GetMoviePlayer()->PlayEarlyStartupMovies();

			// display the splash screen again now that early startup movies have played
			FPlatformMisc::PlatformHandleSplashScreen(true);

#if 0 && PAK_TRACKER// dump the files which have been accessed inside the pak file
			FPakPlatformFile* PakPlatformFile = (FPakPlatformFile*)(FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName()));
			FString FileList = "All files accessed before init\n";
			for (const auto& PakMapFile : PakPlatformFile->GetPakMap())
			{
				FileList += PakMapFile.Key + TEXT("\n");
			}
			UE_LOGF(LogInit, Display, "\n%ls", *FileList);
#endif

			useDefaultSplash &= true;
		}

		if (useDefaultSplash)
		{
			// no early startup screen, show the splash screen
			FPlatformMisc::PlatformHandleSplashScreen(true);
		}
	}
	else
#endif // !UE_SERVER
	{
#if !UE_SERVER
		if (IsRunningCommandlet())
		{
			// Create the engine font services now that the Slate renderer is ready
			FEngineFontServices::Create();
		}
#endif
		{
			SCOPED_BOOT_TIMING("LoadModulesForProject(ELoadingPhase::PreEarlyLoadingScreen)");
			// Load up all modules that need to hook into the loading screen, even though there
			// is no loading screen we still need to load the modules registered in that phase.
			if (!UE::Projects::LoadModulesForPhase(ELoadingPhase::PreEarlyLoadingScreen))
			{
				return 1;
			}
		}
	}
#endif // WITH_ENGINE

	return 0;
}

static void MountPaksAfterEarlyStartup(UE::MainLoop::FContext&)
{
#if WITH_ENGINE
	TSharedPtr<IInstallBundleManager> BundleManager = IInstallBundleManager::GetPlatformInstallBundleManager();

	//Now that our EarlyStartupScreen is finished, lets take the necessary steps to mount paks, apply .ini cvars, and open the shader libraries if we installed content we expect to handle
	//If using a bundle manager, assume its handling all this stuff and that we don't have to do it.
	if (BundleManager == nullptr || BundleManager->IsNullInterface() || !BundleManager->SupportsEarlyStartupPatching())
	{
		// Mount Paks that were installed during EarlyStartupScreen
		// Loose streamed builds only mount explicitly requested runtime content, not cached patches from another build.
		if (FCoreDelegates::OnMountAllPakFiles.IsBound() && FPaths::HasProjectPersistentDownloadDir() && !UE::IsUsingZenLooseFileStreaming())
		{
			SCOPED_BOOT_TIMING("MountPaksAfterEarlyStartupScreen");

			FString InstalledGameContentDir = FPaths::Combine(*FPaths::ProjectPersistentDownloadDir(), TEXT("InstalledContent"), FApp::GetProjectName(), TEXT("Content"), TEXT("Paks"));
			FPlatformMisc::AddAdditionalRootDirectory(FPaths::Combine(*FPaths::ProjectPersistentDownloadDir(), TEXT("InstalledContent")));

			TArray<FString> PakFolders;
			PakFolders.Add(InstalledGameContentDir);
			FCoreDelegates::OnMountAllPakFiles.Execute(PakFolders);

			// Look for any plugins installed during EarlyStartupScreen
			IPluginManager::Get().RefreshPluginsList();
			IPluginManager::Get().LoadModulesForEnabledPlugins(ELoadingPhase::PreEarlyLoadingScreen);
		}

		DumpEarlyReads(GLaunch.PreInit.bDumpEarlyConfigReads, GLaunch.PreInit.bDumpEarlyPakFileReads, GLaunch.PreInit.bForceQuitAfterEarlyReads);

		//Reapply CVars after our EarlyLoadScreen
		if(GLaunch.PreInit.bWithConfigPatching)
		{
			SCOPED_BOOT_TIMING("ReapplyCVarsFromIniAfterEarlyStartupScreen");
			HandleConfigReload(GLaunch.PreInit.bWithConfigPatching);
		}

		//Handle opening shader library after our EarlyLoadScreen
		{
			LLM_SCOPE(ELLMTag::Shaders);
			SCOPED_BOOT_TIMING("FShaderCodeLibrary::OpenLibrary");

			// Open the game library which contains the material shaders.
			FShaderCodeLibrary::OpenLibrary(FApp::GetProjectName(), FPaths::ProjectContentDir());
			for (const FString& RootDir : FPlatformMisc::GetAdditionalRootDirectories())
			{
				FShaderCodeLibrary::OpenLibrary(FApp::GetProjectName(), FPaths::Combine(RootDir, FApp::GetProjectName(), TEXT("Content")));
			}
			// FShaderLibrariesCollection::OpenLibrary handles secondary libraries for RFLS.

			// Now our shader code main library is opened, kick off the precompile, if already initialized
			FShaderPipelineCache::OpenPipelineFileCache(GMaxRHIShaderPlatform);
		}
	}
#if WITH_EDITOR
	else if (GAllowCookedDataInEditorBuilds)
	{
		//Handle opening shader library after our EarlyLoadScreen
		{
			LLM_SCOPE(ELLMTag::Shaders);
			SCOPED_BOOT_TIMING("FShaderCodeLibrary::OpenLibrary");

			// Open the game library which contains the material shaders.
			FShaderCodeLibrary::OpenLibrary(FApp::GetProjectName(), FPaths::ProjectContentDir());
		}
	}
#endif

#if !WITH_EDITOR
	// Let the Client open any additional named libraries requested by config. These are optional overlay libraries, and can be empty
	TArray<FString> AdditionalNamedLibraries;
	GConfig->GetArray(TEXT("ShaderCodeLibrary"), TEXT("AdditionalNamedLibraries"), AdditionalNamedLibraries, GEngineIni);
	for (const FString& AdditionalLibraryName : AdditionalNamedLibraries)
	{
		FShaderCodeLibrary::OpenLibrary(AdditionalLibraryName, FPaths::ProjectContentDir(), /*bMonolithicOnly*/ true);
	}
#endif // !WITH_EDITOR
#endif // WITH_ENGINE
}
		
static void InitializeGameTextLocalization(UE::MainLoop::FContext&)
{
#if WITH_ENGINE
	InitGameTextLocalization();
#else
	InitEngineTextLocalization();
	InitGameTextLocalization();
	FTextLocalizationManager::Get().WaitForAsyncTasks();
#endif // WITH_ENGINE
}

static int32 InitializeAssetRegistryAndUObjectSystem()
{
#if WITH_ENGINE
	check(GLaunch.PreInit.SlowTaskPtr);
	FScopedSlowTask& SlowTask = *GLaunch.PreInit.SlowTaskPtr;

	DECLARE_SCOPE_CYCLE_COUNTER(TEXT("Initial UObject load"), STAT_InitialUObjectLoad, STATGROUP_LoadTime);

	// In order to be able to use short script package names get all script
	// package names from ini files and register them with FPackageName system.
	FPackageName::RegisterShortPackageNamesForUObjectModules();

	SlowTask.EnterProgressFrame(5);


	{
		SCOPED_BOOT_TIMING("LoadAssetRegistryModule");
		UE_SCOPED_ENGINE_ACTIVITY(TEXT("Loading AssetRegistry"));
		// If we don't do this now and the async loading thread is active, then we will attempt to load this module from a thread
		FModuleManager::Get().LoadModule("AssetRegistry");
	}
#if WITH_COREUOBJECT
	// Initialize the PackageResourceManager, which is needed to load any (non-script) Packages. It is first used in ProcessNewlyLoadedObjects (due to the loading of asset references in Class Default Objects)
	// It has to be intialized after the AssetRegistryModule; the editor implementations of PackageResourceManager relies on it
	IPackageResourceManager::Initialize();
#endif
#if WITH_EDITOR
	// Initialize the BulkDataRegistry, which registers BulkData structs loaded from Packages for later building. It uses the same lifetime as IPackageResourceManager
	IBulkDataRegistry::Initialize();
#endif

	FEmbeddedCommunication::ForceTick(5);

	// for any auto-registered functions that want to wait until main(), run them now
	// @todo loadtime: this should have phases, so caller can decide when auto-register runs [use plugin phases probably?]
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PreObjectSystemReady);

	// Make sure all UObject classes are registered and default properties have been initialized
	{
		UE_SCOPED_ENGINE_ACTIVITY(TEXT("Initializing UObject Classes"));
		ProcessNewlyLoadedUObjects();
	}

#if WITH_EDITOR

	// To make sure the shader headers are generated correctly, it needs to run after ProcessNewlyLoadedUObjects. ProcessNewlyLoadedUObjects sets up
	// the DeviceProfileManager, which is necessary to access certain console variables.
	// Also, the shader header needs to be generated before the call to GEditor->InitEditor because some modules (at least Niagara) will generate
	// and cache shaders dependencies during plugin loading so I need the shader headers at that moment.
	if (AllowShaderCompiling())
	{
		GenerateShaderHeaders();
	}

	if (!UE::Virtualization::ShouldInitializePreSlate())
	{
		// Explicit initialization of the virtualization system, after slate has initialized and we can show error dialogs.
		UE::Virtualization::Initialize(UE::Virtualization::EInitializationFlags::None);
	}
#endif //WITH_EDITOR

	// Ensure game localization has loaded before we continue
	FTextLocalizationManager::Get().WaitForAsyncTasks();

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::ObjectSystemReady);

	FEmbeddedCommunication::ForceTick(6);

#if USE_LOCALIZED_PACKAGE_CACHE
	{
		SCOPED_BOOT_TIMING("FPackageLocalizationManager::Get().PerformLazyInitialization()");
		// CoreUObject is definitely available now, so make sure the package localization cache is available
		// This may have already been initialized from the CDO creation from ProcessNewlyLoadedUObjects
		FPackageLocalizationManager::Get().PerformLazyInitialization();
	}
#endif	// USE_LOCALIZED_PACKAGE_CACHE

	{
		SCOPED_BOOT_TIMING("InitDefaultMaterials etc");
		// Default materials may have been loaded due to dependencies when loading
		// classes and class default objects. If not, do so now.
		UMaterialInterface::InitDefaultMaterials();
		UMaterialInterface::AssertDefaultMaterialsExist();
		UMaterialInterface::AssertDefaultMaterialsPostLoaded();
	}

	{
		SCOPED_BOOT_TIMING("IStreamingManager::Get()");
		// Initialize the texture streaming system (needs to happen after RHIInit and ProcessNewlyLoadedUObjects).
		IStreamingManager::Get();
	}

	SlowTask.EnterProgressFrame(5);

	// Tell the module manager is may now process newly-loaded UObjects when new C++ modules are loaded
	FModuleManager::Get().StartProcessingNewlyLoadedObjects();

	FEmbeddedCommunication::ForceTick(7);
#endif
	return 0;
}

static int32 LoadCoreAndPreLoadingScreenModules()
{
#if WITH_ENGINE
	check(GLaunch.PreInit.SlowTaskPtr);
	FScopedSlowTask& SlowTask = *GLaunch.PreInit.SlowTaskPtr;

	SlowTask.EnterProgressFrame(10);

	{
		SCOPED_BOOT_TIMING("LoadStartupCoreModules");
		if (!GEngineLoop.LoadStartupCoreModules())
		{
			// At least one startup module failed to load, return 1 to indicate an error
			return 1;
		}
	}


	SlowTask.EnterProgressFrame(10);

	{
		SCOPED_BOOT_TIMING("IProjectManager::Get().LoadModulesForProject(ELoadingPhase::PreLoadingScreen)");
		// Load up all modules that need to hook into the loading screen
		if (!UE::Projects::LoadModulesForPhase(ELoadingPhase::PreLoadingScreen))
		{
			return 1;
		}
	}
#endif

	return 0;
}

static int32 InitializeMoviePlayerAndRenderThread()
{
#if WITH_ENGINE
	check(GLaunch.PreInit.SlowTaskPtr);
	FScopedSlowTask& SlowTask = *GLaunch.PreInit.SlowTaskPtr;

#if !UE_SERVER
    //See if we have an engine loading PreLoadScreen registered, if not try to play an engine loading movie as a backup.
    if (IsMoviePlayerEnabled() && !GetMoviePlayer()->IsMovieCurrentlyPlaying())
    {
		SCOPED_BOOT_TIMING("FPreLoadScreenManager::Get()->Initialize etc");
		if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
        {
            if (FPreLoadScreenManager::Get())
            {
                if (FPreLoadScreenManager::Get()->HasRegisteredPreLoadScreenType(EPreLoadScreenTypes::EngineLoadingScreen))
                {
                    FPreLoadScreenManager::Get()->Initialize(*Renderer);
                }
                else
                {
                    //If we don't have a PreLoadScreen to show, try and initialize old flow with the movie player.
                    GetMoviePlayer()->Initialize(*Renderer, FPreLoadScreenManager::Get()->GetRenderWindow());
                }
            }
            else
            {
                GetMoviePlayer()->Initialize(*Renderer, nullptr);
            }
        }
    }
#endif

	{
		SCOPED_BOOT_TIMING("FPlatformApplicationMisc::PostInit");
		// do any post appInit processing, before the render thread is started.
		FPlatformApplicationMisc::PostInit();
	}
	SlowTask.EnterProgressFrame(5);

#if !PLATFORM_SUPPORTS_EARLY_MOVIE_PLAYBACK
	{
		SCOPED_BOOT_TIMING("PostInitRHI etc");
		FEngineLoop::PostInitRHI();
	}

	InitRenderingThread();
#endif // !PLATFORM_SUPPORTS_EARLY_MOVIE_PLAYBACK

	// Playing a movie can only happen after the rendering thread is started.
#if !UE_SERVER// && !UE_EDITOR
	if (IsMoviePlayerEnabled() && !GetMoviePlayer()->IsMovieCurrentlyPlaying())
	{
		SCOPED_BOOT_TIMING("PlayFirstPreLoadScreen etc");
		if (FPreLoadScreenManager::Get() && FPreLoadScreenManager::Get()->HasRegisteredPreLoadScreenType(EPreLoadScreenTypes::EngineLoadingScreen))
        {
            FPreLoadScreenManager::Get()->PlayFirstPreLoadScreen(EPreLoadScreenTypes::EngineLoadingScreen);
			FPreLoadScreenManager::Get()->SetEngineLoadingComplete(false);
        }
        else
        {
            // Play any non-early startup loading movies.
            GetMoviePlayer()->PlayMovie();
        }
	}
#endif

	{
		SCOPED_BOOT_TIMING("PlatformHandleSplashScreen etc");
#if !UE_SERVER
		if (!IsRunningDedicatedServer())
		{
			// show or hide splash screen based on movie
			FPlatformMisc::PlatformHandleSplashScreen(!(IsMoviePlayerEnabled() && GetMoviePlayer()->IsMovieCurrentlyPlaying()));
		}
		else
#endif
		{
			// show splash screen
			FPlatformMisc::PlatformHandleSplashScreen(true);
		}
	}

	{
		FCoreUObjectDelegates::PreGarbageCollectConditionalBeginDestroy.AddStatic(StartRenderCommandFenceBundler);
		FCoreUObjectDelegates::PostGarbageCollectConditionalBeginDestroy.AddStatic(StopRenderCommandFenceBundler);
	}

#if WITH_EDITOR
	// We need to mount the shared resources for templates (if there are any) before we try and load and game classes
	FUnrealEdMisc::Get().MountTemplateSharedPaths();

	// We need to load any animation compression settings before we load game classes
	FAnimationUtils::PreloadCompressionSettings();
#endif
	
#endif // WITH_ENGINE
	return 0;
}

static int32 ProcessRemainingStartupModules()
{
#if WITH_ENGINE
	{
		SCOPED_BOOT_TIMING("LoadStartupModules");
		if (!GEngineLoop.LoadStartupModules())
		{
			// At least one startup module failed to load, return 1 to indicate an error
			return 1;
		}
	}

	// After the PreDefault, Default and PostDefault modules, so their renderer module extensions are registered, and before GEngine->Init creates scenes.
	if (FApp::CanEverRender())
	{
		GetRendererModule().CreateExtensions();
	}
#else // !WITH_ENGINE
#if WITH_COREUOBJECT
	// Initialize the PackageResourceManager, which is needed to load any (non-script) Packages.
	IPackageResourceManager::Initialize();
#endif
#endif // WITH_ENGINE

#if WITH_COREUOBJECT
	CloseUObjectRegistration();
#endif // WITH_COREUOBJECT

#if WITH_ENGINE
	if (UOnlineEngineInterface::Get()->IsLoaded())
	{
		SetIsServerForOnlineSubsystemsDelegate(FQueryIsRunningServer::CreateStatic(&IsServerDelegateForOSS));
	}

	GLaunch.PreInit.SlowTaskPtr->EnterProgressFrame(5);
#endif
	return 0;
}

static int32 HandleCommandletExecution(FScopeCycleCounter& CycleCount_AfterStats, bool& bExecutedCommandlet)
{
	bExecutedCommandlet = false;

#if WITH_ENGINE
	bool bHasEditorToken = GLaunch.PreInit.bHasEditorToken;
	bool bIsRegularClient = GLaunch.PreInit.bIsRegularClient;
	bool bIsPossiblyUnrecognizedCommandlet = GLaunch.PreInit.bIsPossiblyUnrecognizedCommandlet;
	const FString& Token = GLaunch.PreInit.Token;
	const TCHAR* CommandletCommandLine = *GLaunch.PreInit.CommandletCommandLine;

	if (!bHasEditorToken && !IsRunningDedicatedServer())
	{
		UClass* CommandletClass = nullptr;

		if (!bIsRegularClient)
		{
			checkf(PRIVATE_GIsRunningCommandlet, TEXT("This should have been set in PreInitPreStartupScreen"));

			CommandletClass = Cast<UClass>(StaticFindFirstObject(UClass::StaticClass(), *Token, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("looking for commandlet")));
			int32 PeriodIdx;
			if (!CommandletClass && Token.FindChar('.', PeriodIdx))
			{
				// try to load module for commandlet specified before a period.
				FModuleManager::Get().LoadModule(*Token.Left(PeriodIdx));
				CommandletClass = FindFirstObject<UClass>(*Token, EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("Looking for commandlet class"));
			}
			if (!CommandletClass)
			{
				if (GLogConsole && !GIsSilent)
				{
					GLogConsole->Show(true);
				}
				UE_LOGF(LogInit, Error, "%ls looked like a commandlet, but we could not find the class.", *Token);
				RequestEngineExit(FString::Printf(TEXT("Failed to find commandlet class %s"), *Token));
				return 1;
			}

#if PLATFORM_WINDOWS || PLATFORM_MAC || PLATFORM_UNIX
			extern bool GIsConsoleExecutable;
			if (GIsConsoleExecutable)
			{
				if (GLogConsole != nullptr && GLogConsole->IsAttached())
				{
					GLog->RemoveOutputDevice(GLogConsole);
				}
				// Setup Ctrl-C handler for console application
				FPlatformMisc::SetGracefulTerminationHandler();
			}
			else
#endif
			{
				// Bring up console unless we're a silent build.
				if( GLogConsole && !GIsSilent )
				{
					GLogConsole->Show( true );
				}
			}

			// print output immediately
			setvbuf(stdout, nullptr, _IONBF, 0);

			UE_LOGF(LogInit, Log,  "Executing %ls", *CommandletClass->GetFullName() );

			// Allow commandlets to individually override those settings.
			UCommandlet* Default = CastChecked<UCommandlet>(CommandletClass->GetDefaultObject());

			if ( IsEngineExitRequested() )
			{
				// commandlet set IsEngineExitRequested() during construction
				return 1;
			}

			GIsClient = Default->IsClient;
			GIsServer = Default->IsServer;
#if WITH_EDITOR
			GIsEditor = Default->IsEditor;
#else
			if (Default->IsEditor)
			{
				UE_LOGF(LogInit, Error, "Cannot run editor commandlet %ls with game executable.", *CommandletClass->GetFullName());
				RequestEngineExit(TEXT("Tried to run commandlet in non-editor build"));
				return 1;
			}
#endif
			// Reset aux log if we don't want to log to the console window.
			if( !Default->LogToConsole )
			{
				GLog->RemoveOutputDevice( GLogConsole );
			}

			// allow the commandlet the opportunity to create a custom engine
			CommandletClass->GetDefaultObject<UCommandlet>()->CreateCustomEngine(CommandletCommandLine);
			if ( GEngine == nullptr )
			{
#if WITH_EDITOR
				if ( GIsEditor )
				{
					FString EditorEngineClassName;
					GConfig->GetString(TEXT("/Script/Engine.Engine"), TEXT("EditorEngine"), EditorEngineClassName, GEngineIni);
					UClass* EditorEngineClass = StaticLoadClass( UEditorEngine::StaticClass(), nullptr, *EditorEngineClassName);
					if (EditorEngineClass == nullptr)
					{
						UE_LOGF(LogInit, Fatal, "Failed to load Editor Engine class '%ls'.", *EditorEngineClassName);
					}

					GEngine = GEditor = NewObject<UEditorEngine>(GetTransientPackage(), EditorEngineClass);

					GEngine->ParseCommandline();

					UE_LOGF(LogInit, Log, "Initializing Editor Engine...");
					GEditor->InitEditor(&GEngineLoop);
					UE_LOGF(LogInit, Log, "Initializing Editor Engine Completed");
				}
				else
#endif
				{
					FString GameEngineClassName;
					GConfig->GetString(TEXT("/Script/Engine.Engine"), TEXT("GameEngine"), GameEngineClassName, GEngineIni);

					UClass* EngineClass = StaticLoadClass( UEngine::StaticClass(), nullptr, *GameEngineClassName);

					if (EngineClass == nullptr)
					{
						UE_LOGF(LogInit, Fatal, "Failed to load Engine class '%ls'.", *GameEngineClassName);
					}

					// must do this here so that the engine object that we create on the next line receives the correct property values
					GEngine = NewObject<UEngine>(GetTransientPackage(), EngineClass);
					check(GEngine);

					GEngine->ParseCommandline();

					UE_LOGF(LogInit, Log, "Initializing Game Engine...");
					GEngine->Init(&GEngineLoop);
					UE_LOGF(LogInit, Log, "Initializing Game Engine Completed");
				}
			}

			// Call init callbacks
			{
				SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnPostEngineInit", CoreDelegatesColor);
				FCoreDelegates::BroadcastPostEngineInit();
				FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PostEngineInit);
			}

			// Load all the post-engine init modules
			ensure(IProjectManager::Get().LoadModulesForProject(ELoadingPhase::PostEngineInit));
			ensure(IPluginManager::Get().LoadModulesForEnabledPlugins(ELoadingPhase::PostEngineInit));

			// Call module loading phases completion callbacks
			SetEngineStartupModuleLoadingComplete();

			// Disable the backlog only after module loading is complete because that gives modules
			// a chance to consume the backlog when constructing output devices.
			GLog->EnableBacklog(false);

			//run automation smoke tests now that the commandlet has had a chance to override the above flags and GEngine is available
			FAutomationTestFramework::Get().RunSmokeTests();

			UCommandlet* Commandlet = NewObject<UCommandlet>(GetTransientPackage(), CommandletClass);
			check(Commandlet);
			Commandlet->AddToRoot();

			// Execute the commandlet.
			double CommandletExecutionStartTime = FPlatformTime::Seconds();

			// Commandlets don't always handle -run= properly in the commandline so we'll provide them
			// with a custom version that doesn't have it.
			Commandlet->ParseParms( CommandletCommandLine );
#if	STATS
			// We have to close the scope, otherwise we will end with broken stats.
			CycleCount_AfterStats.StopAndResetStatId();
#endif // STATS
			UE::Stats::FStats::TickCommandletStats();

#if WITH_ENGINE
			PRIVATE_GRunningCommandletClass = CommandletClass;
#endif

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

#if WITH_ENGINE
			PRIVATE_GRunningCommandletClass = nullptr;
#endif

			UE::Stats::FStats::TickCommandletStats();

			RequestEngineExit(FString::Printf(TEXT("Commandlet %s finished execution (result %d)"), *Commandlet->GetName(), ErrorLevel));

			// Log warning/ error summary.
			if( Commandlet->ShowErrorCount )
			{
				TArray<FString> AllErrors;
				TArray<FString> AllWarnings;
				GWarn->GetErrors(AllErrors);
				GWarn->GetWarnings(AllWarnings);

				if (AllErrors.Num() || AllWarnings.Num())
				{
					SET_WARN_COLOR(COLOR_WHITE);
					UE_LOGF(LogInit, Display, "");
					UE_LOGF(LogInit, Display, "Warning/Error Summary (Unique only)");
					UE_LOGF(LogInit, Display, "-----------------------------------");

					const int32 MaxMessagesToShow = (GIsBuildMachine || FParse::Param(FCommandLine::Get(), TEXT("DUMPALLWARNINGS"))) ?
						(AllErrors.Num() + AllWarnings.Num()) : 50;

					TSet<FString> ShownMessages;
					ShownMessages.Empty(MaxMessagesToShow);

					SET_WARN_COLOR(COLOR_RED);

					for (const FString& ErrorMessage : AllErrors)
					{
						bool bAlreadyShown = false;
						ShownMessages.Add(ErrorMessage, &bAlreadyShown);

						if (!bAlreadyShown)
						{
							if (ShownMessages.Num() > MaxMessagesToShow)
							{
								SET_WARN_COLOR(COLOR_WHITE);
								UE_CLOGF(MaxMessagesToShow < AllErrors.Num(), LogInit, Display, "NOTE: Only first %d errors displayed.", MaxMessagesToShow);
								break;
							}

							UE_LOGF(LogInit, Display, "%ls", *ErrorMessage);
						}
					}

					SET_WARN_COLOR(COLOR_YELLOW);
					ShownMessages.Empty(MaxMessagesToShow);

					for (const FString& WarningMessage : AllWarnings)
					{
						bool bAlreadyShown = false;
						ShownMessages.Add(WarningMessage, &bAlreadyShown);

						if (!bAlreadyShown)
						{
							if (ShownMessages.Num() > MaxMessagesToShow)
							{
								SET_WARN_COLOR(COLOR_WHITE);
								UE_CLOGF(MaxMessagesToShow < AllWarnings.Num(), LogInit, Display, "NOTE: Only first %d warnings displayed.", MaxMessagesToShow);
								break;
							}

							UE_LOGF(LogInit, Display, "%ls", *WarningMessage);
						}
					}
				}

				// Allow the caller to request that we issue an ensure when there are any errors from the executed commandlet
				ConditionallyEnsureOnCommandletErrors(AllErrors.Num());

				UE_LOGF(LogInit, Display, "");

				if( ErrorLevel != 0 )
				{
					SET_WARN_COLOR(COLOR_RED);
					UE_LOGF(LogInit, Display, "Commandlet->Main return this error code: %d", ErrorLevel );
					UE_LOGF(LogInit, Display, "With %d error(s), %d warning(s)", AllErrors.Num(), AllWarnings.Num() );
				}
				else if( ( AllErrors.Num() == 0 ) )
				{
					SET_WARN_COLOR(AllWarnings.Num() ? COLOR_YELLOW : COLOR_GREEN);
					UE_LOGF(LogInit, Display, "Success - %d error(s), %d warning(s)", AllErrors.Num(), AllWarnings.Num() );
				}
				else
				{
					SET_WARN_COLOR(COLOR_RED);
					UE_LOGF(LogInit, Display, "Failure - %d error(s), %d warning(s)", AllErrors.Num(), AllWarnings.Num() );
				}
				CLEAR_WARN_COLOR();
			}
			else
			{
				UE_LOGF(LogInit, Display, "Finished.");
			}

			// Return an non-zero code if errors were logged and UseCommandletResultAsExitCode is false
			if (!Commandlet->UseCommandletResultAsExitCode)
			{
				if ((ErrorLevel == 0) && (GWarn->GetNumErrors() > 0))
				{
					ErrorLevel = 1;
				}
			}

			double CommandletExecutionTime = FPlatformTime::Seconds() - CommandletExecutionStartTime;
			FPlatformMemoryStats Stats = FPlatformMemory::GetStats();
			uint64 PeakPhysMemoryMB = static_cast<uint64>(Stats.PeakUsedPhysical) / (1024 * 1024);
			uint64 PeakVirtMemoryMB = static_cast<uint64>(Stats.PeakUsedVirtual) / (1024 * 1024);
			if (CommandletExecutionTime <= 60)
			{
				UE_LOGF(LogInit, Display, LINE_TERMINATOR_ANSI "Execution of commandlet took:  %.2f seconds, PeakPhysMemoryMB=%llu MB, PeakVirtMemoryMB=%llu MB", 
					CommandletExecutionTime, PeakPhysMemoryMB, PeakVirtMemoryMB);
			}
			else
			{
				FTimespan ExecutionTimeSpan = FTimespan::FromSeconds(CommandletExecutionTime);
				int32 Hours = (int32)(ExecutionTimeSpan.GetTotalHours());
				int32 Minutes = ExecutionTimeSpan.GetMinutes();
				int32 Seconds = ExecutionTimeSpan.GetSeconds();
				// Tried FText::AsTimespan here but it actually felt harder to visually parse than just explicit labeling. Leaving the
				// seconds in so that it's easy to subtract between multiple runs.
				if (Hours)
				{
					UE_LOGF(LogInit, Display, LINE_TERMINATOR_ANSI "Execution of commandlet took:  %dh %dm %ds (%.2f seconds), PeakPhysMemoryMB=%llu MB, PeakVirtMemoryMB=%llu MB", Hours, Minutes, Seconds, CommandletExecutionTime,
						PeakPhysMemoryMB, PeakVirtMemoryMB);
				}
				else
				{
					UE_LOGF(LogInit, Display, LINE_TERMINATOR_ANSI "Execution of commandlet took:  %dm %ds (%.2f seconds), PeakPhysMemoryMB=%llu MB, PeakVirtMemoryMB=%llu MB", Minutes, Seconds, CommandletExecutionTime,
						PeakPhysMemoryMB, PeakVirtMemoryMB);
				}
			}

			const bool bShouldPerformFastExit = Commandlet->FastExit || FParse::Param(FCommandLine::Get(), TEXT("fastexit"));
			if (bShouldPerformFastExit)
			{
				FPlatformMisc::RequestExitWithStatus(true, ErrorLevel);
			}

			// We're ready to exit!
			bExecutedCommandlet = true;
			return ErrorLevel;
		}
		else
		{
			// We're a regular client.
			check(bIsRegularClient);

			if (bIsPossiblyUnrecognizedCommandlet)
			{
				// here we give people a reasonable warning if they tried to use the short name of a commandlet
				UClass* TempCommandletClass = FindFirstObject<UClass>(*(Token + TEXT("Commandlet")), EFindFirstObjectOptions::None, ELogVerbosity::Warning, TEXT("Looking for commandlet class"));
				if (TempCommandletClass)
				{
					UE_LOGF(LogInit, Fatal, "You probably meant to call a commandlet. Please use the full name %ls.", *(Token+TEXT("Commandlet")));
				}
			}
		}
	}
#endif // WITH_ENGINE

	return 0;
}

static int32 FinalizePreInit()
{
#if WITH_ENGINE
	// exit if wanted.
	if( IsEngineExitRequested() )
	{
		if ( GEngine != nullptr )
		{
#if WITH_EDITOR
			if (GIsEditor)
			{
				SCOPED_NAMED_EVENT_TEXT("FCoreDelegates::OnEditorPreExit", CoreDelegatesColor);
				FEditorDelegates::OnEditorPreExit.Broadcast();
			}
#endif // WITH_EDITOR

			GEngine->PreExit();
		}
		FEngineLoop::AppPreExit();
		// appExit is called outside guarded block.
		return 1;
	}

	FEmbeddedCommunication::ForceTick(8);

	if(FParse::Param(FCommandLine::Get(),TEXT("DUMPMOVIE")))
	{
		// -1: remain on
		GIsDumpingMovie = -1;
	}

	// If dumping movie then we do NOT want on-screen messages
	GAreScreenMessagesEnabled = !GIsDumpingMovie && !GIsDemoMode;

#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(),TEXT("NOSCREENMESSAGES")))
	{
		GAreScreenMessagesEnabled = false;
	}

	if (GEngine && FParse::Param(FCommandLine::Get(), TEXT("statunit")))
	{
		GEngine->Exec(nullptr, TEXT("stat unit"));
	}

	// Don't update INI files if benchmarking or -noini
	if( FApp::IsBenchmarking() || FParse::Param(FCommandLine::Get(),TEXT("NOINI")))
	{
		GConfig->Detach( GEngineIni );
		GConfig->Detach( GInputIni );
		GConfig->Detach( GGameIni );
		GConfig->Detach( GEditorIni );
	}
#endif // !UE_BUILD_SHIPPING

	// Initialize profile visualizers.
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	FModuleManager::Get().LoadModule(TEXT("ProfileVisualizer"));
#endif

	// Init HighRes screenshot system, unless running on server
	if (!IsRunningDedicatedServer())
	{
		GetHighResScreenshotConfig().Init();
	}

	// precache compute PSOs for global shaders - enough time should have passed since loading global SM to avoid a blocking load
	if (AllowGlobalShaderLoad())
	{
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
		PrecacheComputePipelineStatesForGlobalShaders(GetRuntimeSwitchedFeatureLevel(), nullptr);
#else
		PrecacheComputePipelineStatesForGlobalShaders(GMaxRHIFeatureLevel, nullptr);
#endif
	}

	UE::RenderCommandPipe::Initialize();

#else // WITH_ENGINE
#if USE_LOCALIZED_PACKAGE_CACHE
	{
		SCOPED_BOOT_TIMING("FPackageLocalizationManager::Get().InitializeFromDefaultCache");
		FPackageLocalizationManager::Get().InitializeFromDefaultCache();
	}
#endif	// USE_LOCALIZED_PACKAGE_CACHE
#if WITH_APPLICATION_CORE
	{
		SCOPED_BOOT_TIMING("FPlatformApplicationMisc::PostInit");
		FPlatformApplicationMisc::PostInit();
	}
#endif
#endif // WITH_ENGINE

	{
		SCOPED_BOOT_TIMING("RunSmokeTests");
		//run automation smoke tests now that everything is setup to run
		FAutomationTestFramework::Get().RunSmokeTests();
	}

#if WITH_ENGINE && (!UE_BUILD_SHIPPING)
	IRHITestModule* RHIUnitTests = static_cast<IRHITestModule*>(FModuleManager::Get().GetModule(TEXT("RHITests")));
	if (RHIUnitTests)
	{
		RHIUnitTests->RunAllTests();
	}
#endif

	FEmbeddedCommunication::ForceTick(9);

	return 0;
}

// Runs an init function that returns an error level as a step
template <int32 (*Function)()>
static void LaunchStep(UE::MainLoop::FContext& Context)
{
	if (const int32 ErrorLevel = Function())
	{
		Context.RequestExit(TEXT("Engine startup failed"), ErrorLevel);
	}
}

static const UE::MainLoop::FStep GLaunchPostStartupSteps[] =
{
	{ .Id = "Launch.StartupGraphicsAndModules", .Function = LaunchStep<InitializeStartupGraphicsAndModules> },
	{ .Id = "Launch.PaksAfterEarlyStartup", .Function = MountPaksAfterEarlyStartup },
	{ .Id = "Launch.GameTextLocalization", .Function = InitializeGameTextLocalization },
	{ .Id = "Launch.AssetRegistryAndUObjectSystem", .Function = LaunchStep<InitializeAssetRegistryAndUObjectSystem> },
	{ .Id = "Launch.CoreAndPreLoadingScreenModules", .Function = LaunchStep<LoadCoreAndPreLoadingScreenModules> },
	{ .Id = "Launch.MoviePlayerAndRenderThread", .Function = LaunchStep<InitializeMoviePlayerAndRenderThread> },
	{ .Id = "Launch.RemainingStartupModules", .Function = LaunchStep<ProcessRemainingStartupModules> },
};
