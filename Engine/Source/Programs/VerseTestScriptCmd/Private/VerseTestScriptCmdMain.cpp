// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptCore.h"

#include "AutoRTFM/AutoRTFMTestingUE.h"
#include "HAL/ThreadHeartBeat.h"
#include "HostProperties.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Tests/EnsureScope.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

IMPLEMENT_PROGRAM_MODULE(VerseTestScriptCmd, "VerseTestScriptCmd");

// IOS, and platforms that set VERSETESTSCRIPTCMD_PLATFORM_MAIN=1, supply main() and run this on their own thread.
#ifndef VERSETESTSCRIPTCMD_PLATFORM_MAIN
#define VERSETESTSCRIPTCMD_PLATFORM_MAIN 0
#endif
#if VERSETESTSCRIPTCMD_PLATFORM_MAIN && PLATFORM_COMPILER_HAS_TCHAR_WMAIN
#error "VERSETESTSCRIPTCMD_PLATFORM_MAIN renames main(), not wmain()"
#endif
#if PLATFORM_IOS || VERSETESTSCRIPTCMD_PLATFORM_MAIN
#define main VerseTestScriptCmdMain
#endif
AUTORTFM_DISABLE INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
#if PLATFORM_IOS || VERSETESTSCRIPTCMD_PLATFORM_MAIN
#undef main
#endif
{
    size_t NumErrors = 0;

    // Some platforms read the command line on thread creation, which PrintCallstackOnCrash does before PreInit.
    FCommandLine::Set(TEXT(""));

    // Causes FApp:IsUnattended()=true, which prevents the crash reporter from popping up a dialog.
    GIsAutomationTesting = true;

    AutoRTFM::Testing::PrintCallstackOnCrash(/* 30 min timeout */ 60 * 30);

    // The command line step sets the real one.
    FCommandLine::Reset();

#if WITH_EDITORONLY_DATA
    GIsEditor = true;
#else
    // Without editor-only data, new objects get fast-path unique names with very large numbers; tests such as
    // ToDiagnostic check the desktop names.
    GFastPathUniqueNameGeneration = false;
#endif

    // Skip startup work this program never uses: the AssetRegistry file system scan, and the editor preview platforms, whose
    // config hierarchies are otherwise loaded on every run.
#if WITH_EDITORONLY_DATA
    const TCHAR* UECommandLine = TEXT("-NOCONSOLE -AssetGatherAll=0 -NoPreviewPlatforms");
#else
    // Verse types created after init are referenced by objects in the disregard-for-GC pool, which cooked platforms enable.
    const TCHAR* UECommandLine = TEXT("-NOCONSOLE -AssetGatherAll=0 -NoPreviewPlatforms -ini:Engine:[/Script/Engine.GarbageCollectionSettings]:gc.MaxObjectsNotConsideredByGC=0");
#endif

    using namespace UE::MainLoop;
    FContext LoopContext(FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, UECommandLine));
    FLoop Loop(LoopContext);
    AddProgramSteps(Loop, { Steps::PluginsPostConfigInit, Steps::EnginePreExit, Steps::EarlyModuleUnload });
    if (!Loop.Init())
    {
        fprintf(stderr, "Failed to initialize the engine (PreInit failed).\n"); // uLang not initialized yet here
        ++NumErrors;
    }
    else
    {
#if PLATFORM_ANDROID && !USE_ANDROID_JNI
        // Without JNI the Android config rules never arrive, so the "requested too early" ensure is a false positive. Take it here,
        // on the program's first rules read, rather than in whichever test first starts the heartbeat; any other ensure still counts.
        {
            FEnsureScope ConfigRulesEnsureScope([](const FEnsureHandlerArgs& Args)
            {
                return Args.Expression && FCStringAnsi::Strcmp(Args.Expression, "bConfigRulesReady") == 0;
            });
            FThreadHeartBeat::Get();
        }
#endif
        UE::VerseTestScript::FOptions Options;
        Options.FrameworkModules = {VERSE_TEST_FRAMEWORK_MODULES};
        // Lazy: ExecutablePath() is fatal on platforms that don't implement it, such as Android.
        Options.GetDefaultTestsPath = []
        {
            return FPaths::Combine(FPaths::GetPath(FPlatformProcess::ExecutablePath()),
                                   TEXT("../../Source/Programs/VerseTestScriptCmd/Tests"));
        };
        Options.bSupportsLargeAllocations = FHostProperties::SupportsLargeAllocations();
        NumErrors = UE::VerseTestScript::Run(ArgC, ArgV, Options);
    }

    // Shut the engine down gracefully.
    RequestEngineExit(TEXT("VerseTestScriptCmd completed."));
    Loop.Exit();

    NumErrors += FDebug::GetNumEnsureFailures();

    const int ExitCode = NumErrors != 0;
    if (FParse::Param(FCommandLine::Get(), TEXT("PrintExitCode")))
    {
        // For launchers that don't report the program's exit code.
        fflush(stderr);
        printf("\nVerseTestScriptCmd exited with code %d\n", ExitCode);
        fflush(stdout);
    }
    return ExitCode;
}
