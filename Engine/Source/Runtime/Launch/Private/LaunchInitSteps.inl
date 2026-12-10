// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Part of LaunchLoop.cpp, which programs compile into their own module, so this cannot be a source file of Launch.
// What FEngineLoop::Init runs, as one step table that runs top to bottom.

#if WITH_ENGINE

static void CreateEngineObject(UE::MainLoop::FContext&)
{
	GLaunch.InitSlowTask->EnterProgressFrame(10);

	FEmbeddedCommunication::ForceTick(10);

	// Figure out which UEngine variant to use.
	UClass* EngineClass = nullptr;
	if( !GIsEditor )
	{
		SCOPED_BOOT_TIMING("Create GEngine");
		// We're the game.
		FString GameEngineClassName;
		GConfig->GetString(TEXT("/Script/Engine.Engine"), TEXT("GameEngine"), GameEngineClassName, GEngineIni);
		EngineClass = StaticLoadClass( UGameEngine::StaticClass(), nullptr, *GameEngineClassName);
		if (EngineClass == nullptr)
		{
			UE_LOGF(LogInit, Fatal, "Failed to load Game Engine class '%ls'.", *GameEngineClassName);
		}
		GEngine = NewObject<UEngine>(GetTransientPackage(), EngineClass);
	}
	else
	{
#if WITH_EDITOR
		// We're UnrealEd.
		FString UnrealEdEngineClassName;
		GConfig->GetString(TEXT("/Script/Engine.Engine"), TEXT("UnrealEdEngine"), UnrealEdEngineClassName, GEngineIni);
		EngineClass = StaticLoadClass(UUnrealEdEngine::StaticClass(), nullptr, *UnrealEdEngineClassName);
		if (EngineClass == nullptr)
		{
			UE_LOGF(LogInit, Fatal, "Failed to load UnrealEd Engine class '%ls'.", *UnrealEdEngineClassName);
		}
		GEngine = GEditor = GUnrealEd = NewObject<UUnrealEdEngine>(GetTransientPackage(), EngineClass);
#else
		check(0);
#endif
	}

	FEmbeddedCommunication::ForceTick(11);

	check( GEngine );
}

static void PassLoadingScreenWindowsBackToGame(UE::MainLoop::FContext&)
{
	if (IsMoviePlayerEnabled())
	{
		GetMoviePlayer()->PassLoadingScreenWindowBackToGame();
	}
    
    if (FPreLoadScreenManager::Get())
    {
        FPreLoadScreenManager::Get()->PassPreLoadScreenWindowBackToGame();
    }
}

static void ParseEngineCommandLine(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("GEngine->ParseCommandline()");
	GEngine->ParseCommandline();

	FEmbeddedCommunication::ForceTick(12);
}

static void InitEngineLoopTime(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("InitTime");
	GEngineLoop.InitTime();
}

static void InitEngineObject(UE::MainLoop::FContext&)
{
	GLaunch.InitSlowTask->EnterProgressFrame(60);

	SCOPED_BOOT_TIMING("GEngine->Init");
	GEngine->Init(&GEngineLoop);
}

// Call init callbacks
static void BroadcastPostEngineInit(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("FCoreDelegates::OnPostEngineInit");
	FCoreDelegates::BroadcastPostEngineInit();
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PostEngineInit);
}

static void StartEngineServices(UE::MainLoop::FContext&)
{
	GLaunch.InitSlowTask->EnterProgressFrame(30);

	// initialize engine instance discovery
	if (FPlatformProcess::SupportsMultithreading())
	{
		SCOPED_BOOT_TIMING("SessionService etc");
		if (!IsRunningCommandlet())
		{
			GLaunch.SessionService = FModuleManager::LoadModuleChecked<ISessionServicesModule>("SessionServices").GetSessionService();
			
			if (GLaunch.SessionService.IsValid())
			{
				GLaunch.SessionService->Start();
			}
		}

		GLaunch.EngineService = new FEngineService();
		GLaunch.TraceService = new FTraceService();
	}
}

static void LoadPostEngineInitModules(UE::MainLoop::FContext& Context)
{
	SCOPED_BOOT_TIMING("IProjectManager::Get().LoadModulesForProject(ELoadingPhase::PostEngineInit)");
	// Load all the post-engine init modules
	if (!UE::Projects::LoadModulesForPhase(ELoadingPhase::PostEngineInit))
	{
		RequestEngineExit(TEXT("One or more modules failed PostEngineInit"));
		Context.RequestExit(TEXT("One or more modules failed PostEngineInit"), 1);
	}
}

static void CompleteStartupModuleLoading(UE::MainLoop::FContext&)
{
	// Call module loading phases completion callbacks
	SetEngineStartupModuleLoadingComplete();
}

static void DisableLogBacklog(UE::MainLoop::FContext&)
{
	// Disable the backlog only after module loading is complete because that gives modules
	// a chance to consume the backlog when constructing output devices.
	GLog->EnableBacklog(false);
}

static void StartEngineObject(UE::MainLoop::FContext&)
{
	SCOPED_BOOT_TIMING("GEngine->Start()");
	GEngine->Start();

	FEmbeddedCommunication::ForceTick(13);
}

static void WaitForLoadingScreen(UE::MainLoop::FContext&)
{
    if (FPreLoadScreenManager::Get() && FPreLoadScreenManager::Get()->HasActivePreLoadScreenType(EPreLoadScreenTypes::EngineLoadingScreen))
    {
		SCOPED_BOOT_TIMING("WaitForEngineLoadingScreenToFinish");
		FPreLoadScreenManager::Get()->SetEngineLoadingComplete(true);
        FPreLoadScreenManager::Get()->WaitForEngineLoadingScreenToFinish();
    }
    else if (IsMoviePlayerEnabled())
    {
		SCOPED_BOOT_TIMING("WaitForMovieToFinish");
		GetMoviePlayer()->WaitForMovieToFinish();
    }
}

static void EnableTraceCommandLineChannels(UE::MainLoop::FContext&)
{
	FTraceAuxiliary::EnableCommandlineChannels();
}

#if !UE_SERVER
static void InitMediaTimeSource(UE::MainLoop::FContext&)
{
	// initialize media framework
	IMediaModule* MediaModule = FModuleManager::LoadModulePtr<IMediaModule>("Media");

	if (MediaModule != nullptr)
	{
		MediaModule->SetTimeSource(MakeShareable(new FAppMediaTimeSource));
	}
}
#endif

static void LoadAutomationModules(UE::MainLoop::FContext&)
{
	FEmbeddedCommunication::ForceTick(14);

	// initialize automation worker
#if WITH_AUTOMATION_WORKER
	FModuleManager::Get().LoadModule("AutomationWorker");
#endif

	// Automation tests can be invoked locally in non-editor builds configuration (e.g. performance profiling in Test configuration)
#if WITH_ENGINE && !UE_BUILD_SHIPPING
	FModuleManager::Get().LoadModule("AutomationController");
	FModuleManager::GetModuleChecked<IAutomationControllerModule>("AutomationController").Init();
#endif
}

#if WITH_EDITOR
static void LoadSequenceRecorderModules(UE::MainLoop::FContext&)
{
	FModuleManager::Get().LoadModule(TEXT("SequenceRecorder"));
	FModuleManager::Get().LoadModule(TEXT("SequenceRecorderSections"));
}
#endif

static void SetEngineRunning(UE::MainLoop::FContext&)
{
	GIsRunning = true;

	if (!GIsEditor)
	{
		// hide a couple frames worth of rendering
		FViewport::SetGameRenderingEnabled(true, 3);
	}

	FEmbeddedCommunication::ForceTick(15);
}

static void BindStarvedGameLoop(UE::MainLoop::FContext&)
{
	FCoreDelegates::StarvedGameLoop.BindStatic(&GameLoopIsStarved);
}

static void StartThreadHeartBeat(UE::MainLoop::FContext&)
{
	// Ready to measure thread heartbeat
	FThreadHeartBeat::Get().Start();
}

static void BroadcastEngineLoopInitComplete(UE::MainLoop::FContext&)
{
	FShaderPipelineCache::PauseBatching();
   	{
#if defined(WITH_CODE_GUARD_HANDLER) && WITH_CODE_GUARD_HANDLER
         void CheckImageIntegrity();
        CheckImageIntegrity();
#endif
    }
    
    {
		SCOPED_BOOT_TIMING("FCoreDelegates::OnFEngineLoopInitComplete");
		FCoreDelegates::OnFEngineLoopInitComplete.Broadcast();
	}
	FShaderPipelineCache::ResumeBatching();
}

#if BUILD_EMBEDDED_APP
static void AllowEmbeddedSleep(UE::MainLoop::FContext&)
{
	FEmbeddedCommunication::AllowSleep(TEXT("Startup"));
	FEmbeddedCommunication::KeepAwake(TEXT("FirstTicks"), true);
}
#endif

#if UE_EXTERNAL_PROFILING_ENABLED
static void RegisterExternalProfiler(UE::MainLoop::FContext&)
{
	FExternalProfiler* ActiveProfiler = FActiveExternalProfilerBase::InitActiveProfiler();
	if (ActiveProfiler)
	{
		ActiveProfiler->Register();
	}
}
#endif		// UE_EXTERNAL_PROFILING_ENABLED

static void RunEndOfEngineInitDelegates(UE::MainLoop::FContext&)
{
	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::EndOfEngineInit);
}

static void InitHeartBeatSettings(UE::MainLoop::FContext&)
{
	FThreadHeartBeat::Get().InitSettings();
	FGameThreadHitchHeartBeat::Get().InitSettings();
}

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
static void StampFeatureLevelSwitchTelemetry(UE::MainLoop::FContext&)
{
	extern ENGINE_API void StampRuntimeFeatureLevelSwitchBootTelemetry();
	StampRuntimeFeatureLevelSwitchBootTelemetry();
}
#endif

static void LogEngineInitialized(UE::MainLoop::FContext&)
{
	// Emit logging. Don't edit! Automation looks for this to detect failures during initialization.
	UE_LOGF(LogInit, Display, "Engine is initialized. Leaving FEngineLoop::Init()");
}

static const UE::MainLoop::FStep GLaunchInitSteps[] =
{
	{ .Id = "Launch.EngineObject", .Function = CreateEngineObject },
	{ .Id = "Launch.LoadingScreenWindowsBackToGame", .Function = PassLoadingScreenWindowsBackToGame },
	{ .Id = "Launch.EngineCommandLine", .Function = ParseEngineCommandLine },
	{ .Id = "Launch.EngineLoopTime", .Function = InitEngineLoopTime },
	{ .Id = "Launch.EngineObjectInit", .Function = InitEngineObject },
	{ .Id = "Launch.PostEngineInit", .Function = BroadcastPostEngineInit },
	{ .Id = "Launch.EngineServices", .Function = StartEngineServices },
	{ .Id = "Launch.PostEngineInitModules", .Function = LoadPostEngineInitModules },
	{ .Id = "Launch.StartupModuleLoadingComplete", .Function = CompleteStartupModuleLoading },
	{ .Id = "Launch.LogBacklogOff", .Function = DisableLogBacklog },
	{ .Id = "Launch.EngineObjectStart", .Function = StartEngineObject },
	{ .Id = "Launch.LoadingScreenWait", .Function = WaitForLoadingScreen },
	{ .Id = "Launch.TraceCommandLineChannels", .Function = EnableTraceCommandLineChannels },
#if !UE_SERVER
	{ .Id = "Launch.MediaTimeSource", .Function = InitMediaTimeSource },
#endif
	{ .Id = "Launch.AutomationModules", .Function = LoadAutomationModules },
#if WITH_EDITOR
	{ .Id = "Launch.SequenceRecorderModules", .Function = LoadSequenceRecorderModules },
#endif
	{ .Id = "Launch.EngineRunning", .Function = SetEngineRunning },
	{ .Id = "Launch.StarvedGameLoop", .Function = BindStarvedGameLoop },
	{ .Id = "Launch.ThreadHeartBeat", .Function = StartThreadHeartBeat },
	{ .Id = "Launch.EngineLoopInitComplete", .Function = BroadcastEngineLoopInitComplete },
#if BUILD_EMBEDDED_APP
	{ .Id = "Launch.EmbeddedSleep", .Function = AllowEmbeddedSleep },
#endif
#if UE_EXTERNAL_PROFILING_ENABLED
	{ .Id = "Launch.ExternalProfiler", .Function = RegisterExternalProfiler },
#endif
	{ .Id = "Launch.EndOfEngineInit", .Function = RunEndOfEngineInitDelegates },
	{ .Id = "Launch.HeartBeatSettings", .Function = InitHeartBeatSettings },
#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH
	{ .Id = "Launch.FeatureLevelSwitchTelemetry", .Function = StampFeatureLevelSwitchTelemetry },
#endif
	{ .Id = "Launch.EngineInitialized", .Function = LogEngineInitialized },
};

#endif // WITH_ENGINE
