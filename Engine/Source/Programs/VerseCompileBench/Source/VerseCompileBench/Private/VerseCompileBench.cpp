// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM.h"
#include "BenchProject.h"
#include "GenProfile.h"
#include "HAL/PlatformProcess.h"
#include "ISolarisModule.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ProjectHistogram.h"
#include "UObject/GCObject.h"
#include "VerseCompileBenchRunner.h"
#include "VerseNativeCVars.h"
#include "VerseVM/VVMCVars.h"
#include "uLang/Toolchain/CommandLine.h"

#include <stdio.h>

#include "VerseCompileBench.gen.h"
#include "VerseCompileBench.gen.ipp"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(VerseCompileBench, "VerseCompileBench");

namespace
{
constexpr int32 DefaultSeed = 42;
constexpr int32 DefaultIterations = 5;
constexpr int32 DefaultWarmupIterations = 1;

void PrintLine(const FString& Line)
{
	puts(TCHAR_TO_UTF8(*Line));
}

AUTORTFM_DISABLE int32 RunBenchmark()
{
	int32 Seed = DefaultSeed;
	FString ProfileName = TEXT("graph-only");
	FParse::Value(FCommandLine::Get(), TEXT("-Seed="), Seed);
	FParse::Value(FCommandLine::Get(), TEXT("-Profile="), ProfileName);
	const FGenProfile Profile = GetGenProfile(ProfileName);
	PrintLine(FString::Printf(TEXT("Profile: %s"), Profile.Name));

	if (FParse::Param(FCommandLine::Get(), TEXT("Histogram")))
	{
		const FBenchProject Inspect(Seed, Profile);
		PrintLine(FString::Printf(TEXT("[%s] %s"), Profile.Name, *ComputeProjectHistogram(Inspect.BuildForInspection()).ToString()));
		return 0;
	}

	int32 Iterations = DefaultIterations;
	int32 Warmup = DefaultWarmupIterations;
	FString JsonDir = FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("VerseCompileBench"));
	FParse::Value(FCommandLine::Get(), TEXT("-Iterations="), Iterations);
	FParse::Value(FCommandLine::Get(), TEXT("-Warmup="), Warmup);
	FParse::Value(FCommandLine::Get(), TEXT("-JsonDir="), JsonDir);
	const bool bColdOnly = FParse::Param(FCommandLine::Get(), TEXT("ColdOnly"));
	Iterations = FMath::Max(Iterations, 1);
	Warmup = FMath::Max(Warmup, 0);

	const FBenchProject Synthetic(Seed, Profile);
	PrintLine(FString::Printf(TEXT("[%s] %s"), Profile.Name, *ComputeProjectHistogram(Synthetic.BuildForInspection()).ToString()));

	FVerseCompileBenchRunOptions Options;
	Options.Iterations = Iterations;
	Options.Warmup = Warmup;
	Options.bColdOnly = bColdOnly;
	Options.JsonDir = JsonDir;

	const int32 NumFailures = RunVerseCompileBenchmark(Synthetic, Options);
	if (NumFailures > 0)
	{
		PrintLine(FString::Printf(TEXT("\n%d correctness failures; timings are not trustworthy."), NumFailures));
	}
	return NumFailures > 0 ? 1 : 0;
}
} // namespace

AUTORTFM_DISABLE int main(int argc, char* argv[])
{
	// Causes FApp::IsUnattended() to be true, which keeps the crash reporter from popping up a dialog.
	GIsAutomationTesting = true;
	GIsEditor = true;

	// Raise the UObject pool cap before the UObject system allocates it.
	FCoreDelegates::TSConfigReadyForUse().AddLambda([]()
	{
		constexpr int32 MaxUObjects = 4 * 1000 * 1000;
		GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsInProgram"), MaxUObjects, GEngineIni);
		GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsInGame"), MaxUObjects, GEngineIni);
		GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsInEditor"), MaxUObjects, GEngineIni);
	});

	// Suppress the AssetRegistry file system scan on init.
	const char* EngineCommandLine = "-NOCONSOLE -AssetGatherAll=0";
	using namespace UE::MainLoop;
	FContext Context(FCommandLine::BuildFromArgV(nullptr, argc, argv, EngineCommandLine));
	FLoop Loop(Context);
	AddProgramSteps(Loop, { Steps::PluginsPostConfigInit, Steps::EnginePreExit });
	// Solaris shuts down with the Verse runtime up, so modules unload before the CoreUObject exit step.
	Loop.Add({ .Id = "ModulesBeforeVerse", .Phase = EPhase::Exit, .Function = ExitModules, .After = { Steps::PreExit }, .Before = { Steps::CoreUObject } });
	if (!Loop.Init())
	{
		fprintf(stderr, "Failed to initialize the engine.\n");
		return Context.GetExitCode();
	}

	Verse::CVarForceCompileFramework->Set(false);
	Verse::CVarPredictsEnabled->Set(true);

	FGCObject::StaticInit();

	// Loading the Solaris module initializes the uLang system params for UE integration.
	ISolarisModule::Get();
	uLang::CommandLine::Init(argc, argv);

	// Load the native Verse API modules the generated rich bodies compile against so their StartupModule
	// registers the custom attribute handlers (e.g. @editable) before generation runs.
	for (const TCHAR* NativeModule : {TEXT("VerseSimulationMetadata"), TEXT("VerseSpatialMath"), TEXT("VerseColors")})
	{
		FModuleManager::Get().LoadModule(NativeModule);
	}

	const auto Result = RunBenchmark();
	RequestEngineExit(TEXT("VerseCompileBench completed."));
	return Result;
}
