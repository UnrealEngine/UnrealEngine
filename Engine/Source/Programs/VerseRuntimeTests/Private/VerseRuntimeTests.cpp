// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseRuntimeTests.h"
#include "AutoRTFM/AutoRTFMTestingUE.h"
#include "AutoRTFM/AutoRTFMUE.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "IVerseNativeModule.h"
#include "SolBuildDiagnostic.h"
#include "TestUtils/CoroUtils.h"
#include "ULangUEUtils.h"
#include "UObject/GCObject.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMGlobalProgram.h"
#include "VerseVM/VVMIntrinsics.h"
#include "VerseVM/VVMProgram.h"
#include "VerseVM/VVMTask.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/HostServices/CmdLineUtils.h"
#include "uLang/Toolchain/CommandLine.h"

#include <stdio.h> // for vsprintf(), FILENAME_MAX

ULANG_THIRD_PARTY_INCLUDES_START
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/WildcardString.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "ULangUE.h"
#include "VerseVM/VVMContext.h"

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds
ULANG_THIRD_PARTY_INCLUDES_END

IMPLEMENT_PROGRAM_MODULE(VerseRuntimeTests, "VerseRuntimeTests");

namespace VerseRuntimeTestsCpp
{
FConfig Config;
size_t NumErrors{0};
size_t NumTests{0};

const FConfig& GetConfig()
{
	return Config;
}

void ResetGlobalProgramAndExitFrankenGCContext()
{
#if WITH_VERSE_VM
	// Verse collections outside FrankenGC must not reach UObjects, so the global program must not keep imported UE types.
	{
		Verse::FRunningContext Context = Verse::FRunningContextPromise{};
		Verse::GlobalProgram->Reset(Context);
		Verse::VIntrinsics::Initialize(Context);
		Verse::VTask::BindStructTrivial(Context);
	}
	// Sweep the dropped program while FrankenGC still destroys dead cells before the UObjects they reference.
	::CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	UE::GC::EnableFrankenGCMode(false);
#endif
	ExitVMContext();
}
} // namespace VerseRuntimeTestsCpp

/**
 * Application entry point
 *
 * @param   ArgC    Command-line argument count
 * @param   ArgV    Argument strings
 */
AUTORTFM_DISABLE int main(int argc, char* argv[])
{
	GIsEditor = true;

	AutoRTFM::Testing::PrintCallstackOnCrash(/* 30 min timeout */ 60 * 30);

	FGenericPlatformMisc::SetOverrideProjectDir(TEXT("../../Programs/VerseRuntimeTests/"));

	// Skip startup work this program never uses: the AssetRegistry file system scan, and the editor preview platforms, whose
	// config hierarchies are otherwise loaded on every run.
	const char* UECommandLine = "-NOCONSOLE -AssetGatherAll=0 -NoPreviewPlatforms -DisableFrankenGC -DisablePendingKill";

	using namespace UE::MainLoop;
	FContext LoopContext(FCommandLine::BuildFromArgV(nullptr, argc, argv, UECommandLine));
	FLoop Loop(LoopContext);
	AddProgramSteps(Loop, { Steps::PluginsPostConfigInit, Steps::EnginePreExit, Steps::EarlyModuleUnload });
	if (!Loop.Init())
	{
		fprintf(stderr, "Failed to initialize the engine.");
		return LoopContext.GetExitCode();
	}
	{
		checkf(FCommandLine::IsInitialized(), TEXT("The command line was not initialized!"));

		FGCObject::StaticInit();

		uLangUE::Initialize();
		verse::CoroUtils::Initialize();

		Verse::CVarForceCompileFramework->Set(false);

#if WITH_VERSE_VM
		// Run these tests with aggressive GC.
		Verse::CVarHeapMinimumTrigger->Set(0);
#endif
		ISolarisModule& SolarisModule = ISolarisModule::Get();

		// Release the game thread context because we test context creation.
		VerseRuntimeTestsCpp::ExitVMContext();

		// We don't want to trigger ensure's on abort because we are going to test that.
		AutoRTFM::ForTheRuntime::SetEnsureOnInternalAbort(false);

#if AUTORTFM_SANITIZER
		AutoRTFM::Sanitizer::SetRecordClosedWriteCallstacks(false);
#endif

		AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState AutoRTFMState =
			AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState::AutoRTFM_Enabled;

		bool bSkipRunningTests = false;
		bool bVerbose = false;
		bool bListTests = false;
		bool bDisplayHelp = false;
		bool bTrace = false;
		bool bSingleStep = false;
		bool bSkipModuleTopLevelTrace = false;
		bool bDumpBytecode = false;
		bool bLoop = false;
		TArray<FString> TestNameFilters;

		{
			FString CmdLine = FCommandLine::BuildFromArgV(nullptr, argc, argv, nullptr);
			FString NextToken;
			const TCHAR* CmdLinePtr = *CmdLine;
			while (FParse::Token(CmdLinePtr, NextToken, false))
			{
				if (NextToken == "--verbose" || NextToken == "-v")
				{
					bVerbose = true;
				}
				else if (NextToken == "--help" || NextToken == "-h")
				{
					bDisplayHelp = true;
					bSkipRunningTests = true;
				}
				else if (NextToken == "--trace")
				{
					bTrace = true;
				}
				else if (NextToken == "--single-step")
				{
					bSingleStep = true;
				}
				else if (NextToken == "--skip-module-top-level-trace")
				{
					bSkipModuleTopLevelTrace = true;
				}
				else if (NextToken == "--dump-bytecode")
				{
					bDumpBytecode = true;
				}
				else if (NextToken == "--list-tests")
				{
					bListTests = true;
					bSkipRunningTests = true;
				}
				else if (NextToken == "--loop")
				{
					bLoop = true;
				}
				else if (NextToken.StartsWith(TEXT("--autortfm-runtime=")))
				{
					FString Value = NextToken.Mid(FCString::Strlen(TEXT("--autortfm-runtime=")));
					if (Value == TEXT("disabled"))
					{
						AutoRTFMState = AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState::AutoRTFM_ForcedDisabled;
					}
					else if (Value == TEXT("everywhere"))
					{
						AutoRTFMState = AutoRTFM::ForTheRuntime::EAutoRTFMEnabledState::AutoRTFM_Enabled;
					}
					else
					{
						ULANG_LOGF(Error, "Unknown value for option '%s'\n", TCHAR_TO_UTF8(*NextToken));
						++VerseRuntimeTestsCpp::NumErrors;
						bSkipRunningTests = true;
					}
				}
#if WITH_VERSE_VM
				else if (NextToken == "--uobject-leniency")
				{
					Verse::CVarUObjectLeniency->Set(true);
				}
#endif
#if AUTORTFM_SANITIZER
				else if (NextToken == "--autortfm-sanitizer-record-closed-write-callstacks")
				{
					AutoRTFM::Sanitizer::SetRecordClosedWriteCallstacks(true);
				}
				else if (NextToken == "--autortfm-sanitizer-warn")
				{
					AutoRTFM::Sanitizer::SetMode(AutoRTFM::Sanitizer::EMode::Warn);
				}
#endif
				else if (**NextToken != TCHAR('-'))
				{
					TestNameFilters.Add(NextToken);
				}
			}
		}

		AutoRTFM::ForTheRuntime::SetAutoRTFMRuntime(AutoRTFMState);

		if (bVerbose)
		{
			uLang::SetGlobalVerbosity(uLang::ELogVerbosity::Verbose);
		}

		bool bPrintTestNamesDuringExecution = bVerbose;

		// Load modules we depend on
		IVerseNativeModule& VerseNativeModule = IVerseNativeModule::Get();

		if (bDisplayHelp)
		{
// MSVC doesn't allow preprocessor directives inside a macro argument list (C5101).
#if AUTORTFM_SANITIZER
#define AUTORTFM_SANITIZER_HELP_TEXT                                                                                                           \
	"--autortfm-sanitizer-record-closed-write-callstacks :\n"                                                                                  \
	"                                   Capture the callstacks for writes performed in the closed. Aids in debugging of sanitizer failures.\n" \
	"--autortfm-sanitizer-warn :        Warn instead of erroring and aborting on first sanitizer failure.\n"
#else
#define AUTORTFM_SANITIZER_HELP_TEXT
#endif
			ULANG_LOGF(Display, "Usage: VerseRuntimeTests [-h|--help] [-v|--verbose] [--trace] [--dump-bytecode] [--list-tests] [test(s) name] ...\n"
								"Flags:\n"
								"-h|--help :                        Shows this help message.\n"
								"-v|--verbose :                     Prints test names during execution.\n" AUTORTFM_SANITIZER_HELP_TEXT
								"--trace :                          Traces interpreter execution. Implies `--verbose`.\n"
								"  --single-step :                  Waits for input from stdin before executing each bytecode instruction when tracing.\n"
								"  --skip-module-top-level-trace :  Skip module top level when tracing."
								"--dump-bytecode :                  Shows the disassembly.\n"
								"--list-tests :                     Shows the names of the tests that can be used for filtering against.\n"
								"--autortfm-runtime=(disabled|everywhere) : Controls whether the AutoRTFM runtime is enabled.\n\n"
								"Positional arguments:\n"
								"[test(s) name] ... :   Optional. When specified, only the tests that correspond to these names will be run. Supports the `*` wildcard for filtering against multiple tests.\n");
#undef AUTORTFM_SANITIZER_HELP_TEXT
		}
		else
		{
			if (bTrace)
			{
				IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("verse.Trace"));
				ensureMsgf(CVar, TEXT("verse.Trace console variable not found. Did its name change?"));
				if (CVar && (CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
				{
					CVar->Set(1);
					bPrintTestNamesDuringExecution = true;
				}
			}
			if (bSingleStep)
			{
				IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("verse.Trace.SingleStep"));
				ensureMsgf(CVar, TEXT("verse.Trace.SingleStep console variable not found. Did its name change?"));
				if (CVar && (CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
				{
					CVar->Set(1);
				}
			}
			if (bSkipModuleTopLevelTrace)
			{
				IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("verse.Trace.SkipModuleTopLevel"));
				ensureMsgf(CVar, TEXT("verse.Trace.SkipModuleTopLevel console variable not found. Did its name change?"));
				if (CVar && (CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
				{
					CVar->Set(1);
				}
			}
			if (bDumpBytecode)
			{
				IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("verse.DumpBytecode"));
				ensureMsgf(CVar, TEXT("verse.DumpBytecode console variable not found. Did its name change?"));
				if (CVar && (CVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
				{
					CVar->Set(1);
					bPrintTestNamesDuringExecution = true;
				}
			}

			// Run tests!
			TArray<FAutomationTestInfo> AllTests;
			FAutomationTestFramework::Get().SetRequestedTestFilter(EAutomationTestFlags::EngineFilter);
			FAutomationTestFramework::Get().GetValidTestNames(AllTests);

			TArray<FAutomationTestInfo> Tests;
			Tests.Reserve(AllTests.Num());
			for (const FAutomationTestInfo& Test : AllTests)
			{
				if (Test.GetFullTestPath().StartsWith(TEXT("Solaris"))
					|| Test.GetFullTestPath().StartsWith(TEXT("VerseVM")))
				{
					Tests.Add(Test);
				}
			}

			TArray<FAutomationTestInfo> TestsToRun;
			const uint32 NumTestNameFilters = TestNameFilters.Num();
			if (NumTestNameFilters > 0)
			{
				TestsToRun.Reserve(NumTestNameFilters);
				for (const FAutomationTestInfo& Test : Tests)
				{
					const FString& TestName = Test.GetDisplayName();
					for (const FString& TestNameFilter : TestNameFilters)
					{
						const FWildcardString Wildcard(TestNameFilter);
						// Really rudimentary wildcard search.
						if (Wildcard.IsMatch(TestName))
						{
							TestsToRun.Add(Test);
						}
					}
				}
			}
			else
			{
				TestsToRun.Reserve(Tests.Num());
				TestsToRun.Append(Tests);
			}

			if (bListTests)
			{
				FString Output;
				for (const FAutomationTestInfo& Test : TestsToRun)
				{
					Output += Test.GetDisplayName();
					Output += '\n';
				}
				ULANG_LOGF(Display, "Tests:\n%s", TCHAR_TO_UTF8(*Output));
			}

			do
			{
				FAutoScopedDurationTimer Timer;

				VerseRuntimeTestsCpp::NumTests = 0;
				VerseRuntimeTestsCpp::NumErrors = 0;

				if (!bSkipRunningTests)
				{
					// Try to create a source project
					size_t* NumErrors = &VerseRuntimeTestsCpp::NumErrors;
					const TSharedRef<ISolarisIdeDiagnostics> IdeDiagnostics = MakeIdeDiagnostics(
						[NumErrors](const FSolDiagnostic& Diagnostic) {
							ULANG_LOGF(Error, "%S", *Diagnostic.ToString());
							++*NumErrors;
						});

					VerseRuntimeTestsCpp::Config.MaybeSourceProject = ISolarisModule::Get().CreateProjectSource(
						TEXT("VerseRuntimeTests"),
						ISolarisModule::EBuildMode::All,
						IdeDiagnostics);

					if (VerseRuntimeTestsCpp::Config.MaybeSourceProject.IsSet())
					{
						for (const FAutomationTestInfo& Test : TestsToRun)
						{
							if (bPrintTestNamesDuringExecution)
							{
								ULANG_LOGF(Display, "Running: %s", TCHAR_TO_UTF8(*Test.GetDisplayName()));
							}
							FAutomationTestFramework::Get().StartTestByName(Test.GetTestName(), 0);
							FAutomationTestFramework::Get().ExecuteLatentCommands();
							FAutomationTestExecutionInfo ExecutionInfo;
							if (!FAutomationTestFramework::Get().StopTest(ExecutionInfo))
							{
								size_t ErrorCount = 0u;
								for (const FAutomationExecutionEntry& Entry : ExecutionInfo.GetEntries())
								{
									if (Entry.Event.Type == EAutomationEventType::Error)
									{
										++ErrorCount;

										ULANG_LOGF(
											Error,
											"Error occurred:\n%s\nduring test:\n\"%s\" in: %s at line: %d\n",
											TCHAR_TO_UTF8(*Entry.ToString()),
											TCHAR_TO_UTF8(*Test.GetDisplayName()),
											TCHAR_TO_UTF8(*Test.GetSourceFile()),
											Test.GetSourceFileLine());
									}
								}
								VerseRuntimeTestsCpp::NumErrors += ErrorCount;
							}
							if (bVerbose)
							{
								ULANG_LOGF(Verbose, "Completed %s. Took: %.4fs.", TCHAR_TO_UTF8(*Test.GetDisplayName()), ExecutionInfo.Duration);
							}

							++VerseRuntimeTestsCpp::NumTests;
						}
					}
				}
				Timer.Stop();

				if (!bSkipRunningTests)
				{
					if (VerseRuntimeTestsCpp::NumTests == 0)
					{
						ULANG_LOGF(Error, "No tests were run. Time elapsed: %.2fs", Timer.GetTime());
					}
					else
					{
						if (!VerseRuntimeTestsCpp::NumErrors)
						{
							if (bVerbose)
							{
								ULANG_LOGF(Display, "*** Testing completed with no errors. ***");
							}
						}
						else
						{
							ULANG_LOGF(Error, "*** Testing completed with %zu errors. ****", VerseRuntimeTestsCpp::NumErrors);
						}

						if (bVerbose)
						{
							ULANG_LOGF(Display, "Processed %zu tests in %.2fs.", VerseRuntimeTestsCpp::NumTests, Timer.GetTime());
						}
					}
				}
			}
			while (bLoop);
		}

#if WITH_VERSE_VM
		// Restore the game thread context before shutting down the engine.
		{
			Verse::FIOContext Context = Verse::FIOContext::CreateForManualStackScanning();
			Context.AcquireAccessForManualStackScanning();
		}
#endif
	}

	// Shut the engine down gracefully.
	RequestEngineExit(TEXT("VerseRuntimeTests completed."));
	Loop.Exit();
	uLangUE::DeInitialize();

	if (SIZE_T NumEnsureFailures = FDebug::GetNumEnsureFailures())
	{
		fprintf(stderr, "VerseRuntimeTests raised %zu ensure failures.\n", NumEnsureFailures);
		VerseRuntimeTestsCpp::NumErrors += NumEnsureFailures;
	}

	return VerseRuntimeTestsCpp::NumErrors != 0;
}
