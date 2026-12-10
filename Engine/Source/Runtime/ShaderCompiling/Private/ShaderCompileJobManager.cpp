// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderCompileJobManager.h"
#include "ShaderCompileJobsPrivate.h"
#include "ShaderCompiler/ShaderCompilerInternal.h"
#include "ShaderCompilerDerivedDataBuild.h"
#include "ClearReplacementShaders.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DistributedBuildControllerInterface.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IShaderFormat.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Internationalization/LocKeyFuncs.h"
#include "IOS/IOSPlatformProperties.h"
#include "Logging/StructuredLog.h"
#include "Mac/MacPlatformProperties.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FeedbackContext.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CookStats.h"
#include "ProfilingDebugging/DiagnosticTable.h"
#include "ProfilingDebugging/LoadTimeTracker.h"
#include "ProfilingDebugging/StallDetector.h"
#include "RenderUtils.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "ShaderCodeLibrary.h"
#include "ShaderCompileWorkerUtil.h"
#include "ShaderDiagnostics.h"
#include "ShaderPlatformCachedIniValue.h"
#include "ShaderPlatformConfig.h"
#include "ShaderSerialization.h"
#include "ShaderSymbolExport.h"
#include "StaticBoundShaderState.h"
#include "StereoRenderUtils.h"
#include "Tasks/Task.h"
#include "UObject/DevObjectVersion.h"
#include "UObject/UObjectIterator.h"
#include "Math/UnitConversion.h"
#include "ColorManagement/ColorSpace.h"

#if WITH_EDITOR
#include "Serialization/ArchiveSavePackageDataBuffer.h"
#include "UObject/UObjectGlobals.h"
#include "DerivedDataCache.h"
#include "DerivedDataRequestOwner.h"
#include "ShaderCacheSandbox.h"
#endif

#include <type_traits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(ShaderCompileJobManager)

#define LOCTEXT_NAMESPACE "ShaderCompiler"

DEFINE_LOG_CATEGORY(LogShaderCompilers);

LLM_DEFINE_TAG(ShaderCompiler);

static TAutoConsoleVariable<bool> CVarDebugDumpJobInputHashes(
	TEXT("r.ShaderCompiler.DebugDumpJobInputHashes"),
	false,
	TEXT("If true, the job input hash will be dumped alongside other debug data (as an empty DebugHash_<hash> file) for every job, rather than only for the job which ran the compile"),
	ECVF_ReadOnly);

static TAutoConsoleVariable<bool> CVarDebugDumpJobDiagnostics(
	TEXT("r.ShaderCompiler.DebugDumpJobDiagnostics"),
	false,
	TEXT("If true, all diagnostic messages (errors and warnings) for each shader job will be dumped alongside other debug data (in Diagnostics.txt)"),
	ECVF_ReadOnly);

static TAutoConsoleVariable<bool> CVarDebugDumpShaderCode(
	TEXT("r.ShaderCompiler.DebugDumpShaderCode"),
	false,
	TEXT("If true, each shader job with debug information enabled will dump a ShaderCode.bin containing the contents of the output shader code object (the contents of this can differ for each shader format; note that this is the data that is hashed to produce the hash named by the OutputHash_<hash> file)"),
	ECVF_ReadOnly);

static TAutoConsoleVariable<bool> CVarDebugDumpShaderCodePlatformHashes(
	TEXT("r.ShaderCompiler.DebugDumpShaderCodePlatformHashes"),
	false,
	TEXT("If true, each shader job will dump an empty PlatformHash_<hash> file naming the shader code hash as reported by the platform compiler (if the associated shader format registers this hash with the shader stats).\n")
	TEXT("Since that hash names the file, a shader format is required to report it as hex digits and asserts if it reports anything else.\n")
	TEXT("Note the distinction between this and the hash named by the OutputHash_<hash> file - these files can be used to find shaders which have identical code and only result in different output hashes due to diffs in other metadata."),
	ECVF_ReadOnly);

static TAutoConsoleVariable<bool> CVarDebugDumpDetailedShaderSource(
	TEXT("r.ShaderCompiler.DebugDumpDetailedShaderSource"),
	false,
	TEXT("If true, each shader job which has debug output enabled also dumps <shader>_Stripped.usf: the preprocessed source with comments, line directives and whitespace-only lines removed, which is the version hashed for inclusion in the job input hash when the preprocessed job cache is enabled.\n")
	TEXT("This is not written for a shader which sets CFLAG_DisableSourceStripping, since nothing is stripped in that case.\n")
	TEXT("Regardless of this setting, <shader>.usf holds the unmodified output of the preprocessing step as constructed by the PreprocessShader implementation of the IShaderFormat, and <shader>_Final.usf holds the source as passed to the platform compiler, written only when the IShaderFormat compile function modifies the source after preprocessing."),
	ECVF_ReadOnly);

int32 GShaderCompilerAllowDistributedCompilation = 1;
static FAutoConsoleVariableRef CVarShaderCompilerAllowDistributedCompilation(
	TEXT("r.ShaderCompiler.AllowDistributedCompilation"),
	GShaderCompilerAllowDistributedCompilation,
	TEXT("If 0, only local (spawned by the engine) ShaderCompileWorkers will be used. If 1, SCWs will be distributed using one of several possible backends (XGE, FASTBuild, SN-DBS)"),
	ECVF_Default
);

int32 GMaxNumDumpedShaderSources = 10;
static FAutoConsoleVariableRef CVarShaderCompilerMaxDumpedShaderSources(
	TEXT("r.ShaderCompiler.MaxDumpedShaderSources"),
	GMaxNumDumpedShaderSources,
	TEXT("Maximum number of preprocessed shader sources to dump as a build artifact on shader compile errors. By default 10."),
	ECVF_ReadOnly
);

bool GDebugDumpWorkerCrashLog = false;
static FAutoConsoleVariableRef CVarDebugDumpWorkerCrashLog(
	TEXT("r.ShaderCompiler.DebugDumpWorkerCrashLog"),
	GDebugDumpWorkerCrashLog,
	TEXT("If true, the ShaderCompileWorker will dump its entire log to the Saved folder when a crash is detected."),
	ECVF_ReadOnly
);

static TAutoConsoleVariable<int> CVarShaderCompilerLogSlowJobThreshold(
	TEXT("r.ShaderCompiler.LogSlowJobThreshold"),
	30,
	TEXT("If a single compilation job's compile time exceeds the specified value (in seconds), info about the job will be automatically logged for investigation."),
	ECVF_Default
);

namespace ShaderCompiler
{
	FString GetTargetPlatformName(const ITargetPlatform* TargetPlatform)
	{
		if (TargetPlatform)
		{
			return TargetPlatform->PlatformName();
		}

		return TEXT("(current)");
	}

	bool IsRemoteCompilingAllowed()
	{
		// commandline switches override the CVars
		static bool bDisabledFromCommandline = FParse::Param(FCommandLine::Get(), TEXT("NoRemoteShaderCompile"));
		if (bDisabledFromCommandline)
		{
			return false;
		}

		return GShaderCompilerAllowDistributedCompilation != 0;
	}
} // namespace ShaderCompiler

static float GRegularWorkerTimeToLive = 20.0f;
static float GBuildWorkerTimeToLive = 600.0f;


template<class EnumType>
constexpr auto& CastEnumToUnderlyingTypeReference(EnumType& Type)
{
	static_assert(std::is_enum_v<EnumType>, "");
	using UnderType = __underlying_type(EnumType);
	return reinterpret_cast<UnderType&>(Type);
}

// Default value comes from bPromptToRetryFailedShaderCompiles in BaseEngine.ini
// This is set as a global variable to allow changing in the debugger even in release
// For example if there are a lot of content shader compile errors you want to skip over without relaunching
bool GRetryShaderCompilation = true;

static FShaderCompileJobManager::EDumpShaderDebugInfo GDumpShaderDebugInfo = FShaderCompileJobManager::EDumpShaderDebugInfo::OnError;
static FAutoConsoleVariableRef CVarDumpShaderDebugInfo(
	TEXT("r.DumpShaderDebugInfo"),
	CastEnumToUnderlyingTypeReference(GDumpShaderDebugInfo),
	TEXT("Dumps debug info for compiled shaders to GameName/Saved/ShaderDebugInfo\n")
	TEXT("When set to 1, debug info is dumped for all compiled shader\n")
	TEXT("When set to 2, it is restricted to shaders with compilation errors\n")
	TEXT("When set to 3, it is restricted to shaders with compilation errors or warnings\n")
	TEXT("The debug info is platform dependent, but usually includes a preprocessed version of the shader source.\n")
	TEXT("Global shaders automatically dump debug info if r.ShaderDevelopmentMode is enabled, this cvar is not necessary.\n")
	TEXT("On iOS, if the PowerVR graphics SDK is installed to the default path, the PowerVR shader compiler will be called and errors will be reported during the cook.")
	);

static int32 GShaderMapCompilationTimeout = 2 * 60 * 60;	// anything below an hour can hit a false positive
static FAutoConsoleVariableRef CVarShaderMapCompilationTimeout(
	TEXT("r.ShaderCompiler.ShadermapCompilationTimeout"),
	GShaderMapCompilationTimeout,
	TEXT("Maximum number of seconds a single shadermap (which can be comprised of multiple jobs) can be compiled after being considered hung.")
);

static int32 GCrashOnHungShaderMaps = 0;
static FAutoConsoleVariableRef CVarCrashOnHungShaderMaps(
	TEXT("r.ShaderCompiler.CrashOnHungShaderMaps"),
	GCrashOnHungShaderMaps,
	TEXT("If set to 1, the shader compiler will crash on hung shadermaps.")
);

static int32 GForceAllCoresForShaderCompiling = 0;
static FAutoConsoleVariableRef CVarForceAllCoresForShaderCompiling(
	TEXT("r.ForceAllCoresForShaderCompiling"),
	GForceAllCoresForShaderCompiling,
	TEXT("When set to 1, it will ignore INI settings and launch as many ShaderCompileWorker instances as cores are available.\n")
	TEXT("Improves shader throughput but for big projects it can make the machine run OOM")
);

namespace ShaderCompiler
{
	bool IsDumpShaderDebugInfoAlwaysEnabled()
	{
		return GDumpShaderDebugInfo == FShaderCompileJobManager::EDumpShaderDebugInfo::Always;
	}

} // namespace ShaderCompiler

#if ENABLE_COOK_STATS
namespace ShaderCompilerCookStats
{
	static std::atomic<double> BlockingTimeSec = 0.0;
	static std::atomic<double> ProcessAsyncResultsTimeSec = 0.0;
	std::atomic<double> AsyncCompileTimeSec = 0.0;

	static FCookStatsManager::FAutoRegisterCallback RegisterCookStats([](FCookStatsManager::AddStatFuncRef AddStat)
		{
			AddStat(TEXT("ShaderCompiler"), FCookStatsManager::CreateKeyValueArray(
				TEXT("BlockingTimeSec"), BlockingTimeSec.load(std::memory_order_relaxed),
				TEXT("AsyncCompileTimeSec"), AsyncCompileTimeSec.load(std::memory_order_relaxed),
				TEXT("ProcessAsyncResultsTimeSec"), ProcessAsyncResultsTimeSec.load(std::memory_order_relaxed)
			));
		});
}
#endif

FShaderCompileJobManager* GShaderCompileJobManager = nullptr;

bool FShaderCompileJobManager::AllTargetPlatformSupportsRemoteShaderCompiling()
{
	// no compiling support
	if (!AllowShaderCompiling())
	{
		return false;
	}

	ITargetPlatformManagerModule* TPM = GetTargetPlatformManager();	
	if (!TPM)
	{
		return false;
	}
	
	const TArray<ITargetPlatform*>& Platforms = TPM->GetActiveTargetPlatforms();
	for (int32 Index = 0; Index < Platforms.Num(); Index++)
	{
		if (!Platforms[Index]->CanSupportRemoteShaderCompile())
		{
			return false;
		}
	}
	
	return true;
}

// Returns a rank for the preference of distributed shader controllers; Higher is better.
static int32 GetShaderControllerPreferenceRank(IDistributedBuildController& Controller)
{
	const FString Name = Controller.GetName();
	if (Name.StartsWith(TEXT("UBA")))
	{
		return 2;
	}
	else if (Name.StartsWith(TEXT("XGE")))
	{
		return 1;
	}
	else
	{
		return 0;
	}
}

IDistributedBuildController* FShaderCompileJobManager::FindRemoteCompilerController() const
{
	// no controllers needed if not compiling
	if (!AllowShaderCompiling())
	{
		return nullptr;
	}

	TArray<IDistributedBuildController*> AvailableControllers = IModularFeatures::Get().GetModularFeatureImplementations<IDistributedBuildController>(IDistributedBuildController::GetModularFeatureType());

	// Prefer UBA, then XGE, and fallback to any other controller otherwise
	int32 SupportedControllerPreferenceRank = 0;
	IDistributedBuildController* SupportedController = nullptr;

	for (IDistributedBuildController* Controller : AvailableControllers)
	{
		if (Controller != nullptr && Controller->IsSupported())
		{
			const int32 PreferenceRank = GetShaderControllerPreferenceRank(*Controller);
			if (SupportedController == nullptr || SupportedControllerPreferenceRank < PreferenceRank)
			{
				SupportedController = Controller;
				SupportedControllerPreferenceRank = PreferenceRank;
			}
		}
	}

	if (SupportedController != nullptr)
	{
		// Debug artifacts are written by the compile step and read by nobody, so a controller distributing those compiles
		// has no reason to track them.
		SupportedController->AddTransientOutputFolder(GetAbsoluteShaderDebugInfoDirectory());
		SupportedController->InitializeController();
		return SupportedController;
	}

	return nullptr;
}

void FShaderCompileJobManager::ReportMemoryUsage()
{
	// This function runs from within an OOM callback. It should not take locks, as much as possible.
	constexpr bool bAllowToWaitForLock = false;
	for (const TUniquePtr<FShaderCompileThreadRunnableBase>& ThreadPtr : Threads)
	{
		ThreadPtr->PrintWorkerMemoryUsage(bAllowToWaitForLock);
	}
}

FShaderCompileJobManager::FShaderCompileJobManager() :
	bCompilingDuringGame(false),
	NumExternalJobs(0),
	AllJobs(CompileQueueSection),
	NumSingleThreadedRunsBeforeRetry(GSingleThreadedRunsIdle),
	SuppressedShaderPlatforms(0),
	BuildDistributionController(nullptr),
	bNoShaderCompilation(false),
	bAllowForIncompleteShaderMaps(false)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobManager::FShaderCompileJobManager);

	GShaderCompileJobManager = this;

	// don't perform any initialization if compiling is not allowed
	if (!AllowShaderCompiling())
	{
		// use existing flag to disable compiling
		bNoShaderCompilation = true;
		return;
	}

	bIsEngineLoopInitialized = false;
	FCoreDelegates::OnFEngineLoopInitComplete.AddLambda([&]() 
		{ 
			bIsEngineLoopInitialized = true; 
		}
	);

	WorkersBusyTime = 0;

	ShaderCompileWorkerName = FShaderCompileWorkerUtil::GetWorkerExecutablePath();
	UE_LOGF(LogShaderCompilers, Log, "Launching shader compile workers from '%ls'.", *ShaderCompileWorkerName);

	bool bLaunchDirAskedForByConfig = false;
	if (GConfig->GetBool(TEXT("DevOptions.Shaders"), TEXT("bUseShaderCompilerFromLaunchDir"), bLaunchDirAskedForByConfig, GEngineIni) && bLaunchDirAskedForByConfig)
	{
		UE_LOGF(LogShaderCompilers, Display, "[DevOptions.Shaders] bUseShaderCompilerFromLaunchDir is ignored. Pass -UseShaderCompilerFromLaunchDir on the command line to use the ShaderCompileWorker in the launch directory.");
	}

	// Read values from the engine ini
	verify(GConfig->GetBool( TEXT("DevOptions.Shaders"), TEXT("bAllowCompilingThroughWorkers"), bAllowCompilingThroughWorkers, GEngineIni ));
	verify(GConfig->GetBool( TEXT("DevOptions.Shaders"), TEXT("bAllowAsynchronousShaderCompiling"), bAllowAsynchronousShaderCompiling, GEngineIni ));

	// Explicitly load ShaderPreprocessor module so it will run its initialization step
	FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("ShaderPreprocessor"));
	
	// override the use of workers, can be helpful for debugging shader compiler code
	static const IConsoleVariable* CVarAllowCompilingThroughWorkers = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shaders.AllowCompilingThroughWorkers"), false);
#if !WITH_ENGINE
	// ShaderCompileWorker is not part of Layer 1; targets without Engine compile shaders in-process.
	bAllowCompilingThroughWorkers = false;
#endif
	if (!FPlatformProcess::SupportsMultithreading() || FParse::Param(FCommandLine::Get(), TEXT("noshaderworker")) || (CVarAllowCompilingThroughWorkers && CVarAllowCompilingThroughWorkers->GetInt() == 0))
	{
		bAllowCompilingThroughWorkers = false;
	}

	if (!FPlatformProcess::SupportsMultithreading())
	{
		bAllowAsynchronousShaderCompiling = false;
	}

	verify(GConfig->GetInt( TEXT("DevOptions.Shaders"), TEXT("MaxShaderJobBatchSize"), MaxShaderJobBatchSize, GEngineIni ));
	verify(GConfig->GetBool( TEXT("DevOptions.Shaders"), TEXT("bPromptToRetryFailedShaderCompiles"), bPromptToRetryFailedShaderCompiles, GEngineIni ));
	verify(GConfig->GetBool(TEXT("DevOptions.Shaders"), TEXT("bDebugBreakOnPromptToRetryShaderCompile"), bDebugBreakOnPromptToRetryShaderCompile, GEngineIni));
	verify(GConfig->GetBool( TEXT("DevOptions.Shaders"), TEXT("bLogJobCompletionTimes"), bLogJobCompletionTimes, GEngineIni ));
	GConfig->GetFloat(TEXT("DevOptions.Shaders"), TEXT("WorkerTimeToLive"), GRegularWorkerTimeToLive, GEngineIni);
	GConfig->GetFloat(TEXT("DevOptions.Shaders"), TEXT("BuildWorkerTimeToLive"), GBuildWorkerTimeToLive, GEngineIni);

	verify(GConfig->GetFloat( TEXT("DevOptions.Shaders"), TEXT("ProcessGameThreadTargetTime"), ProcessGameThreadTargetTime, GEngineIni ));

#if UE_BUILD_DEBUG
	// Increase budget for processing results in debug or else it takes forever to finish due to poor framerate
	ProcessGameThreadTargetTime *= 3;
#endif

	// Get the current process Id, this will be used by the worker app to shut down when it's parent is no longer running.
	ProcessId = FPlatformProcess::GetCurrentProcessId();

	// Use a working directory unique to this game, process and thread so that it will not conflict 
	// With processes from other games, processes from the same game or threads in this same process.
	// Use IFileManager to do path conversion to properly handle sandbox paths (outside of standard paths in particular).
	//ShaderBaseWorkingDirectory = FPlatformProcess::ShaderWorkingDir() / FString::FromInt(ProcessId) + TEXT("/");

	{
		FGuid Guid;
		Guid = FGuid::NewGuid();
		FString LegacyShaderWorkingDirectory = FPaths::ProjectIntermediateDir() / TEXT("Shaders/WorkingDirectory/")  / FString::FromInt(ProcessId) + TEXT("/");
		ShaderBaseWorkingDirectory = FPaths::ShaderWorkingDir() / *Guid.ToString(EGuidFormats::Digits) + TEXT("/");
		UE_LOGF(LogShaderCompilers, Log, "Guid format shader working directory is %d characters bigger than the processId version (%ls).", ShaderBaseWorkingDirectory.Len() - LegacyShaderWorkingDirectory.Len(), *LegacyShaderWorkingDirectory );
	}

	if (!IFileManager::Get().DeleteDirectory(*ShaderBaseWorkingDirectory, false, true))
	{
		UE_LOGF(LogShaderCompilers, Fatal, "Could not delete the shader compiler working directory '%ls'.", *ShaderBaseWorkingDirectory);
	}
	else
	{
		UE_LOGF(LogShaderCompilers, Log, "Cleaned the shader compiler working directory '%ls'.", *ShaderBaseWorkingDirectory);
	}
	FString AbsoluteBaseDirectory = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*ShaderBaseWorkingDirectory);
	FPaths::NormalizeDirectoryName(AbsoluteBaseDirectory);
	AbsoluteShaderBaseWorkingDirectory = AbsoluteBaseDirectory + TEXT("/");

	// Initialize the shader debug info path; this internally uses a local static var so we create it as early as possible in the init loop to avoid thread safety issues 
	GetShaderDebugInfoPath();

	CalculateNumberOfCompilingThreads(FPlatformMisc::NumberOfCores(), FPlatformMisc::NumberOfCoresIncludingHyperthreads());

	// Launch local and remote shader compiling threads
	{
		constexpr bool bDelayCompileThreadsExecution = true;
		FShaderCompileThreadRunnableBase* RemoteCompileThread = LaunchRemoteShaderCompilingThread(bDelayCompileThreadsExecution);

		if (!bUseOnlyDistributedCompilationThread)
		{
			LaunchLocalShaderCompilingThread(bDelayCompileThreadsExecution);
		}

		for (const auto& Thread : Threads)
		{
			Thread->StartThread();
		}
	}

	OutOfMemoryDelegateHandle = FCoreDelegates::GetOutOfMemoryDelegate().AddRaw(this, &FShaderCompileJobManager::ReportMemoryUsage);

	// Ensure directory for dumping worker crash log exits before launching workers
	if (GDebugDumpWorkerCrashLog)
	{
		FString CustomCrashLogsDir;
		if (FParse::Value(FCommandLine::Get(), TEXT("ShaderCompileWorkerCrashLogsDir="), CustomCrashLogsDir))
		{
			WorkerCrashLogBaseDirectory = MoveTemp(CustomCrashLogsDir);
		}
		else if (GIsBuildMachine)
		{
			WorkerCrashLogBaseDirectory = GetBuildMachineArtifactBasePath();
		}

		// If this is empty, fall back to relative paths and the default log directory
		if (!WorkerCrashLogBaseDirectory.IsEmpty() && !IFileManager::Get().DirectoryExists(*WorkerCrashLogBaseDirectory))
		{
			if (!IFileManager::Get().MakeDirectory(*WorkerCrashLogBaseDirectory, true))
			{
				const uint32 ErrorCode = FPlatformMisc::GetLastError();
				UE_LOGF(LogShaderCompilers, Warning, "Failed to create directory for ShaderCompileWorker crash logs '%ls' (Error Code: %u)", *WorkerCrashLogBaseDirectory, ErrorCode);
			}
		}
	}
}

FShaderCompileThreadRunnableBase* FShaderCompileJobManager::LaunchShaderCompilingThread(TUniquePtr<FShaderCompileThreadRunnableBase>&& NewShaderCompilingThread, bool bDelayThreadExecution)
{
	// Take ownership of new shader compiling thread
	FShaderCompileThreadRunnableBase* ThreadRef = NewShaderCompilingThread.Get();
	Threads.Add(MoveTemp(NewShaderCompilingThread));

	if (!bDelayThreadExecution)
	{
		ThreadRef->StartThread();
	}

	return ThreadRef;
}

FShaderCompileThreadRunnableBase* FShaderCompileJobManager::LaunchRemoteShaderCompilingThread(bool bDelayThreadExecution)
{
	// Check if there already is a distributed compile thread
	if (FShaderCompileThreadRunnableBase* DistributedCompileThread = FindShaderCompilingThread(EShaderCompilerWorkerType::Distributed))
	{
		return DistributedCompileThread;
	}

	// Check if remote compiling is allowed and find distributed controller
	const bool bCanUseRemoteCompiling = bAllowCompilingThroughWorkers && ShaderCompiler::IsRemoteCompilingAllowed() && AllTargetPlatformSupportsRemoteShaderCompiling();

#if WITH_EDITOR
	if (bCanUseRemoteCompiling && AllowShaderCompiling() && UE::FShaderCompileDerivedDataBuildThreadRunnable::IsEnabled())
	{
		UE_LOGF(LogShaderCompilers, Display, "Using derived data builds for shader compilation");
		bUseOnlyDistributedCompilationThread = true;
		return LaunchShaderCompilingThread(MakeUnique<UE::FShaderCompileDerivedDataBuildThreadRunnable>(this), bDelayThreadExecution);
	}
#endif

	BuildDistributionController = bCanUseRemoteCompiling ? FindRemoteCompilerController() : nullptr;

	if (BuildDistributionController)
	{
		// Initialize distributed controller with worker limits if the controller also supports local workers
		BuildDistributionController->SetMaxLocalWorkers(GetNumLocalWorkers());

		// Allocate distributed shader compiling thread
		UE_LOGF(LogShaderCompilers, Display, "Using %ls for shader compilation", *BuildDistributionController->GetName());
		TUniquePtr<FShaderCompileThreadRunnableBase> RemoteCompileThread = MakeUnique<FShaderCompileDistributedThreadRunnable_Interface>(this, *BuildDistributionController);

		const bool bExclusiveRemoteShaderCompiling = FParse::Param(FCommandLine::Get(), TEXT("ExclusiveRemoteShaderCompiling"));
		const bool bDistributedControllerSupportsLocalWorkers = BuildDistributionController->SupportsLocalWorkers();

		bUseOnlyDistributedCompilationThread = bDistributedControllerSupportsLocalWorkers || bExclusiveRemoteShaderCompiling;
		return LaunchShaderCompilingThread(MoveTemp(RemoteCompileThread), bDelayThreadExecution);
	}

	// Print information why no distributed shader compiler controller was launched, since local compilation is usually only the fallback
	if (bCanUseRemoteCompiling)
	{
		UE_LOGF(LogShaderCompilers, Display, "No distributed shader compiler controller found");
	}
	else if (!AllTargetPlatformSupportsRemoteShaderCompiling())
	{
		UE_LOGF(LogShaderCompilers, Display, "Distributed shader compilation is not supported for all target platforms");
	}
	else
	{
		UE_LOGF(LogShaderCompilers, Display, "Distributed shader compilation is disabled");
	}

	return nullptr;
}

FShaderCompileThreadRunnableBase* FShaderCompileJobManager::LaunchLocalShaderCompilingThread(bool bDelayThreadExecution)
{
	// Check if there already is a local compile thread
	if (FShaderCompileThreadRunnableBase* LocalCompileThread = FindShaderCompilingThread(EShaderCompilerWorkerType::LocalThread))
	{
		return LocalCompileThread;
	}

	// Allocate local shader compiling thread
	UE_LOGF(LogShaderCompilers, Display, "Using %d local workers for shader compilation", NumShaderCompilingThreads);
	TUniquePtr<FShaderCompileThreadRunnableBase> LocalThread = MakeUnique<FShaderCompileThreadRunnable>(this);

	if (GIsBuildMachine)
	{
		int32 MinSCWsToSpawnBeforeWarning = 8; // optional, default to 8
		GConfig->GetInt(TEXT("DevOptions.Shaders"), TEXT("MinSCWsToSpawnBeforeWarning"), MinSCWsToSpawnBeforeWarning, GEngineIni);
		if (NumShaderCompilingThreads < static_cast<uint32>(MinSCWsToSpawnBeforeWarning))
		{
			UE_LOGF(LogShaderCompilers, Warning, "Only %d SCWs will be spawned, which will result in longer shader compile times.", NumShaderCompilingThreads);
		}
	}

	if (FShaderCompileThreadRunnableBase* Thread = LaunchShaderCompilingThread(MoveTemp(LocalThread), bDelayThreadExecution))
	{
		bUseOnlyDistributedCompilationThread = false;
		return Thread;
	}

	return nullptr;
}

FShaderCompileThreadRunnableBase* FShaderCompileJobManager::FindShaderCompilingThread(EShaderCompilerWorkerType InWorkerType)
{
	for (const auto& Thread : Threads)
	{
		if (Thread->GetWorkerType() == InWorkerType)
		{
			return Thread.Get();
		}
	}
	return nullptr;
}

void FShaderCompileJobManager::OnShaderCompilingThreadStarted(FShaderCompileThreadRunnableBase* /*Thread*/)
{
	// Update assigned priority ranges for all threads
	AssignShaderCompilingThreadJobPriorities();
}

void FShaderCompileJobManager::OnShaderCompilingThreadStopped(FShaderCompileThreadRunnableBase* Thread)
{
	// If the manager is shutting down, ignore this notification
	if (bIsManagerShuttingDown)
	{
		return;
	}

	// Remove shader compiling thread from list of active threads
	for (auto Iter = Threads.CreateIterator(); Iter; ++Iter)
	{
		if (Iter->Get() == Thread)
		{
			// Move thread ownership to shutdown task. Its memory needs to be kept alive until the thread has finished.
			// Let the task system handle this deferred deletion, since this notification callback is called within the shader compiling threads and waiting for its compiltion in this function would deadlock.
			checkf((*Iter)->bForceFinish, TEXT("%s is signaled to have stopped but is not put into the right state"), (*Iter)->GetThreadName());

			const FString TaskName = FString::Printf(TEXT("ShutdownTask-%s"), Thread->GetThreadName());
			UE::Tasks::Launch(
				*TaskName,
				[Thread = MoveTemp(*Iter)](){
					Thread->WaitForCompletion();
				}
			);

			Iter.RemoveCurrent();
			break;
		}
	}

	// Update assigned priority ranges for the remaining threads
	AssignShaderCompilingThreadJobPriorities();
}

void FShaderCompileJobManager::AssignShaderCompilingThreadJobPriorities()
{
	// If there is more than one thread for shader compilation, re-arrange distribution of job priorities, to avoid all threads picking up the same type of jobs
	if (Threads.Num() >= 2)
	{
		// Only force-local jobs are guaranteed to stay on the local machine. Going wide with High priority jobs is important for the startup times,
		// since special materials use High priority. Possibly the partition by priority is too rigid in general.
		for (const auto& Thread : Threads)
		{
			FShaderCompileThreadRunnableBase* CompileThread = Thread.Get();
			switch (Thread->GetWorkerType())
			{
			case EShaderCompilerWorkerType::None:
				checkNoEntry();
				break;
			case EShaderCompilerWorkerType::LocalThread:
				CompileThread->SetPriorityRange(EShaderCompileJobPriority::Normal, EShaderCompileJobPriority::ForceLocal);
				break;
			case EShaderCompilerWorkerType::Distributed:
				CompileThread->SetPriorityRange(EShaderCompileJobPriority::Low, EShaderCompileJobPriority::ExtraHigh);
				break;
			}
		}
	}
	else if (Threads.Num() == 1)
	{
		// A single shader compiling thread must take care of all job priorities
		Threads[0]->SetPriorityRange(EShaderCompileJobPriority::Low, EShaderCompileJobPriority::ForceLocal);
	}
}

FShaderCompileJobManager::~FShaderCompileJobManager()
{
	StopThreads();
	FCoreDelegates::GetOutOfMemoryDelegate().Remove(OutOfMemoryDelegateHandle);
	GShaderCompileJobManager = nullptr;
}

void FShaderCompileJobManager::StopThreads()
{
	bIsManagerShuttingDown = true;
	for (const auto& Thread : Threads)
	{
		Thread->Stop();
		Thread->WaitForCompletion();
	}
}

void FShaderCompileJobManager::CalculateNumberOfCompilingThreads(int32 NumberOfCores, int32 NumberOfCoresIncludingHyperthreads)
{
	const int32 NumVirtualCores = NumberOfCoresIncludingHyperthreads;

	int32 NumUnusedShaderCompilingThreads;
	verify(GConfig->GetInt(TEXT("DevOptions.Shaders"), TEXT("NumUnusedShaderCompilingThreads"), NumUnusedShaderCompilingThreads, GEngineIni));

	int32 NumUnusedShaderCompilingThreadsDuringGame;
	verify(GConfig->GetInt(TEXT("DevOptions.Shaders"), TEXT("NumUnusedShaderCompilingThreadsDuringGame"), NumUnusedShaderCompilingThreadsDuringGame, GEngineIni));

	int32 ShaderCompilerCoreCountThreshold;
	verify(GConfig->GetInt(TEXT("DevOptions.Shaders"), TEXT("ShaderCompilerCoreCountThreshold"), ShaderCompilerCoreCountThreshold, GEngineIni));

	bool bForceUseSCWMemoryPressureLimits = false;
	GConfig->GetBool(TEXT("DevOptions.Shaders"), TEXT("bForceUseSCWMemoryPressureLimits"), bForceUseSCWMemoryPressureLimits, GEngineIni);

	// Don't reserve threads based on a percentage if we are in a commandlet or on a low core machine.
	// In these scenarios we should try to use as many threads as possible.
	if (!IsRunningCommandlet() && !GIsBuildMachine && NumVirtualCores > ShaderCompilerCoreCountThreshold)
	{
		// Reserve a percentage of the threads for general background work.
		float PercentageUnusedShaderCompilingThreads;
		verify(GConfig->GetFloat(TEXT("DevOptions.Shaders"), TEXT("PercentageUnusedShaderCompilingThreads"), PercentageUnusedShaderCompilingThreads, GEngineIni));

		// ensure we get a valid multiplier.
		PercentageUnusedShaderCompilingThreads = FMath::Clamp(PercentageUnusedShaderCompilingThreads, 0.0f, 100.0f) / 100.0f;

		NumUnusedShaderCompilingThreads = FMath::CeilToInt(NumVirtualCores * PercentageUnusedShaderCompilingThreads);
		NumUnusedShaderCompilingThreadsDuringGame = NumUnusedShaderCompilingThreads;
	}

	// Use all the cores on the build machines.
	if (GForceAllCoresForShaderCompiling != 0)
	{
		NumUnusedShaderCompilingThreads = 0;
	}

	NumShaderCompilingThreads = (bAllowCompilingThroughWorkers && NumVirtualCores > NumUnusedShaderCompilingThreads) ? (NumVirtualCores - NumUnusedShaderCompilingThreads) : 1;

	// Make sure there's at least one worker allowed to be active when compiling during the game
	NumShaderCompilingThreadsDuringGame = (bAllowCompilingThroughWorkers && NumVirtualCores > NumUnusedShaderCompilingThreadsDuringGame) ? (NumVirtualCores - NumUnusedShaderCompilingThreadsDuringGame) : 1;

	// On machines with few cores, each core will have a massive impact on compile time, so we prioritize compile latency over editor performance during the build
	if (NumVirtualCores <= 4)
	{
		NumShaderCompilingThreads = NumVirtualCores - 1;
		NumShaderCompilingThreadsDuringGame = NumVirtualCores - 1;
	}
#if PLATFORM_DESKTOP
	else if (GIsBuildMachine || bForceUseSCWMemoryPressureLimits)
	{
		// Cooker ends up running OOM so use a simple heuristic based on some INI values
		float CookerMemoryUsedInGB = 0.0f;
		float MemoryToLeaveForTheOSInGB = 0.0f;
		float MemoryUsedPerSCWProcessInGB = 0.0f;
		bool bFoundEntries = true;
		bFoundEntries = bFoundEntries && GConfig->GetFloat(TEXT("DevOptions.Shaders"), TEXT("CookerMemoryUsedInGB"), CookerMemoryUsedInGB, GEngineIni);
		bFoundEntries = bFoundEntries && GConfig->GetFloat(TEXT("DevOptions.Shaders"), TEXT("MemoryToLeaveForTheOSInGB"), MemoryToLeaveForTheOSInGB, GEngineIni);
		bFoundEntries = bFoundEntries && GConfig->GetFloat(TEXT("DevOptions.Shaders"), TEXT("MemoryUsedPerSCWProcessInGB"), MemoryUsedPerSCWProcessInGB, GEngineIni);
		if (bFoundEntries)
		{
			uint32 PhysicalGBRam = FPlatformMemory::GetPhysicalGBRam();
			float AvailableMemInGB = (float)PhysicalGBRam - CookerMemoryUsedInGB;
			if (AvailableMemInGB > 0.0f)
			{
				if (AvailableMemInGB > MemoryToLeaveForTheOSInGB)
				{
					AvailableMemInGB -= MemoryToLeaveForTheOSInGB;
				}
				else
				{
					UE_LOGF(LogShaderCompilers, Display, "Machine has %d GBs of RAM, cooker might take %f GBs, but not enough memory left for the OS! (Requested %f GBs for the OS)", PhysicalGBRam, CookerMemoryUsedInGB, MemoryToLeaveForTheOSInGB);
				}
			}
			else
			{
				UE_LOGF(LogShaderCompilers, Display, "Machine has %d GBs of RAM, but cooker might take %f GBs!", PhysicalGBRam, CookerMemoryUsedInGB);
			}
			if (MemoryUsedPerSCWProcessInGB > 0.0f)
			{
				float NumSCWs = AvailableMemInGB / MemoryUsedPerSCWProcessInGB;
				NumShaderCompilingThreads = FMath::RoundToInt(NumSCWs);

				bool bUseVirtualCores = true;
				GConfig->GetBool(TEXT("DevOptions.Shaders"), TEXT("bUseVirtualCores"), bUseVirtualCores, GEngineIni);
				uint32 MaxNumCoresToUse = bUseVirtualCores ? NumVirtualCores : NumberOfCores;
				NumShaderCompilingThreads = FMath::Clamp<uint32>(NumShaderCompilingThreads, 1, MaxNumCoresToUse - 1);
				NumShaderCompilingThreadsDuringGame = FMath::Min<int32>(NumShaderCompilingThreads, NumShaderCompilingThreadsDuringGame);
			}
		}
		else if (bForceUseSCWMemoryPressureLimits)
		{
			UE_LOGF(LogShaderCompilers, Warning, "bForceUseSCWMemoryPressureLimits was set but missing one or more prerequisite setting(s): CookerMemoryUsedInGB, MemoryToLeaveForTheOSInGB, MemoryUsedPerSCWProcessInGB.  Ignoring bForceUseSCWMemoryPressureLimits");
		}

		if (GIsBuildMachine)
		{
			// force crashes on hung shader maps on build machines, to prevent builds running for days
			GCrashOnHungShaderMaps = 1;
		}
	}
#endif

	NumShaderCompilingThreads = FMath::Max<int32>(1, NumShaderCompilingThreads);
	NumShaderCompilingThreadsDuringGame = FMath::Max<int32>(1, NumShaderCompilingThreadsDuringGame);

	NumShaderCompilingThreadsDuringGame = FMath::Min<int32>(NumShaderCompilingThreadsDuringGame, NumShaderCompilingThreads);
}

void FShaderCompileJobManager::OnMachineResourcesChanged(int32 NumberOfCores, int32 NumberOfCoresIncludingHyperthreads)
{
	CalculateNumberOfCompilingThreads(NumberOfCores, NumberOfCoresIncludingHyperthreads);

	if (BuildDistributionController)
	{
		BuildDistributionController->SetMaxLocalWorkers(GetNumLocalWorkers());
	}

	for (const auto& Thread : Threads)
	{
		Thread->OnMachineResourcesChanged();
	}
}

void FShaderCompileJobManager::OnDistributedShaderCompilingChanged()
{
	if (BuildDistributionController)
	{
		// Only update conditions if local shader compiling thread was initially disabled but is now required
		const bool bDistributedControllerSupportsLocalWorkers = BuildDistributionController->SupportsLocalWorkers();
		if (bUseOnlyDistributedCompilationThread && !bDistributedControllerSupportsLocalWorkers)
		{
			// Launch local shader compiling thread, since the distributed controller no longer supports local workers
			if (LaunchLocalShaderCompilingThread() != nullptr)
			{
				bUseOnlyDistributedCompilationThread = false;
			}
		}
	}
}

int32 FShaderCompileJobManager::GetNumPendingJobs() const
{
	return AllJobs.GetNumPendingJobs();
}

int32 FShaderCompileJobManager::GetNumOutstandingJobs() const
{
	return AllJobs.GetNumOutstandingJobs();
}

FShaderCompileJobManager::EDumpShaderDebugInfo FShaderCompileJobManager::GetDumpShaderDebugInfo() const
{
	if (GDumpShaderDebugInfo < EDumpShaderDebugInfo::Never || GDumpShaderDebugInfo > EDumpShaderDebugInfo::OnErrorOrWarning)
	{
		return EDumpShaderDebugInfo::Never;
	}

	return static_cast<FShaderCompileJobManager::EDumpShaderDebugInfo>(GDumpShaderDebugInfo);
}

EShaderDebugInfoFlags FShaderCompileJobManager::GetDumpShaderDebugInfoFlags() const
{
	EShaderDebugInfoFlags Flags = EShaderDebugInfoFlags::Default;
	
	if (CVarDebugDumpJobInputHashes.GetValueOnAnyThread())
	{
		Flags |= EShaderDebugInfoFlags::InputHash;
	}

	if (CVarDebugDumpJobDiagnostics.GetValueOnAnyThread())
	{
		Flags |= EShaderDebugInfoFlags::Diagnostics;
	}

	if (CVarDebugDumpShaderCode.GetValueOnAnyThread())
	{
		Flags |= EShaderDebugInfoFlags::ShaderCodeBinary;
	}

	if (CVarDebugDumpShaderCodePlatformHashes.GetValueOnAnyThread())
	{
		Flags |= EShaderDebugInfoFlags::ShaderCodePlatformHashes;
	}

	if (CVarDebugDumpDetailedShaderSource.GetValueOnAnyThread())
	{
		Flags |= EShaderDebugInfoFlags::DetailedSource;
	}

	return Flags;
}

FString FShaderCompileJobManager::CreateShaderDebugInfoPath(const FShaderCompilerInput& ShaderCompilerInput) const
{
	return ShaderCompilerInput.GetOrCreateShaderDebugInfoPath();
}

bool FShaderCompileJobManager::ShouldRecompileToDumpShaderDebugInfo(const FShaderCompileJob& Job) const
{
	return ShouldRecompileToDumpShaderDebugInfo(Job.Input, Job.Output, Job.bSucceeded);
}

bool FShaderCompileJobManager::ShouldRecompileToDumpShaderDebugInfo(const FShaderCompilerInput& Input, const FShaderCompilerOutput& Output, bool bSucceeded) const
{
	if (Input.DumpDebugInfoPath.IsEmpty())
	{
		const EDumpShaderDebugInfo DumpShaderDebugInfo = GetDumpShaderDebugInfo();
		const bool bErrors = !bSucceeded;
		const bool bWarnings = Output.Errors.Num() > 0;

		bool bShouldDump = true;
		if (GIsBuildMachine)
		{
			// Build machines dump these as build artifacts and they should only upload so many due to size constraints.
			bShouldDump = (NumDumpedShaderSources < GMaxNumDumpedShaderSources);
		}

		if (DumpShaderDebugInfo == EDumpShaderDebugInfo::OnError)
		{
			return bShouldDump && (bErrors);
		}
		else if (DumpShaderDebugInfo == EDumpShaderDebugInfo::OnErrorOrWarning || Output.bForceDumpDebugInfo)
		{
			return bShouldDump && (bErrors || bWarnings);
		}
	}

	return false;
}

void FShaderCompileJobManager::ReleaseJob(FShaderCommonCompileJobPtr& Job)
{
	ReleaseJob(Job.GetReference());
	Job.SafeRelease();
}

void FShaderCompileJobManager::ReleaseJob(FShaderCommonCompileJob* Job)
{
	Job->PendingShaderMap.SafeRelease();
	Job->UpdateStatus(EShaderCompileJobStatus::Released);
	AllJobs.RemoveJob(Job);
}

void FShaderCompileJobManager::SubmitJobs(TArray<FShaderCommonCompileJobPtr>& NewJobs, const FString MaterialBasePath, const FString PermutationString)
{
	LLM_SCOPE_BYTAG(ShaderCompiler);

	// make sure no compiling can start if not allowed
	if (!AllowShaderCompiling())
	{
		return;
	}
	
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobManager::SubmitJobs);
	check(!FPlatformProperties::RequiresCookedData());

	if (NewJobs.Num() == 0)
	{
		return;
	}

	check(GShaderCompilerStats);
	if (FShaderCompileJob* SingleJob = NewJobs[0]->GetSingleShaderJob()) //assume that all jobs are for the same platform
	{
		GShaderCompilerStats->RegisterCompiledShaders(NewJobs.Num(), SingleJob->Input.Target.GetPlatform(), MaterialBasePath, PermutationString);
	}
	else
	{
		GShaderCompilerStats->RegisterCompiledShaders(NewJobs.Num(), SP_NumPlatforms, MaterialBasePath, PermutationString);
	}

	{
		FScopeLock Lock(&CompileQueueSection);
		for (auto& Job : NewJobs)
		{
			FPendingShaderMapCompileResultsPtr& PendingShaderMap = ShaderMapJobs.FindOrAdd(Job->Id);
			if (!PendingShaderMap)
			{
				PendingShaderMap = new FPendingShaderMapCompileResults();
			}
			PendingShaderMap->NumPendingJobs.Increment();
			Job->PendingShaderMap = PendingShaderMap;
		}

		// in the case of submitting jobs from worker threads we need to be sure that the lock extends to
		// include AllJobs.SubmitJobs().  This will increase contention for the lock, but this will let us
		// prototype getting shader translation and preprocessing being done on worker threads.
		if (IsInGameThread())
		{
			Lock.Unlock();
		}

		AllJobs.SubmitJobs(NewJobs);
	}

	UpdateNumRemainingAssets();
}

void FShaderCompileJobManager::TransferJobsToLocalWorker(TArray<FShaderCommonCompileJobPtr>& JobsToTransfer)
{
	// Make sure we have a local shader compiling thread
	if (FindShaderCompilingThread(EShaderCompilerWorkerType::LocalThread) == nullptr)
	{
		LaunchLocalShaderCompilingThread();
	}

	FScopeLock Lock(&CompileQueueSection);
	AllJobs.TransferJobsToLocalWorker(JobsToTransfer);
}

bool FShaderCompileJobManager::IsCompilingShaderMap(uint32 Id)
{
	if (Id != 0u)
	{
		FScopeLock Lock(&CompileQueueSection);
		FPendingShaderMapCompileResultsPtr* PendingShaderMapPtr = ShaderMapJobs.Find(Id);
		if (PendingShaderMapPtr)
		{
			return true;
		}

		FShaderMapFinalizeResults* FinalizedShaderMapPtr = PendingFinalizeShaderMaps.Find(Id);
		if (FinalizedShaderMapPtr)
		{
			return true;
		}
	}
	return false;
}

FShaderCompileJob* FShaderCompileJobManager::PrepareShaderCompileJob(uint32 Id, const FShaderCompileJobKey& Key, EShaderCompileJobPriority Priority)
{
	// don't allow any jobs if not allowed
	if (!AllowShaderCompiling())
	{
		return nullptr;
	}

#if WITH_EDITOR
	// Check if shader type overrides job priority
	check(Key.ShaderType != nullptr);
	const EShaderCompileJobPriority OverrideJobPriority = Key.ShaderType->GetOverrideJobPriority();
	Priority = (OverrideJobPriority < EShaderCompileJobPriority::Num ? FMath::Max(OverrideJobPriority, Priority) : Priority);
#endif

	return AllJobs.PrepareJob(Id, Key, Priority);
}

FShaderPipelineCompileJob* FShaderCompileJobManager::PreparePipelineCompileJob(uint32 Id, const FShaderPipelineCompileJobKey& Key, EShaderCompileJobPriority Priority)
{
	// don't allow any jobs if not allowed
	if (!AllowShaderCompiling())
	{
		return nullptr;
	}

#if WITH_EDITOR
	// Check if shader types in pipeline override job priority and pick highest one
	check(Key.ShaderPipeline != nullptr);
	for (const FShaderType* ShaderType : Key.ShaderPipeline->GetStages())
	{
		const EShaderCompileJobPriority OverrideJobPriority = ShaderType->GetOverrideJobPriority();
		Priority = (OverrideJobPriority < EShaderCompileJobPriority::Num ? FMath::Max(OverrideJobPriority, Priority) : Priority);
	}
#endif

	return AllJobs.PrepareJob(Id, Key, Priority);
}

void FShaderCompileJobManager::ProcessFinishedJob(FShaderCommonCompileJob* FinishedJob, EShaderCompileJobStatus Status)
{
	bool bIsPipelineJob = FinishedJob->Type == EShaderCompileJobType::Pipeline;
#if WITH_EDITOR
	const bool bAppendSymbolHash = FShaderSymbolExport::IsDeterministic();
#else
	const bool bAppendSymbolHash = false;
#endif
	FinishedJob->ForEachSingleShaderJob([this, bAppendSymbolHash](FShaderCompileJob& SingleJob)
		{
			// Log if requested or if there was an exceptionally slow batch, to see the offender easily
			if (bLogJobCompletionTimes || SingleJob.Output.CompileTime > (double)CVarShaderCompilerLogSlowJobThreshold.GetValueOnAnyThread())
			{
				TStringBuilder<256> JobName;
				if (SingleJob.Input.DumpDebugInfoEnabled())
				{
					JobName << SingleJob.Input.DumpDebugInfoPath;
				}
				else
				{
					JobName << SingleJob.Key.ShaderType->GetName();
					JobName.Appendf(TEXT("(permutation %d, format %s)"), SingleJob.Key.PermutationId, *SingleJob.Input.ShaderFormat.ToString());
				}
				UE_LOGF(LogShaderCompilers, Display, "Job %ls compile time exceeded threshold (%.3fs)", JobName.ToString(), SingleJob.Output.CompileTime);
			}

			// Deterministic symbol export (debug-only): give each distinct content variant a distinct
			// filename via a content-hash suffix, so the existing CoalesceDeterministicSymbols step
			// can pick the lowest-hash variant per base name. We only see fresh-from-compile output
			// here; cache-hit paths bypass FShaderCompileJobManager::ProcessFinishedJob and ingest
			// already-suffixed names from cache. Const-cast is fine — this is debug instrumentation.
			if (bAppendSymbolHash && SingleJob.bSucceeded)
			{
				for (const FShaderSymbolFile& ConstFile : SingleJob.Output.GetFinalizedCodeResource().GetSymbolFiles())
				{
					FShaderSymbolFile& File = const_cast<FShaderSymbolFile&>(ConstFile);
					if (File.Contents.IsValid() && !File.Contents->IsNull())
					{
						const uint64 HashPrefix = reinterpret_cast<const uint64*>(File.Contents->GetRawHash().GetBytes())[0];
						File.Name = FString::Printf(TEXT("%s.%016llx"), *File.Name, HashPrefix);
					}
				}
			}
		});

	AllJobs.ProcessFinishedJob(FinishedJob, Status);
}

/** Launches the worker, returns the launched process handle. */
FProcHandle FShaderCompileJobManager::LaunchWorker(const FString& WorkingDirectory, uint32 InParentProcessId, uint32 ThreadId, const FString& WorkerInputFile, const FString& WorkerOutputFile, uint32* OutWorkerProcessId)
{
	// don't allow any jobs if not allowed
	if (!AllowShaderCompiling())
	{
		return FProcHandle();
	}

	// Setup the parameters that the worker application needs
	// Surround the working directory with double quotes because it may contain a space 
	// WorkingDirectory ends with a '\', so we have to insert another to meet the Windows commandline parsing rules 
	// http://msdn.microsoft.com/en-us/library/17w5ykft.aspx 
	// Use IFileManager to do path conversion to properly handle sandbox paths (outside of standard paths in particular).
	FString WorkerAbsoluteDirectory = IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*WorkingDirectory);
	FPaths::NormalizeDirectoryName(WorkerAbsoluteDirectory);
	TStringBuilder<1024> WorkerParameters;
	WorkerParameters.Appendf(TEXT("\"%s/\" %u %u %s %s -communicatethroughfile"), *WorkerAbsoluteDirectory, InParentProcessId, ThreadId, *WorkerInputFile, *WorkerOutputFile);

	if (GIsBuildMachine)
	{
		WorkerParameters.Appendf(TEXT(" -TimeToLive=%f -buildmachine"), GBuildWorkerTimeToLive);
	}
	else
	{
		WorkerParameters.Appendf(TEXT(" -TimeToLive=%f"), GRegularWorkerTimeToLive);
	}
	if (PLATFORM_LINUX)
	{
		// suppress log generation as much as possible
		WorkerParameters << TEXT(" -logcmds=\"Global None\"");

		if (UE_BUILD_DEBUG)
		{
			// when running a debug build under Linux, make SCW crash with core for easier debugging
			WorkerParameters << TEXT(" -core");
		}
	}
	FCommandLine::BuildSubprocessCommandLine(ECommandLineArgumentFlags::ProgramContext, false /*bOnlyInherited*/, WorkerParameters);

#if USE_SHADER_COMPILER_WORKER_TRACE
	// When doing utrace functionality we can't run with -nothreading, since it won't create the utrace thread to send events.
	WorkerParameters << TEXT(" -trace=default");
#else
	WorkerParameters << TEXT(" -nothreading");
#endif // USE_SHADER_COMPILER_WORKER_TRACE

	if (GDebugDumpWorkerCrashLog)
	{
		WorkerParameters << TEXT(" -LogToMemory -DumpLogOnExitCrashOnly");

		const FString WorkerLogFilename = FString::Printf(TEXT("ShaderCompileWorker-%d.log"), ThreadId);
		if (!WorkerCrashLogBaseDirectory.IsEmpty())
		{
			WorkerParameters.Appendf(TEXT(" -AbsLog=\"%s\""), *FPaths::Combine(WorkerCrashLogBaseDirectory, WorkerLogFilename));
		}
		else
		{
			WorkerParameters.Appendf(TEXT(" -Log=%s"), *WorkerLogFilename);
		}
	}

	//Inherit the base directory from the engine process
	FString BaseDirOverride;
	if (FParse::Value(FCommandLine::Get(), TEXT("basedir="), BaseDirOverride))
	{
		WorkerParameters.Appendf(TEXT(" -basedir=\"%s\""), *BaseDirOverride);
	}

	FString BaseFromWorkingDirOverride;
	if (FParse::Value(FCommandLine::Get(), TEXT("BaseFromWorkingDir="), BaseFromWorkingDirOverride))
	{
		WorkerParameters.Appendf(TEXT(" -BaseFromWorkingDir=\"%s\""), *BaseFromWorkingDirOverride);
	}

	UE_LOGF(LogShaderCompilers, Verbose, "Launching ShaderCompileWorker.exe with arguments: %ls", *WorkerParameters);

	// Launch the worker process
	int32 PriorityModifier = -1; // below normal
	GConfig->GetInt(TEXT("DevOptions.Shaders"), TEXT("WorkerProcessPriority"), PriorityModifier, GEngineIni);

	// Disambiguate between SCW.exe missing vs other errors.
	static bool bFirstLaunch = true;
	uint32 WorkerId = 0;
	FProcHandle WorkerHandle = FPlatformProcess::CreateProc(*ShaderCompileWorkerName, *WorkerParameters, true, false, false, &WorkerId, PriorityModifier, nullptr, nullptr);
	if (WorkerHandle.IsValid())
	{
		if (OutWorkerProcessId)
		{
			*OutWorkerProcessId = WorkerId;
		}
		// Process launched at least once successfully
		bFirstLaunch = false;
	}
	else
	{
		// If this doesn't error, the app will hang waiting for jobs that can never be completed
		if (bFirstLaunch)
		{
			// When using source builds users are likely to make a mistake of not building SCW (e.g. in particular on Linux, even though default makefile target builds it).
			// Make the engine exit gracefully with a helpful message instead of a crash.
			static bool bShowedMessageBox = false;
			if (!bShowedMessageBox && !IsRunningCommandlet() && !FApp::IsUnattended())
			{
				bShowedMessageBox = true;
				FText ErrorMessage = FText::Format(LOCTEXT("LaunchingShaderCompileWorkerFailed", "Unable to launch {0} - make sure you built ShaderCompileWorker."), FText::FromString(ShaderCompileWorkerName));
				FPlatformMisc::MessageBoxExt(EAppMsgType::Ok, *ErrorMessage.ToString(),
					*LOCTEXT("LaunchingShaderCompileWorkerFailedTitle", "Unable to launch ShaderCompileWorker.").ToString());
			}
			UE_LOGF(LogShaderCompilers, Error, "Couldn't launch %ls! Make sure you build ShaderCompileWorker.", *ShaderCompileWorkerName);
			// duplicate to printf() since threaded logs may not be always flushed
			FPlatformMisc::LowLevelOutputDebugStringf(TEXT("Couldn't launch %s! Make sure you build ShaderCompileWorker.\n"), *ShaderCompileWorkerName);
			FPlatformMisc::RequestExitWithStatus(true, 1);
		}
		else
		{
			UE_LOGF(LogShaderCompilers, Fatal, "Couldn't launch %ls!", *ShaderCompileWorkerName);
		}
	}

	return WorkerHandle;
}

void FShaderCompileJobManager::AddCompiledResults(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps, int32 ShaderMapIdx, const FShaderMapFinalizeResults& Results)
{
	// merge with the previous unprocessed jobs, if any
	if (FShaderMapCompileResults const* PrevResults = CompiledShaderMaps.Find(ShaderMapIdx))
	{
		FShaderMapFinalizeResults NewResults(Results);

		NewResults.bAllJobsSucceeded = NewResults.bAllJobsSucceeded && PrevResults->bAllJobsSucceeded;
		NewResults.bSkipResultProcessing = NewResults.bSkipResultProcessing || PrevResults->bSkipResultProcessing;
		NewResults.TimeStarted = FMath::Min(NewResults.TimeStarted, PrevResults->TimeStarted);
		NewResults.bIsHung = NewResults.bIsHung || PrevResults->bIsHung;
		NewResults.FinishedJobs.Append(PrevResults->FinishedJobs);

		CompiledShaderMaps.Add(ShaderMapIdx, NewResults);
	}
	else
	{
		CompiledShaderMaps.Add(ShaderMapIdx, Results);
	}
}

/** Flushes all pending jobs for the given shader maps. */
void FShaderCompileJobManager::BlockOnShaderMapCompletion(const TArray<int32>& ShaderMapIdsToFinishCompiling, TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps)
{
	// never block if no compiling, just in case
	if (!AllowShaderCompiling())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobManager::BlockOnShaderMapCompletion);

	COOK_STAT(FScopedDurationAtomicTimer BlockingTimer(ShaderCompilerCookStats::BlockingTimeSec));
	if (bAllowAsynchronousShaderCompiling)
	{
		// Calculate how many shader jobs there are total to provide the slow task with the correct amount of work.
		int NumJobs = 0;
		{
			FScopeLock Lock(&CompileQueueSection);
			for (int32 ShaderMapIndex = 0; ShaderMapIndex < ShaderMapIdsToFinishCompiling.Num(); ShaderMapIndex++)
			{
				FPendingShaderMapCompileResultsPtr* ResultsPtr = ShaderMapJobs.Find(ShaderMapIdsToFinishCompiling[ShaderMapIndex]);
				if (ResultsPtr)
				{
					FShaderMapCompileResults* Results = *ResultsPtr;
					NumJobs += Results->NumPendingJobs.GetValue();
				}
			}
		}

		FScopedSlowTask SlowTask(NumJobs, FText::Format(LOCTEXT("BlockOnShaderMapCompletion", "Compiling Shaders ({0})"), NumJobs), GIsEditor && !IsRunningCommandlet() && UE::GetPlayInEditorID() == INDEX_NONE);
		if (NumJobs > 0)
		{
			SlowTask.MakeDialogDelayed(1.0f);
		}

		int32 NumPendingJobs = 0;
		// Keep track of previous number of pending jobs so we can update the slow task with the amount of work done.
		int32 NumPreviousPendingJobs = NumJobs;
		int32 LogCounter = 0;
		do 
		{
			NumPendingJobs = 0;
			{
				// Lock CompileQueueSection so we can access the input and output queues
				FScopeLock Lock(&CompileQueueSection);

				for (int32 ShaderMapIndex = 0; ShaderMapIndex < ShaderMapIdsToFinishCompiling.Num(); ShaderMapIndex++)
				{
					FPendingShaderMapCompileResultsPtr* ResultsPtr = ShaderMapJobs.Find(ShaderMapIdsToFinishCompiling[ShaderMapIndex]);
					if (ResultsPtr)
					{
						FShaderMapCompileResults* Results = *ResultsPtr;

						if (Results->NumPendingJobs.GetValue() == 0)
						{
							if (Results->FinishedJobs.Num() > 0)
							{
								AddCompiledResults(CompiledShaderMaps, ShaderMapIdsToFinishCompiling[ShaderMapIndex], *Results);
							}
							ShaderMapJobs.Remove(ShaderMapIdsToFinishCompiling[ShaderMapIndex]);
						}
						else
						{
							Results->CheckIfHung();
							NumPendingJobs += Results->NumPendingJobs.GetValue();
						}
					}
				}
			}

			if (NumPendingJobs > 0)
			{
				const float SleepTime =.01f;
				
				// We need to manually tick the Distributed build controller while the game thread is blocked
				// otherwise we can get stuck in a infinite loop waiting for jobs that never will be done
				// because for example, some controllers depend on the HTTP module which needs to be ticked in the main thread
				if (BuildDistributionController && IsInGameThread())
				{
					BuildDistributionController->Tick(SleepTime);
				}

				// Progress the slow task with how many jobs we've completed since last tick.  Update the slow task message with the current number of pending jobs
				// we are waiting on.
				const int32 CompletedJobsSinceLastTick = NumPreviousPendingJobs - NumPendingJobs;
				SlowTask.EnterProgressFrame(CompletedJobsSinceLastTick, FText::Format(LOCTEXT("BlockOnShaderMapCompletion", "Compiling Shaders ({0})"), NumPendingJobs));
				NumPreviousPendingJobs = NumPendingJobs;
				
				// Yield CPU time while waiting
				FPlatformProcess::Sleep(SleepTime);

				// Flush threaded logs around every 500ms or so based on Sleep of 0.01f seconds above
				if (++LogCounter > 50)
				{
					LogCounter = 0;
					GLog->FlushThreadedLogs(EOutputDeviceRedirectorFlushOptions::Async);
				}
			}
		} 
		while (NumPendingJobs > 0);
	}
	else
	{
		// Jobs only reach the compile queue once their SubmitJobs preprocess task, and any async per-shader DDC query, has
		// finished, so idle compiling threads do not mean these shader maps are done; wait on their pending counts as well.
		int32 NumActiveWorkers = 0;
		bool bHasPendingJobs = false;
		do
		{
			NumActiveWorkers = 0;
			for (const TUniquePtr<FShaderCompileThreadRunnableBase>& Thread : Threads)
			{
				NumActiveWorkers += Thread->CompilingLoop();
			}

			bHasPendingJobs = false;
			{
				FScopeLock Lock(&CompileQueueSection);
				for (int32 ShaderMapId : ShaderMapIdsToFinishCompiling)
				{
					if (FPendingShaderMapCompileResultsPtr* ResultsPtr = ShaderMapJobs.Find(ShaderMapId))
					{
						FShaderMapCompileResults* Results = *ResultsPtr;
						if (Results->NumPendingJobs.GetValue() > 0)
						{
							Results->CheckIfHung();
							bHasPendingJobs = true;
						}
					}
				}
			}

			if (NumActiveWorkers == 0 && bHasPendingJobs)
			{
				FPlatformProcess::Sleep(0.01f);
			}
		}
		while (NumActiveWorkers > 0 || bHasPendingJobs);

		for (int32 ShaderMapIndex = 0; ShaderMapIndex < ShaderMapIdsToFinishCompiling.Num(); ShaderMapIndex++)
		{
			const FPendingShaderMapCompileResultsPtr* ResultsPtr = ShaderMapJobs.Find(ShaderMapIdsToFinishCompiling[ShaderMapIndex]);

			if (ResultsPtr)
			{
				const FShaderMapCompileResults* Results = *ResultsPtr;
				check(Results->NumPendingJobs.GetValue() == 0);
				check(Results->FinishedJobs.Num() > 0);

				AddCompiledResults(CompiledShaderMaps, ShaderMapIdsToFinishCompiling[ShaderMapIndex], *Results);
				ShaderMapJobs.Remove(ShaderMapIdsToFinishCompiling[ShaderMapIndex]);
			}
		}
	}

	UpdateNumRemainingAssets();
}

void FShaderCompileJobManager::BlockOnAllShaderMapCompletion(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps)
{
	// never block if no compiling, just in case
	if (!AllowShaderCompiling())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobManager::BlockOnAllShaderMapCompletion);

	COOK_STAT(FScopedDurationAtomicTimer BlockingTimer(ShaderCompilerCookStats::BlockingTimeSec));
	if (bAllowAsynchronousShaderCompiling)
	{
		// Calculate how many shader jobs there are total to provide the slow task with the correct amount of work.
		int NumJobs = 0;
		{
			FScopeLock Lock(&CompileQueueSection);
			for (FPendingShaderMapJobs::FIterator It(ShaderMapJobs); It; ++It)
			{
				FShaderMapCompileResults* Results = It.Value();
				NumJobs += Results->NumPendingJobs.GetValue();
			}
		}

		FScopedSlowTask SlowTask(NumJobs, FText::Format(LOCTEXT("BlockOnAllShaderMapCompletion", "Compiling Shaders ({0})"), NumJobs), NumJobs && GIsEditor && !IsRunningCommandlet());
		if (NumJobs > 0)
		{
			SlowTask.MakeDialog(false, true);
		}

		int32 NumPendingJobs = 0;
		// Keep track of previous number of pending jobs so we can update the slow task with the amount of work done.
		int32 NumPreviousPendingJobs = NumJobs;

		do 
		{
			NumPendingJobs = 0;
			{
				// Lock CompileQueueSection so we can access the input and output queues
				FScopeLock Lock(&CompileQueueSection);

				int32 ShaderMapIdx = 0;
				for (FPendingShaderMapJobs::FIterator It(ShaderMapJobs); It; ++It)
				{
					FShaderMapCompileResults* Results = It.Value();

					if (Results->NumPendingJobs.GetValue() == 0)
					{
						AddCompiledResults(CompiledShaderMaps, It.Key(), *Results);
						It.RemoveCurrent();
					}
					else
					{
						Results->CheckIfHung();
						NumPendingJobs += Results->NumPendingJobs.GetValue();
					}
				}
			}

			if (NumPendingJobs > 0)
			{
				const float SleepTime =.01f;
				
				// We need to manually tick the Distributed build controller while the game thread is blocked
				// otherwise we can get stuck in a infinite loop waiting for jobs that never will be done
				// because for example, some controllers depend on the HTTP module which needs to be ticked in the main thread
				if (BuildDistributionController && IsInGameThread())
				{
					BuildDistributionController->Tick(SleepTime);
				}

				// Progress the slow task with how many jobs we've completed since last tick.  Update the slow task message with the current number of pending jobs
				// we are waiting on.
				const int32 CompletedJobsSinceLastTick = NumPreviousPendingJobs - NumPendingJobs;
				SlowTask.EnterProgressFrame(CompletedJobsSinceLastTick, FText::Format(LOCTEXT("BlockOnAllShaderMapCompletion", "Compiling Shaders ({0})"), NumPendingJobs));
				NumPreviousPendingJobs = NumPendingJobs;
				
				// Yield CPU time while waiting
				FPlatformProcess::Sleep(SleepTime);
			}
		} 
		while (NumPendingJobs > 0);
	}
	else
	{
		// Jobs only reach the compile queue once their SubmitJobs preprocess task, and any async per-shader DDC query, has
		// finished, so idle compiling threads do not mean the shader maps are done; wait on their pending counts as well.
		int32 NumActiveWorkers = 0;
		bool bHasPendingJobs = false;
		do
		{
			NumActiveWorkers = 0;
			for (const TUniquePtr<FShaderCompileThreadRunnableBase>& Thread : Threads)
			{
				NumActiveWorkers += Thread->CompilingLoop();
			}

			bHasPendingJobs = false;
			{
				FScopeLock Lock(&CompileQueueSection);
				for (FPendingShaderMapJobs::FIterator It(ShaderMapJobs); It; ++It)
				{
					FShaderMapCompileResults* Results = It.Value();
					if (Results->NumPendingJobs.GetValue() > 0)
					{
						Results->CheckIfHung();
						bHasPendingJobs = true;
					}
				}
			}

			if (NumActiveWorkers == 0 && bHasPendingJobs)
			{
				FPlatformProcess::Sleep(0.01f);
			}
		}
		while (NumActiveWorkers > 0 || bHasPendingJobs);

		check(AllJobs.GetNumPendingJobs() == 0);

		for (FPendingShaderMapJobs::FIterator It(ShaderMapJobs); It; ++It)
		{
			const FShaderMapCompileResults* Results = It.Value();
			check(Results->NumPendingJobs.GetValue()== 0);

			AddCompiledResults(CompiledShaderMaps, It.Key(), *Results);
			It.RemoveCurrent();
		}
	}

	UpdateNumRemainingAssets();
}

void FShaderCompileJobManager::PrintStats()
{
	FShaderCompilerStats LocalStats;
	GetLocalStats(LocalStats);
	LocalStats.WriteStatSummary();
}

void FShaderCompileJobManager::GetLocalStats(FShaderCompilerStats& OutStats) const
{
	if (GShaderCompilerStats)
	{
		OutStats.Aggregate(*GShaderCompilerStats);
		AllJobs.GetCachingStats(OutStats);
	}
}

FShaderCompileMemoryUsage FShaderCompileJobManager::GetExternalMemoryUsage()
{
	FShaderCompileMemoryUsage TotalMemoryUsage{};
	for (const TUniquePtr<FShaderCompileThreadRunnableBase>& ThreadPtr : Threads)
	{
		FShaderCompileMemoryUsage MemoryUsage = ThreadPtr->GetExternalWorkerMemoryUsage();
		TotalMemoryUsage.VirtualMemory += MemoryUsage.VirtualMemory;
		TotalMemoryUsage.PhysicalMemory += MemoryUsage.PhysicalMemory;
	}
	return TotalMemoryUsage;
}

static void BuildErrorStringAndReport(const FShaderDiagnosticInfo& DiagInfo, FString& ErrorString)
{
	bool bReportedDebugInfo = false;

	for (int32 ErrorIndex = 0; ErrorIndex < DiagInfo.UniqueErrors.Num(); ErrorIndex++)
	{
		FString UniqueErrorString = DiagInfo.UniqueErrors[ErrorIndex] + TEXT("\n\n");

		if (FPlatformMisc::IsDebuggerPresent())
		{
			// Using OutputDebugString to avoid any text getting added before the filename,
			// Which will throw off VS.NET's ability to take you directly to the file and line of the error when double clicking it in the output window.
			FPlatformMisc::LowLevelOutputDebugString(*UniqueErrorString);
		}
		else
		{
			UE_LOGF(LogShaderCompilers, Warning, "%ls", *UniqueErrorString);
		}

		ErrorString += UniqueErrorString;
	}
}

bool FShaderCompileJobManager::HandlePotentialRetry(TMap<int32, FShaderMapFinalizeResults>& CompletedShaderMaps)
{
#if WITH_EDITORONLY_DATA
	TArray<FShaderCommonCompileJobPtr> ReissueForDebugJobs;
	TArray<FShaderCommonCompileJobPtr> ReissueJobs;
	TArray<int32> ReissueMapIds;
	bool bInteractiveRetry = false;

	for (TMap<int32, FShaderMapFinalizeResults>::TIterator It(CompletedShaderMaps); It; ++It)
	{
		bool bAnyToReissue = false;

		FShaderMapFinalizeResults& Results = It.Value();
		// Handle retries based on r.DumpShaderDebugInfo=2/3 first; if any jobs require this we skip the interactive retry prompt until after such jobs run
		// (so the retry prompt will contain the debug info path)
		for (int32 FinishedJobIndex = 0; FinishedJobIndex < Results.FinishedJobs.Num(); ++FinishedJobIndex)
		{
			FShaderCommonCompileJobPtr Job = Results.FinishedJobs[FinishedJobIndex];
			bool bEnableDebug = false;
			Job->ForEachSingleShaderJob([this, &bEnableDebug](FShaderCompileJob& SingleJob)
				{
					// reissue the job if either we want to dump debug info for it, or a retry was requested above for any failed jobs
					bEnableDebug = ShouldRecompileToDumpShaderDebugInfo(SingleJob);
				});

			if (bEnableDebug)
			{
				bAnyToReissue = true;
				ReissueForDebugJobs.Add(Job);
				Results.FinishedJobs.RemoveAt(FinishedJobIndex--, EAllowShrinking::No);
			}
		}


		// interactive retries - prompt for global/default shaders that have errors, if we're not reissuing any jobs to dump debug info first
		if (!FApp::IsUnattended() && !Results.bAllJobsSucceeded && ReissueForDebugJobs.IsEmpty())
		{
			bool bSpecialEngineMaterial = false;
			const TCHAR* ShaderMapName = GetCompilingShaderMapName(It.Key(), bSpecialEngineMaterial);

			if (UE_LOG_ACTIVE(LogShaders, Log)
				// Always log detailed errors when a special engine material or global shader fails to compile, as those will be fatal errors
				|| bSpecialEngineMaterial
				|| It.Key() == GlobalShaderMapId)
			{
				TArray<FShaderCommonCompileJobPtr>& CompleteJobs = Results.FinishedJobs;
				FShaderDiagnosticInfo ShaderDiagInfo(CompleteJobs);
				const TCHAR* MaterialName = ShaderMapName ? ShaderMapName : TEXT("global shaders");
				FString ErrorString = FString::Printf(TEXT("%i Shader compiler errors compiling %s for platform %s:"), ShaderDiagInfo.UniqueErrors.Num(), MaterialName, *ShaderDiagInfo.TargetShaderPlatformString);
				UE_LOGF(LogShaderCompilers, Warning, "%ls", *ErrorString);
				ErrorString += TEXT("\n\n");

				bool bAnyErrorLikelyToBeCodeError = false;
				for (const FShaderCommonCompileJob* Job : ShaderDiagInfo.ErrorJobs)
				{
					bAnyErrorLikelyToBeCodeError |= Job->bErrorsAreLikelyToBeCode;
				}

				BuildErrorStringAndReport(ShaderDiagInfo, ErrorString);

				if ((bAnyErrorLikelyToBeCodeError || bPromptToRetryFailedShaderCompiles || bSpecialEngineMaterial) 
					&& !bInteractiveRetry) // break/prompt only for the first shadermap which encountered an error, to avoid dialog spam
				{
					// Use debug break in debug with the debugger attached, otherwise message box
					if (bDebugBreakOnPromptToRetryShaderCompile && FPlatformMisc::IsDebuggerPresent())
					{
						// A shader compile error has occurred, see the debug output for information.
						// Double click the errors in the VS.NET output window and the IDE will take you directly to the file and line of the error.
						// Check ErrorJobs for more state on the failed shaders, for example in-memory includes like Material.usf
						UE_DEBUG_BREAK();
						// Set GRetryShaderCompilation to true in the debugger to enable retries in debug
						// NOTE: MaterialTemplate.usf will not be reloaded when retrying!
						bInteractiveRetry = GRetryShaderCompilation;
					}
					else
					{
						if (FPlatformMisc::MessageBoxExt(EAppMsgType::YesNo, *FText::Format(NSLOCTEXT("UnrealEd", "Error_RetryShaderCompilation", "{0}\nRetry compilation?"),
							FText::FromString(ErrorString)).ToString(), TEXT("Error")) == EAppReturnType::Type::Yes)
						{
							bInteractiveRetry = true;
						}
					}
				}

				if (bInteractiveRetry)
				{
					bAnyToReissue = true;
					for (int32 FinishedJobIndex = 0; FinishedJobIndex < Results.FinishedJobs.Num(); ++FinishedJobIndex)
					{
						FShaderCommonCompileJobPtr Job = Results.FinishedJobs[FinishedJobIndex];
						if (!Job->bSucceeded)
						{
							ReissueJobs.Add(Job);
							Results.FinishedJobs.RemoveAt(FinishedJobIndex--, EAllowShrinking::No);
						}
					}
				}
			}
		}
		if (bAnyToReissue)
		{
			ReissueMapIds.Add(It.Key());
			// reset flag indicating failed jobs for a map when reissuing; we will always re-issue all failed jobs if we reissue any,
			// so the ones remaining in the results array should all be successful
			It.Value().bAllJobsSucceeded = true;
		}
	}

	if (ReissueForDebugJobs.Num())
	{
		check(ReissueJobs.IsEmpty());
		for (const FShaderCommonCompileJobPtr& DebugJob : ReissueForDebugJobs)
		{
			// if any stage of a pipeline job is reissued to dump debug info, we need to enable debug info on all stages of the job
			// since the debug information relies on debug source files existing for every stage
			FShaderCompileInternalUtilities::EnableDumpDebugInfoForRetry(*DebugJob);
		}

		ReissueJobs = MoveTemp(ReissueForDebugJobs);
	}

	if (ReissueJobs.Num())
	{
		// Flush the shader file cache so that any changes will be propagated.
		FlushShaderFileCache();

		// Reset outputs
		for (const FShaderCommonCompileJobPtr& CurrentJob : ReissueJobs)
		{
			// NOTE: Changes to MaterialTemplate.usf before retrying won't work, because the entry for Material.usf in CurrentJob.Environment.IncludeFileNameToContentsMap isn't reset
			CurrentJob->ForEachSingleShaderJob(
				[](FShaderCompileJob& SingleJob)
				{
					SingleJob.Output = FShaderCompilerOutput();
					SingleJob.PreprocessOutput = FShaderPreprocessOutput();
					SingleJob.JobStatusPtr->Reset();
				}
			);
			
			// Reset DDC query request owner
			CurrentJob->RequestOwner.Reset();
			CurrentJob->JobStatusPtr->Reset();
			CurrentJob->bInputHashSet = false;
			// Need to force reissued jobs to skip the cache queries otherwise jobs with warnings will just be cache hits and not actually recompile
			// (since debug info being enabled for a job intentionally does not affect the cached key/cached results)
			CurrentJob->bBypassCache = true;
		}

		// Submit all the jobs which we want to recompile
		SubmitJobs(ReissueJobs, FString(), FString());

		// Block until the shader maps with reissued jobs have been compiled again (this may include new jobs since submission could
		// be occurring in parallel on other threads)
		BlockOnShaderMapCompletion(ReissueMapIds, CompletedShaderMaps);

		return true;
	}
#endif	//WITH_EDITORONLY_DATA
	return false;
}

void FShaderMapCompileResults::CheckIfHung()
{
	if (!bIsHung)
	{
		double DurationSoFar = FPlatformTime::Seconds() - TimeStarted;
		if (DurationSoFar >= static_cast<double>(GShaderMapCompilationTimeout))
		{
			bIsHung = true;
			// always produce an error message first, even if going to crash, as the automation controller does not seem to be picking up Fatal messages
			UE_LOGF(LogShaderCompilers, Error, "Hung shadermap detected, time spent compiling: %f seconds, NumPendingJobs: %d, FinishedJobs: %d",
				DurationSoFar,
				NumPendingJobs.GetValue(),
				FinishedJobs.Num()
			);

			if (GCrashOnHungShaderMaps)
			{
				// Dump all pending compile jobs that are assigned to this shader map before we crash with the following Fatal error
				GShaderCompileJobManager->DumpDebugInfoForEachPendingJob([this](FShaderCommonCompileJob* Job) -> bool {
					if (Job->PendingShaderMap.GetReference() == this && !Job->bSucceeded)
					{
						Job->ForEachSingleShaderJob([](FShaderCompileJob& SingleJob) -> void {
							const double JobDuration = FPlatformTime::Seconds() - SingleJob.TimeAssignedToExecution;
							UE_LOGF(LogShaderCompilers, Log, "Job [%ls] pending for %.1f seconds", *SingleJob.Input.GenerateShaderName(), JobDuration);
						});
						return true;
					}
					return false;
				});

				UE_LOGF(LogShaderCompilers, Fatal, "Crashing on a hung shadermap, time spent compiling: %f seconds, NumPendingJobs: %d, FinishedJobs: %d",
					DurationSoFar,
					NumPendingJobs.GetValue(),
					FinishedJobs.Num()
				);
			}
		}
	}
}

void FShaderCompileJobManager::CancelCompilation(const TCHAR* MaterialName, const TArray<int32>& ShaderMapIdsToCancel)
{
	// nothing to cancel here, just in case
	if (!AllowShaderCompiling())
	{
		return;
	}

	check(IsInGameThread());
	check(!FPlatformProperties::RequiresCookedData());

	// Lock CompileQueueSection so we can access the input and output queues
	FScopeLock Lock(&CompileQueueSection);

	int32 TotalNumJobsRemoved = 0;
	TArray<int32, TInlineAllocator<16>> CanceledShaderMapIds;
	for (int32 IdIndex = 0; IdIndex < ShaderMapIdsToCancel.Num(); ++IdIndex)
	{
		int32 MapIdx = ShaderMapIdsToCancel[IdIndex];
		if (const FPendingShaderMapCompileResultsPtr* ResultsPtr = ShaderMapJobs.Find(MapIdx))
		{
			const int32 NumJobsRemoved = AllJobs.RemoveAllPendingJobsWithId(MapIdx);
	
			TotalNumJobsRemoved += NumJobsRemoved;

			FShaderMapCompileResults* ShaderMapJob = *ResultsPtr;
			const int32 PrevNumPendingJobs = ShaderMapJob->NumPendingJobs.Subtract(NumJobsRemoved);
			check(PrevNumPendingJobs >= NumJobsRemoved);

			// The shader map job result should be skipped since it is out of date.
			ShaderMapJob->bSkipResultProcessing = true;
			CanceledShaderMapIds.Add(MapIdx);
		
			if (PrevNumPendingJobs == NumJobsRemoved && ShaderMapJob->FinishedJobs.Num() == 0)
			{
				//We've removed all the jobs for this shader map so remove it.
				ShaderMapJobs.Remove(MapIdx);
			}
		}

		// Don't continue finalizing once compilation has been canceled
		// the CompilingId has been removed from ShaderMapsBeingCompiled, which will cause crash when attempting to do any further processing
		const int32 NumPendingRemoved = PendingFinalizeShaderMaps.Remove(MapIdx);
	}

	if (!CanceledShaderMapIds.IsEmpty())
	{
		for (const TUniquePtr<FShaderCompileThreadRunnableBase>& Thread : Threads)
		{
			Thread->OnShaderMapsCanceled(CanceledShaderMapIds);
		}
	}

	if (TotalNumJobsRemoved > 0)
	{
		UE_LOGF(LogShaders, Display, "CancelCompilation %ls, Removed %d jobs", MaterialName ? MaterialName : TEXT(""), TotalNumJobsRemoved);
	}
}

void FShaderCompileJobManager::FinishCompilation(const TCHAR* MaterialName, const TArray<int32>& ShaderMapIdsToFinishCompiling)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobManager::FinishCompilation);

	// nothing to do
	if (!AllowShaderCompiling())
	{
		return;
	}

	check(IsInGameThread());
	check(!FPlatformProperties::RequiresCookedData());
	const double StartTime = FPlatformTime::Seconds();

	FText StatusUpdate;
	if ( MaterialName != nullptr)
	{
		FFormatNamedArguments Args;
		Args.Add( TEXT("MaterialName"), FText::FromString( MaterialName ) );
		StatusUpdate = FText::Format( NSLOCTEXT("ShaderCompilingManager", "CompilingShadersForMaterialStatus", "Compiling shaders: {MaterialName}..."), Args );
	}
	else
	{
		StatusUpdate = NSLOCTEXT("ShaderCompilingManager", "CompilingShadersStatus", "Compiling shaders...");
	}

	FScopedSlowTask SlowTask(1, StatusUpdate, GIsEditor && !IsRunningCommandlet());
	SlowTask.EnterProgressFrame(1);

	TMap<int32, FShaderMapFinalizeResults> CompiledShaderMaps;
	CompiledShaderMaps.Append( PendingFinalizeShaderMaps );
	PendingFinalizeShaderMaps.Empty();
	BlockOnShaderMapCompletion(ShaderMapIdsToFinishCompiling, CompiledShaderMaps);

	bool bRetry = false;
	do 
	{
		bRetry = HandlePotentialRetry(CompiledShaderMaps);
	} 
	while (bRetry);

	ProcessCompiledShaderMaps(CompiledShaderMaps, FLT_MAX);
	check(CompiledShaderMaps.Num() == 0);

	const double EndTime = FPlatformTime::Seconds();

	UE_LOGF(LogShaders, Verbose, "FinishCompilation %ls %.3fs", MaterialName ? MaterialName : TEXT(""), (float)(EndTime - StartTime));
}

void FShaderCompileJobManager::FinishAllCompilation()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobManager::FinishAllCompilation);
	check(IsInGameThread());
	check(!FPlatformProperties::RequiresCookedData());
	const double StartTime = FPlatformTime::Seconds();

	TMap<int32, FShaderMapFinalizeResults> CompiledShaderMaps;
	CompiledShaderMaps.Append( PendingFinalizeShaderMaps );
	PendingFinalizeShaderMaps.Empty();
	BlockOnAllShaderMapCompletion(CompiledShaderMaps);

	bool bRetry = false;
	do 
	{
		bRetry = HandlePotentialRetry(CompiledShaderMaps);
	} 
	while (bRetry);

	ProcessCompiledShaderMaps(CompiledShaderMaps, FLT_MAX);
	check(CompiledShaderMaps.Num() == 0);

	const double EndTime = FPlatformTime::Seconds();

	UE_LOGF(LogShaders, Verbose, "FinishAllCompilation %.3fs", (float)(EndTime - StartTime));
}

void FShaderCompileJobManager::ProcessAsyncResults(bool bLimitExecutionTime, bool bBlockOnGlobalShaderCompletion)
{
	const float TimeSlice = bLimitExecutionTime ? ProcessGameThreadTargetTime : 0.f;
	ProcessAsyncResults(TimeSlice, bBlockOnGlobalShaderCompletion);
}

void FShaderCompileJobManager::DumpDebugInfoForEachPendingJob(const FShaderCompileJobCallback& PendingJobCallback) const
{
	check(PendingJobCallback);

	for (const TUniquePtr<FShaderCompileThreadRunnableBase>& ShaderCompileThread : Threads)
	{
		ShaderCompileThread->ForEachPendingJob([this, &PendingJobCallback](FShaderCommonCompileJob* Job) -> bool {
			check(Job);
			if (PendingJobCallback(Job))
			{
				// Dump debug information for current job
				FShaderCompileInternalUtilities::DumpDebugInfo(*Job);
			}
			return true; // Always perform full iteration, don't exit early
		});
	}
}

void FShaderCompileJobManager::ProcessAsyncResults(float TimeSlice, bool bBlockOnGlobalShaderCompletion)
{
	LLM_SCOPE_BYTAG(ShaderCompiler);

	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderCompileJobManager::ProcessAsyncResults)

	COOK_STAT(FScopedDurationAtomicTimer Timer(ShaderCompilerCookStats::ProcessAsyncResultsTimeSec));
	check(IsInGameThread());

	const double StartTime = FPlatformTime::Seconds();

	// No-op if nothing changed since last call, but required at the beginning for LastNumRemainingAssets to
	// be updated so that the subsequent call can notice that where was something to compile and the amount is back to 0.
	UpdateNumRemainingAssets();

	// Some controllers need to be manually ticked if the engine loop is not initialized or blocked
	// to do things like tick the HTTPModule.
	// Otherwise the results from the controller will never be processed.
	// We check for bBlockOnGlobalShaderCompletion because the BlockOnShaderMapCompletion methods already do this.
	if (!bBlockOnGlobalShaderCompletion && BuildDistributionController)
	{
		BuildDistributionController->Tick(0.0f);
	}

	// Without asynchronous compiling there is no compiling thread, so jobs nobody blocks on (e.g. on-demand requests from
	// FMaterial::TryGetShaders) only make progress when the game thread pumps the compiling loop.
	if (!bAllowAsynchronousShaderCompiling && !bBlockOnGlobalShaderCompletion && GetNumOutstandingJobs() > 0)
	{
		for (const TUniquePtr<FShaderCompileThreadRunnableBase>& Thread : Threads)
		{
			Thread->CompilingLoop();
		}
	}

	// Block on global shaders before checking for shader maps to finalize
	// So if we block on global shaders for a long time, we will get a chance to finalize all the non-global shader maps completed during that time.
	if (bBlockOnGlobalShaderCompletion)
	{
		TArray<int32> ShaderMapId;
		ShaderMapId.Add(GlobalShaderMapId);

		// Block until the global shader map jobs are complete
		BlockOnShaderMapCompletion(ShaderMapId, PendingFinalizeShaderMaps);
	}

	int32 NumCompilingShaderMaps = 0;

	{
		// Lock CompileQueueSection so we can access the input and output queues
		FScopeLock Lock(&CompileQueueSection);

		if (!bBlockOnGlobalShaderCompletion)
		{
			bCompilingDuringGame = true;
		}

		// Get all material shader maps to finalize
		//
		for (FPendingShaderMapJobs::FIterator It(ShaderMapJobs); It; ++It)
		{
			FPendingShaderMapCompileResultsPtr& Results = It.Value();
			if (Results->FinishedJobs.Num() > 0)
			{
				FShaderMapFinalizeResults& FinalizeResults = PendingFinalizeShaderMaps.FindOrAdd(It.Key());
				FinalizeResults.FinishedJobs.Append(Results->FinishedJobs);
				Results->FinishedJobs.Reset();
				FinalizeResults.bAllJobsSucceeded = FinalizeResults.bAllJobsSucceeded && Results->bAllJobsSucceeded;
			}

			checkf(Results->FinishedJobs.Num() == 0, TEXT("Failed to remove finished jobs, %d remain"), Results->FinishedJobs.Num());
			if (Results->NumPendingJobs.GetValue() == 0)
			{
				It.RemoveCurrent();
			}
		}

		NumCompilingShaderMaps = ShaderMapJobs.Num();
	}

	int32 NumPendingShaderMaps = PendingFinalizeShaderMaps.Num();

	if (PendingFinalizeShaderMaps.Num() > 0)
	{
		bool bRetry = false;
		do 
		{
			bRetry = HandlePotentialRetry(PendingFinalizeShaderMaps);
		} 
		while (bRetry);

		const float TimeBudget = TimeSlice > 0 ? TimeSlice : FLT_MAX;
		ProcessCompiledShaderMaps(PendingFinalizeShaderMaps, TimeBudget);
		check(TimeSlice > 0 || PendingFinalizeShaderMaps.Num() == 0);
	}


	if (bBlockOnGlobalShaderCompletion && TimeSlice <= 0 && !IsRunningCookCommandlet())
	{
		check(PendingFinalizeShaderMaps.Num() == 0);

		if (NumPendingShaderMaps - PendingFinalizeShaderMaps.Num() > 0)
		{
			UE_LOGF(LogShaders, Warning, "Blocking ProcessAsyncResults for %.1fs, processed %u shader maps, %u being compiled", 
				(float)(FPlatformTime::Seconds() - StartTime),
				NumPendingShaderMaps - PendingFinalizeShaderMaps.Num(), 
				NumCompilingShaderMaps);
		}
	}
	else if (NumPendingShaderMaps - PendingFinalizeShaderMaps.Num() > 0)
	{
		UE_LOGF(LogShaders, Verbose, "Completed %u async shader maps, %u more pending, %u being compiled",
			NumPendingShaderMaps - PendingFinalizeShaderMaps.Num(), 
			PendingFinalizeShaderMaps.Num(),
			NumCompilingShaderMaps);
	}

	UpdateNumRemainingAssets();
}

bool FShaderCompileJobManager::IsShaderCompilerWorkerRunning(FProcHandle & WorkerHandle)
{
	return FPlatformProcess::IsProcRunning(WorkerHandle);
}

#undef LOCTEXT_NAMESPACE
