// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFMEngineTests.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Paths.h"
#include "Misc/QueuedThreadPoolWrapper.h"
#include "PipelineStateCache.h"
#include "RenderUtils.h"
#include "RequiredProgramMainCPPInclude.h"
#include "RHI.h"
#include "Shader.h"
#include "ShaderCore.h"
#include "ShaderParameterMetadata.h"
#include "Styling/UMGCoreStyle.h"
#include "AutomationTestRunner.h"
#include "NullTestRunner.h"
#include "Materials/Material.h"
#include "AutoRTFM.h"
#include "AutoRTFMTestEngine.h"
#include "AutoRTFM/AutoRTFMUE.h"
#include "AutoRTFM/AutoRTFMTestingUE.h"
#include "Serialization/BulkDataRegistry.h"
#include "UObject/CoreRedirects.h"
#include "UObject/UObjectGlobals.h"
#include "VerseInteropLogCategory.h"
#include "MockAssets.h"
#include "Logging/StructuredLog.h"
#include "Misc/OutputDeviceStdOut.h"
#include "Misc/ScopeExit.h"
#include "Sanitizer/RaceDetector.h"

#if WITH_AUTOMATION_WORKER
namespace AutoRTFM
{
	class FAutomationTestRunner;
}

typedef AutoRTFM::FAutomationTestRunner TestRunner;
#else
#error Cannot run tests in a Shipping build! Use a Test build instead.
#endif

namespace AutoRTFM
{
	void FunctionMapDumpStats();
}

DEFINE_LOG_CATEGORY(LogAutoRTFMEngineTests);

IMPLEMENT_APPLICATION(AutoRTFMEngineTests, "AutoRTFMEngineTests");

AUTORTFM_DISABLE static void PreInit();
AUTORTFM_DISABLE static void LoadModules();
AUTORTFM_DISABLE static void PostInit();
AUTORTFM_DISABLE static void TearDown();

AUTORTFM_DISABLE int main(int ArgC, char**);
AUTORTFM_DISABLE int tchar_main(int ArgC, TCHAR* ArgV[]);
AUTORTFM_DISABLE int wmain(int ArgC, TCHAR* ArgV[]);

AUTORTFM_DISABLE void InitThreadPool(bool bMultiThreaded)
{
	int32 NumThreadsInThreadPool = (bMultiThreaded && FPlatformProcess::SupportsMultithreading()) ? FPlatformMisc::NumberOfWorkerThreadsToSpawn() : 1;

#if WITH_EDITOR
	// Editor code reaches for GLargeThreadPool directly, so it has to exist, and
	// GThreadPool schedules onto it with a concurrency limit, as in LaunchEngineLoop.
	GLargeThreadPool = new FQueuedLowLevelThreadPool();
	GThreadPool = new FQueuedThreadPoolWrapper(GLargeThreadPool, NumThreadsInThreadPool);
#else
	GThreadPool = FQueuedThreadPool::Allocate();
	verify(GThreadPool->Create(NumThreadsInThreadPool, /* StackSize */ 1024 * 1024 * 8, TPri_SlightlyBelowNormal, TEXT("ThreadPool")));
#endif
}

AUTORTFM_DISABLE void ShutdownThreadPool()
{
	// GThreadPool wraps GLargeThreadPool, so it has to be destroyed first.
	GThreadPool->Destroy();
	GThreadPool = nullptr;

#if WITH_EDITOR
	GLargeThreadPool->Destroy();
	GLargeThreadPool = nullptr;
#endif
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
#if USING_INSTRUMENTATION
	UE::Sanitizer::RaceDetector::Initialize();
	ON_SCOPE_EXIT
	{
		UE::Sanitizer::RaceDetector::Shutdown();
	};
#endif

    AutoRTFM::Testing::PrintCallstackOnCrash(/* 30 min timeout */ 60 * 30);

	FString OriginalCmdLine;

#if !(defined(PLATFORM_XBOXONE) && PLATFORM_XBOXONE)
	// Parse original cmdline if there is one
	OriginalCmdLine = FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr);
#endif

	// Due to some code not respecting nullrhi etc.
	PRIVATE_GIsRunningCommandlet = true;
	PRIVATE_GAllowCommandletRendering = false;
	PRIVATE_GAllowCommandletAudio = false;

	// Init cmd line used for test
	{
		FString CmdLineOverride(TEXT(
				"-nullrhi "
				"-sm5 "
				"-unattended "
				"-LogCmds=\""
					"LogSlate off, "
					"LogSlateStyle off, "
					"LogUObjectBase off, "
					"LogUObjectGlobals off, "
					"LogConsoleResponse off, "
					"LogPackageLocalizationManager off, "
					"LogStreaming off, "
					"LogStreamingMissing off, "
					"LogCsvProfiler off, "
					"LogDeviceProfileManager off, "
					"LogConfig off, "
					"LogRHI off, "
					"AutoRTFMEngineTests on\""));
		CmdLineOverride += TEXT(" ");
		CmdLineOverride += OriginalCmdLine;
		FCommandLine::Set(ToCStr(CmdLineOverride));
	}

	FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();

	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("s.AllowPackageRedirectorSupport"), false))
	{
		CVar->Set(1);
	}

#if AUTORTFM_ENABLE_TEST_UTILS
	// Install the AutoRTFM memory tracking allocator to test heap allocation correctness.
	constexpr bool bRecordAllocationStackTraces = false;
	AutoRTFM::Testing::FTrackingAllocator AutoRTFMTrackingAllocator([](const char* Error)
	{
		UE_LOGF(LogAutoRTFMEngineTests, Error, "AutoRTFM tracking allocator failure: %s", Error);
	});
	AutoRTFM::Testing::InterceptExternAPIs([&](autortfm_extern_api& API)
	{
		AutoRTFMTrackingAllocator.Install(API, bRecordAllocationStackTraces);
	});
#endif // AUTORTFM_ENABLE_TEST_UTILS

	InitThreadPool(/* bMultiThreaded */ true);

	PreInit();
	LoadModules();
	PostInit();

	UAutoRTFMTestEngine* TestEngine = NewObject<UAutoRTFMTestEngine>(GetTransientPackage());
	TestEngine->SetDefaultPhysMaterial(NewObject<UPhysicalMaterial>());
	TestEngine->WorldSettingsClass = AWorldSettings::StaticClass();
	TestEngine->InitializeEngineSubsystemCollection();
	GEngine = TestEngine;

	UE_LOGF(LogAutoRTFMEngineTests, Display, "AutoRTFMEngineTests");
#if AUTORTFM_SANITIZER
	UE_LOGF(LogAutoRTFMEngineTests, Display,
		"AutoRTFM sanitizer: mode=%u, closed-write-callstacks=%u",
		static_cast<uint32>(AutoRTFM::Sanitizer::GetMode()),
		static_cast<uint32>(AutoRTFM::Sanitizer::RecordClosedWriteCallstacks()));
#endif

	bool TestsPassed = false;

	{
		TUniquePtr<TestRunner> Runner(new TestRunner());

		FString TestFilter;

		if (FParse::Value(ToCStr(OriginalCmdLine), TEXT("TestFilter="), TestFilter))
		{
			TestsPassed = Runner->RunTests(ToCStr(TestFilter));
		}
		else
		{
			TestsPassed = Runner->RunTests();
		}

	}

	/* AutoRTFM::FunctionMapDumpStats(); */

	TearDown();

	AutoRTFM::Shutdown();

	ShutdownThreadPool();

#if AUTORTFM_ENABLE_TEST_UTILS
	if (size_t NumAllocated = AutoRTFMTrackingAllocator.TotalBytesAllocated(); NumAllocated != 0)
	{
		// Change bRecordAllocationStackTraces to true to see leaked memory callstacks.
		AutoRTFMTrackingAllocator.PrintAllocationCallstacks();
		UE_LOGF(LogAutoRTFMEngineTests, Error, "AutoRTFM leaked %zu bytes", NumAllocated);
		TestsPassed = false;
	}
#endif // AUTORTFM_ENABLE_TEST_UTILS

	return TestsPassed ? 0 : 1;
}

static void TearDown()
{
	RequestEngineExit(TEXT("Shutting down AutoRTFMEngineTests"));

	FCoreDelegates::OnEnginePreExit.Broadcast();
	FCoreDelegates::OnPreExit.Broadcast();

	FPlatformApplicationMisc::TearDown();
	FPlatformMisc::PlatformTearDown();

	FCoreDelegates::OnExit.Broadcast();

	FModuleManager::Get().UnloadModulesAtShutdown();

#if STATS
	FThreadStats::StopThread();
#endif

	RHIExit();
	PipelineStateCache::Shutdown();

	FTaskGraphInterface::Shutdown();

	if (GConfig)
	{
		GConfig->Exit();
		delete GConfig;
		GConfig = nullptr;
	}

	FTraceAuxiliary::Shutdown();
	
	if (GLog)
	{
		GLog->TearDown();
	}
}

// Adds redirects to a non-existent file for all the Engine .uasset files that
// will be automatically loaded by the various engine systems. This is done to
// prevent attempted deserialization of assets that can only be loaded when
// the project is built with WITH_EDITORONLY_DATA. Unfortunately turning this
// flag on also requires WITH_EDITOR which is currently extremely difficult to
// build outside of the editor.
// HACK: SOL-6723
static void PreventLoadingOfEditorOnlyData()
{
	// Packages that must not load and that nothing mocks. A package listed here is
	// redirected to a name that does not exist, which stops the load but also makes any
	// ConstructorHelpers finder for it fail and report "CDO Constructor (X): Failed to
	// find Y" on stderr. A mock in MockAssets.cpp satisfies the finder instead of failing
	// it, so prefer adding one there.
	const TCHAR* const IncompatiblePackages[] = {
		TEXT("/CameraCalibrationCore/Materials/M_DefaultEvenSquare"),
		TEXT("/CameraCalibrationCore/Materials/M_DefaultOddSquare"),
		TEXT("/Engine/BasicShapes/Cube"),
		TEXT("/Engine/EngineDebugMaterials/M_VolumeRenderSphereTracePP"),
		TEXT("/Engine/EngineDebugMaterials/VolumeToRender"),
		TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst"),
	};
	FCoreRedirectObjectName InvalidName(NAME_None, NAME_None, TEXT("/Engine/DoesNotExist"));
	TArray<FCoreRedirect> NewRedirects;
	for (const TCHAR* PackageName : IncompatiblePackages)
	{
		NewRedirects.Emplace(ECoreRedirectFlags::Type_Package,
			FCoreRedirectObjectName(NAME_None, NAME_None, PackageName),
			InvalidName);
	}
	FCoreRedirects::Initialize();
	FCoreRedirects::AddRedirectList(NewRedirects, TEXT("AutoRTFMEngineTests.PreventLoadingOfEditorOnlyData"));
	FCoreRedirects::AddKnownMissing(ECoreRedirectFlags::Type_Package, InvalidName);
}

#if UE_ALLOW_ENGINE_STDIO_OUTPUT
// Only this program's own category reaches the console, so a run prints exactly the test runner's results and nothing from the
// engine's startup. Wraps FOutputDeviceStdOutput rather than reimplementing it so console-vs-pipe handling and verbosity
// (Display and above) stay in one place.
class FCategoryFilteredStdOutput final : public FOutputDevice
{
public:
	explicit FCategoryFilteredStdOutput(FName InCategory)
		: Category(InCategory)
	{
	}

	bool CanBeUsedOnAnyThread() const final { return true; }
	bool CanBeUsedOnPanicThread() const final { return true; }

	void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& InCategory) final
	{
		Serialize(V, Verbosity, InCategory, -1.0);
	}

	void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& InCategory, double Time) final
	{
		if (InCategory == Category)
		{
			StdOutput.Serialize(V, Verbosity, InCategory, Time);
		}
	}

	void SerializeRecord(const UE::FLogRecord& Record) final
	{
		if (Record.GetCategoryName() == Category)
		{
			StdOutput.SerializeRecord(Record);
		}
	}

	void Flush() final
	{
		StdOutput.Flush();
	}

private:
	FName Category;
	FOutputDeviceStdOutput StdOutput;
};

// Outlives GLog->TearDown() in TearDown(), which removes every output device before this is destroyed at exit.
static TUniquePtr<FCategoryFilteredStdOutput> GTestResultsStdOutput;
#endif // UE_ALLOW_ENGINE_STDIO_OUTPUT

static void PreInit()
{
	PreventLoadingOfEditorOnlyData();

	AutoRTFM::InitializeForUE();

	// We enable the AutoRTFM runtime as the tests depend on it.
	AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFM::ForTheRuntime::AutoRTFM_Enabled);

	FGenericPlatformOutputDevices::SetupOutputDevices();

#if UE_ALLOW_ENGINE_STDIO_OUTPUT
	// SetupOutputDevices routes UE_LOG only to the file log; test results must also reach the console for Dev.py and CI.
	GTestResultsStdOutput = MakeUnique<FCategoryFilteredStdOutput>(LogAutoRTFMEngineTests.GetCategoryName());
	GLog->AddOutputDevice(GTestResultsStdOutput.Get());
#endif

	GError = FPlatformApplicationMisc::GetErrorOutputDevice();
	GWarn = FPlatformApplicationMisc::GetFeedbackContext();

	FPlatformMisc::PlatformInit();
#if WITH_APPLICATION_CORE
	FPlatformApplicationMisc::Init();
#endif
	FPlatformMemory::Init();

#if WITH_COREUOBJECT
	// Initialize the PackageResourceManager, which is needed to load any (non-script) Packages. It is first used in ProcessNewlyLoadedObjects (due to the loading of asset references in Class Default Objects)
	// It has to be initialized after the AssetRegistryModule; the editor implementations of PackageResourceManager relies on it
	IPackageResourceManager::Initialize();
#endif

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::FileSystemReady);

	FConfigCacheIni::InitializeConfigSystem();

	// Config overrides
	GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsNotConsideredByGC"), 0, GEngineIni);
	GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsInProgram"), 500000, GEngineIni);
	GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsInGame"), 500000, GEngineIni);
	GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsInEditor"), 500000, GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("AIControllerClassName"), TEXT("/Script/AIModule.AIController"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultLightFunctionMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultDeferredDecalMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);
	GConfig->SetString(TEXT("/Script/Engine.Engine"), TEXT("DefaultPostProcessMaterialName"), TEXT("/Engine/Transient.MockDefaultMaterial"), GEngineIni);

	GGameThreadId = FPlatformTLS::GetCurrentThreadId();
	GIsGameThreadIdInitialized = true;

	FTaskGraphInterface::Startup(FPlatformMisc::NumberOfCores());
	FTaskGraphInterface::Get().AttachToThread(ENamedThreads::GameThread);

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::TaskGraphSystemReady);

#if STATS
	FThreadStats::StartThread();
#endif

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::StatSystemReady);

	// Ensure GCachedScalabilityCVars.bInitialized is set (required by some mesh components)
	FTaskTagScope::SwapTag(ETaskTag::EGameThread);
	extern void ScalabilityCVarsSinkCallback();
	ScalabilityCVarsSinkCallback();
}

static void LoadModules()
{
	// This program does not run the normal Launch shader-directory setup. Register
	// mappings before modules or class default objects can hash shader source.
	if (!AllShaderSourceDirectoryMappings().Contains(TEXT("/Engine")))
	{
		AddShaderSourceDirectoryMapping(TEXT("/Engine"), FPlatformProcess::ShaderDir());
	}

#if WITH_EDITOR
	if (!AllShaderSourceDirectoryMappings().Contains(TEXT("/Plugin/FX/Niagara")))
	{
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/FX/Niagara"), FPaths::EnginePluginsDir() / TEXT("FX/Niagara/Shaders"));
	}
	if (!AllShaderSourceDirectoryMappings().Contains(TEXT("/Plugin/Runtime/HairStrands")))
	{
		AddShaderSourceDirectoryMapping(TEXT("/Plugin/Runtime/HairStrands"), FPaths::EnginePluginsDir() / TEXT("Runtime/HairStrands/Shaders"));
	}
#endif

	// Always attempt to load CoreUObject. It requires additional pre-init which is called from its module's StartupModule method.
#if WITH_COREUOBJECT
	// Always register the UObjects callback for VNI and general consistency with the callbacks ProcessNewlyLoadedUObjects calls.
	RegisterModularObjectsProcessing();
	FModuleManager::Get().LoadModule(TEXT("CoreUObject"));

#if WITH_EDITOR
	IBulkDataRegistry::Initialize();
#endif

	// Arrange for the editor-only asset mocks to be created during
	// ProcessNewlyLoadedUObjects, before the class default objects that load them
	// are constructed.
	RegisterMockAssets();

	FCoreDelegates::OnInit.Broadcast();
#endif  // WITH_COREUOBJECT

	FCoreStyle::ResetToDefault();
	FUMGCoreStyle::ResetToDefault();

	// Create a mock default material to keep the material system happy
	UMaterial* MockMaterial = NewObject<UMaterial>(GetTransientPackage(), UMaterial::StaticClass(), TEXT("MockDefaultMaterial"), RF_Transient | RF_MarkAsRootSet);

	// Commit the deferred shader parameter and shader type registrations, and build the uniform
	// buffer struct layouts. These are required before the RHI initializes the global render
	// resources (uniform buffer creation asserts on uninitialized layouts).
	FShaderParametersMetadataRegistration::CommitAll();
	FShaderTypeRegistration::CommitAll();
	FShaderParametersMetadata::InitializeAllUniformBufferStructs();

	FDelayedAutoRegisterHelper::RunAndClearDelayedAutoRegisterDelegates(EDelayedRegisterRunPhase::PreRHIInit);

	// Initialize a real (Null) RHI so that tests can construct real renderer scenes (FScene).
	// Because we run as a commandlet, RHIInit() always selects NullDrv. FNullDynamicRHI::Init()
	// initializes the data-driven shader platform info, selects the SM5 shader platform (we pass
	// -sm5 on our command line), and initializes all global render resources via
	// FRenderResource::InitPreRHIResources().
	RHIInit(/* bHasEditorToken */ false);
	PipelineStateCache::Init();
	RenderUtilsInit();

	// Pin every feature level to the platform's SM5 shader platform (as selected by the NullRHI
	// from the -sm5 command line switch) before ProcessNewlyLoadedUObjects constructs class
	// default objects. Using the platform's own shader platform (rather than say hardcoding
	// SP_PCD3D_SM5) matters: FShaderPlatformCachedIniValue asserts when a shader platform's ini
	// platform differs from the platform we are running on.
	for (unsigned Index = 0; Index < ERHIFeatureLevel::Num; Index++)
	{
		GShaderPlatformForFeatureLevel[Index] = GMaxRHIShaderPlatform;
	}

	// ChaosEngineSolvers requires ChaosSolvers. We're not able to call ProcessNewlyLoadedObjects before this module is loaded.
	FModuleManager::Get().LoadModule(TEXT("ChaosSolvers"));
	ProcessNewlyLoadedUObjects();

	// The ConvexHull solver requires initializing the Shewchuk Exact Predicates, which is part of the GeometryCore init.
	FModuleManager::Get().LoadModule(TEXT("GeometryCore"));

	FModuleManager::Get().LoadModule(TEXT("UnrealEngineExperimental"));
	FModuleManager::Get().LoadModule(TEXT("VersePrint"));

	// No further modules are loaded by this harness after this point. This mirrors
	// the engine startup boundary so cached startup-dependent code can be tested.
	SetEngineStartupModuleLoadingComplete();

	//FModuleManager::Get().LoadModule(TEXT("IrisCore"));
}

static void PostInit()
{
#if WITH_COREUOBJECT
	// Required for GC to be allowed.
	if (GUObjectArray.IsOpenForDisregardForGC())
	{
		GUObjectArray.CloseDisregardForGC();
	}
#endif

	// Disable ini file operations
	GConfig->DisableFileOperations();

	// Disable warnings about VNI module loading order: "VNI module `...` was loaded before `VerseNative` or
	// `Solaris`." WITH_VERSE_COMPILER is disabled in AutoRTFMEngineTests, so we cannot load all of Solaris.
	LogVerseInterop.SetVerbosity(ELogVerbosity::Error);
}
