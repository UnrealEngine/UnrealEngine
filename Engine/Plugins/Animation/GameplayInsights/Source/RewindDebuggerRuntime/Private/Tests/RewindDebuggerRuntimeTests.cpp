// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RewindDebuggerRuntime/RewindDebuggerRuntime.h"

#include "Misc/AutomationTest.h"
#include "Trace/Trace.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_TRACE_BASED_DEBUGGERS && UE_TRACE_ENABLED

#include "Async/Async.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Features/IModularFeatures.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include <atomic>

namespace RewindDebugger::Tests
{
	TMap<FString, bool> SnapshotChannels()
	{
		TMap<FString, bool> Channels;
		UE::Trace::EnumerateChannels([](const ANSICHAR* ChannelName, bool bEnabled, void* User)
			{
				static_cast<TMap<FString, bool>*>(User)->Add(FString(ChannelName), bEnabled);
			}, &Channels);

		return Channels;
	}

	/** Lists the channels that existed in the baseline and now differ from it */
	TArray<FString> FindChangedChannels(const TMap<FString, bool>& BaselineChannels)
	{
		const TMap<FString, bool> CurrentChannels = SnapshotChannels();
		TArray<FString> ChangedChannels;
		for (const TPair<FString, bool>& Baseline : BaselineChannels)
		{
			const bool* const CurrentState = CurrentChannels.Find(Baseline.Key);
			if (!CurrentState || *CurrentState != Baseline.Value)
			{
				ChangedChannels.Add(Baseline.Key);
			}
		}

		return ChangedChannels;
	}

	bool IsTraceClosed()
	{
		return !UE::Trace::IsTracing() && FTraceAuxiliary::GetConnectionType() == FTraceAuxiliary::EConnectionType::None;
	}

	bool WaitUntil(TFunctionRef<bool()> Condition, const double TimeoutSeconds = 5.)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Condition())
		{
			if (FPlatformTime::Seconds() >= Deadline)
			{
				return Condition();
			}

			UE::Trace::Update();
			FPlatformProcess::SleepNoStats(0.005f);
		}

		return true;
	}

	/**
	 * Base of the tests that start a real recording. The recording starts every registered runtime extension, so code of any system
	 * can log while the test runs. Only the categories of the code under test fail the test; ensures still fail it through LogOutputDevice.
	 */
	class FRealRecordingTestBase : public FAutomationTestBase
	{
	public:
		FRealRecordingTestBase(const FString& InName, const bool bInComplexTask)
			: FAutomationTestBase(InName, bInComplexTask)
		{
		}

		virtual bool ShouldCaptureLogCategory(const FName& Category) const override
		{
			static const TSet<FName> CapturedCategories =
			{
				LogRewindDebuggerRuntime.GetCategoryName(),
				FName("LogTraceBasedDebuggers"),
				FName("LogOutputDevice"),
				FName("LogAutomationTest"),
				FName("LogAutomationController"),
			};

			return CapturedCategories.Contains(Category);
		}
	};
}

DEFINE_LOG_CATEGORY_STATIC(LogRewindDebuggerRuntimeTestsOtherSystem, Log, All);

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FRewindDebuggerRuntimeRecordingIgnoresOtherSystemErrorsTest, RewindDebugger::Tests::FRealRecordingTestBase,
	"System.RewindDebugger.Runtime.RecordingLogCapture.IgnoresOtherSystemErrors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerRuntimeRecordingIgnoresOtherSystemErrorsTest::RunTest(const FString& Parameters)
{
	UE_LOGF(LogRewindDebuggerRuntimeTestsOtherSystem, Error, "Error of another system during a recording test");
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FRewindDebuggerRuntimeRecordingCapturesOwnErrorsTest, RewindDebugger::Tests::FRealRecordingTestBase,
	"System.RewindDebugger.Runtime.RecordingLogCapture.CapturesOwnErrors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerRuntimeRecordingCapturesOwnErrorsTest::RunTest(const FString& Parameters)
{
	// The expected count fails the test unless the error is captured
	AddExpectedError(TEXT("LogRewindDebuggerRuntime: Error of the code under test"), EAutomationExpectedErrorFlags::Contains, 1, false);
	UE_LOGF(LogRewindDebuggerRuntime, Error, "Error of the code under test during a recording test");
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FRewindDebuggerRuntimeFileRecordingRestartTest, RewindDebugger::Tests::FRealRecordingTestBase,
	"System.RewindDebugger.Runtime.FileRecordingRestart", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerRuntimeFileRecordingRestartTest::RunTest(const FString& Parameters)
{
	using namespace RewindDebugger;
	using namespace RewindDebugger::Tests;

	FRewindDebuggerRuntime* const Runtime = FRewindDebuggerRuntime::Instance();
	if (!TestNotNull(TEXT("The Rewind Debugger runtime exists"), Runtime))
	{
		return false;
	}

	// The test takes over the trace and cannot restore a session another tool started
	if (Runtime->IsRecording() || !IsTraceClosed())
	{
		AddWarning(TEXT("Skipped: a recording or another trace session is active."));
		return true;
	}

	const TSharedRef<UE::FUnattendedScriptScope> UnattendedGuard = MakeShared<UE::FUnattendedScriptScope>();
	const TSharedRef<std::atomic<int32>> NumStarted = MakeShared<std::atomic<int32>>(0);
	const TSharedRef<std::atomic<int32>> NumStopped = MakeShared<std::atomic<int32>>(0);

	const FDelegateHandle StartedHandle = Runtime->RecordingStarted.AddLambda([NumStarted]()
		{
			++*NumStarted;
		});
	const FDelegateHandle StoppedHandle = Runtime->RecordingStopped.AddLambda([NumStopped]()
		{
			++*NumStopped;
		});

	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/RewindDebuggerRuntimeTests");
	IFileManager::Get().MakeDirectory(*Directory, true);
	TArray<FString> TraceFiles;
	ON_SCOPE_EXIT
	{
		if (Runtime->IsRecording())
		{
			Runtime->StopRecording();
		}

		Runtime->RecordingStarted.Remove(StartedHandle);
		Runtime->RecordingStopped.Remove(StoppedHandle);
		TestTrue(TEXT("The test leaves no trace session open"), WaitUntil(&IsTraceClosed));
		for (const FString& File : TraceFiles)
		{
			IFileManager::Get().Delete(*File, false, false, true);
			IFileManager::Get().Delete(*(File + TEXT(".utrace")), false, false, true);
		}

		// The start failure and unexpected stop dialogs open from the core ticker, so the guard is released by a ticker queued after them
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([UnattendedGuard](float)
			{
				return false;
			}));
	};

	const TMap<FString, bool> BaselineChannels = SnapshotChannels();
	constexpr int32 NumRecordings = 2;
	for (int32 Recording = 1; Recording <= NumRecordings; ++Recording)
	{
		const FString File = Directory / FGuid::NewGuid().ToString();
		TraceFiles.Add(File);
		const TArray<FString> Arguments{TEXT("-tracefile=") + File};
		Runtime->StartRecording(Arguments);
		if (!TestTrue(FString::Printf(TEXT("Recording %d starts"), Recording), Runtime->IsRecording()))
		{
			return false;
		}

		TestTrue(FString::Printf(TEXT("Recording %d connects"), Recording), WaitUntil([NumStarted, Recording]()
			{
				return NumStarted->load() >= Recording;
			}));

		const UE::Trace::FChannel* const ObjectChannel = UE::Trace::FindChannel(TEXT("Object"));
		TestTrue(FString::Printf(TEXT("Recording %d enables the Object channel"), Recording), ObjectChannel && ObjectChannel->IsEnabled());

		// Runs the world snapshot that the connection hook defers to the game thread
		FTSTicker::GetCoreTicker().Tick(0.f);

		Runtime->StopRecording();
		TestFalse(FString::Printf(TEXT("Recording %d stops"), Recording), Runtime->IsRecording());
		TestEqual(FString::Printf(TEXT("Recording %d runs RecordingStopped once"), Recording), NumStopped->load(), Recording);
		TestTrue(FString::Printf(TEXT("Recording %d closes the trace"), Recording), IsTraceClosed());
		const TArray<FString> ChangedChannels = FindChangedChannels(BaselineChannels);
		TestTrue(FString::Printf(TEXT("Recording %d restores the channels (changed: %s)"), Recording, *FString::Join(ChangedChannels, TEXT(", "))),
			ChangedChannels.IsEmpty());
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRewindDebuggerRuntimeExtensionIterationTest,
	"System.RewindDebugger.Runtime.ExtensionUnregisterWaitsForIteration", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRewindDebuggerRuntimeExtensionIterationTest::RunTest(const FString& Parameters)
{
	IRewindDebuggerRuntimeExtension Extension;
	IModularFeatures& Features = IModularFeatures::Get();
	Features.RegisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &Extension);

	FEventRef Iterating(EEventMode::ManualReset);
	FEventRef ReleaseIteration(EEventMode::ManualReset);
	TFuture<void> Iteration = Async(EAsyncExecution::Thread, [&Extension, &Iterating, &ReleaseIteration]()
	{
		RewindDebugger::IterateExtensions([&Extension, &Iterating, &ReleaseIteration](IRewindDebuggerRuntimeExtension* Current)
		{
			if (Current == &Extension)
			{
				Iterating->Trigger();
				ReleaseIteration->Wait();
			}
		});
	});

	const bool bEntered = TestTrue(TEXT("The worker entered the extension callback"), Iterating->Wait(5000));
	if (!bEntered)
	{
		ReleaseIteration->Trigger();
		Iteration.Get();
		Features.UnregisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &Extension);
		return false;
	}

	FEventRef UnregisterStarted(EEventMode::ManualReset);
	FEventRef Unregistered(EEventMode::ManualReset);
	TFuture<void> Unregister = Async(EAsyncExecution::Thread, [&Features, &Extension, &UnregisterStarted, &Unregistered]()
	{
		UnregisterStarted->Trigger();
		Features.UnregisterModularFeature(IRewindDebuggerRuntimeExtension::ModularFeatureName, &Extension);
		Unregistered->Trigger();
	});
	TestTrue(TEXT("A second worker began to unregister the extension"), UnregisterStarted->Wait(5000));
	TestFalse(TEXT("Unregister waits while the callback uses the extension"), Unregistered->Wait(50));
	ReleaseIteration->Trigger();
	Iteration.Get();
	Unregister.Get();
	TestTrue(TEXT("Unregister completes once the callback finishes"), Unregistered->Wait(0));

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_TRACE_BASED_DEBUGGERS && UE_TRACE_ENABLED
