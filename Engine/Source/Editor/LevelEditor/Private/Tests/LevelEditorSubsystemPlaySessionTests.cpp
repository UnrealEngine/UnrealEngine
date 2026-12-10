// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LevelEditorSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AsyncFunctionResult/AsyncFunctionResultContext.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Delegates/IDelegateInstance.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::LevelEditor::PlaySessionTests
{
	ULevelEditorSubsystem* GetSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
	}

	/** Calls SetPlaySessionPaused within a script context, as an external script would, and returns the script errors it raised. */
	FString CallSetPlaySessionPaused(ULevelEditorSubsystem& Subsystem, bool bPaused)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([&Subsystem, bPaused]() { Subsystem.SetPlaySessionPaused(bPaused); });
		return Capture.GetCapturedMessage();
	}

	/** Calls IsPlaySessionPaused within a script context and returns the script errors it raised. */
	FString CallIsPlaySessionPaused(ULevelEditorSubsystem& Subsystem, bool& bOutIsPaused)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([&Subsystem, &bOutIsPaused]() { bOutIsPaused = Subsystem.IsPlaySessionPaused(); });
		return Capture.GetCapturedMessage();
	}

	/** Calls IsPlaySessionPaused within a script context, and fails Test if it raised a script error. */
	bool IsPlaySessionPausedForTest(FAutomationTestBase& Test, ULevelEditorSubsystem& Subsystem)
	{
		bool bIsPaused = false;
		Test.TestEqual(TEXT("IsPlaySessionPaused doesn't raise"), CallIsPlaySessionPaused(Subsystem, bIsPaused), FString());
		return bIsPaused;
	}

	bool HasActiveViewport()
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
		return LevelEditorModule.GetFirstActiveViewport().IsValid();
	}

	/** Ends a running session and drops a request that has not started yet, so it cannot start during a later test. */
	void EndOrCancelSession()
	{
		if (GEditor->GetPlaySessionRequest().IsSet())
		{
			GEditor->CancelRequestPlaySession();
		}
		if (GEditor->IsPlayingSessionInEditor())
		{
			GEditor->RequestEndPlayMap();
		}
	}

	/** The worlds of the play session: the editor's PIE world contexts. Other game worlds, such as a game's front end world, aren't part of it. */
	TArray<UWorld*> GetSessionWorlds()
	{
		TArray<UWorld*> Worlds;
		for (const FWorldContext& Context : GEditor->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (Context.WorldType == EWorldType::PIE && World)
			{
				Worlds.Add(World);
			}
		}
		return Worlds;
	}

	int32 CountStartedPIEWorlds()
	{
		int32 NumWorlds = 0;
		for (const FWorldContext& Context : GEditor->GetWorldContexts())
		{
			const UWorld* World = Context.World();
			if (Context.WorldType == EWorldType::PIE && World && World->HasBegunPlay())
			{
				++NumWorlds;
			}
		}
		return NumWorlds;
	}

	/** Play settings for NumWorlds worlds in this process: one standalone world, or a listen server and its clients. */
	TStrongObjectPtr<ULevelEditorPlaySettings> MakePlaySettings(ULevelEditorSubsystem& Subsystem, int32 NumWorlds)
	{
		TStrongObjectPtr<ULevelEditorPlaySettings> Settings(Subsystem.GetPlaySettings());
		Settings->SetPlayNetMode(NumWorlds > 1 ? PIE_ListenServer : PIE_Standalone);
		Settings->SetRunUnderOneProcess(true);
		Settings->bLaunchSeparateServer = false;
		Settings->SetPlayNumberOfClients(NumWorlds);
		return Settings;
	}

	/** Counts the editor's play session events, and the ticks each game world runs unpaused, for its lifetime. */
	class FPlaySessionEventCounter
	{
	public:
		FPlaySessionEventCounter()
		{
			PauseHandle = UE::Editor::PIE::OnPause.AddLambda([this](const bool /*bIsSimulating*/) { ++NumPauses; });
			ResumeHandle = UE::Editor::PIE::OnResume.AddLambda([this](const bool /*bIsSimulating*/) { ++NumResumes; });
			SingleStepHandle = UE::Editor::PIE::OnSingleStep.AddLambda([this](const bool /*bIsSimulating*/) { ++NumSingleSteps; });
			TickHandle = FWorldDelegates::OnWorldTickStart.AddLambda([this](UWorld* World, ELevelTick /*TickType*/, float /*DeltaSeconds*/)
			{
				if (World && World->IsGameWorld() && !World->bDebugPauseExecution)
				{
					++UnpausedTicks.FindOrAdd(World);
				}
			});
		}

		~FPlaySessionEventCounter()
		{
			UE::Editor::PIE::OnPause.Remove(PauseHandle);
			UE::Editor::PIE::OnResume.Remove(ResumeHandle);
			UE::Editor::PIE::OnSingleStep.Remove(SingleStepHandle);
			FWorldDelegates::OnWorldTickStart.Remove(TickHandle);
		}

		FPlaySessionEventCounter(const FPlaySessionEventCounter&) = delete;
		FPlaySessionEventCounter& operator=(const FPlaySessionEventCounter&) = delete;

		int32 GetUnpausedTicks(const UWorld* World) const
		{
			const int32* NumTicks = UnpausedTicks.Find(World);
			return NumTicks ? *NumTicks : 0;
		}

		int32 NumPauses = 0;
		int32 NumResumes = 0;
		int32 NumSingleSteps = 0;

	private:
		TMap<FObjectKey, int32> UnpausedTicks;
		FDelegateHandle PauseHandle;
		FDelegateHandle ResumeHandle;
		FDelegateHandle SingleStepHandle;
		FDelegateHandle TickHandle;
	};

	/** What a test remembers between its steps. */
	struct FPlaySessionTestState
	{
		/** How long a step waits for the worlds to tick before checking that they did. */
		static constexpr double TickWaitSeconds = 10.0;

		FPlaySessionEventCounter Counter;
		TStrongObjectPtr<UAsyncFunctionResultVoid> StepResult;
		TMap<FObjectKey, int32> UnpausedTicksBefore;
		TMap<FObjectKey, double> TimeSecondsBefore;
		int32 NumSingleStepsBefore = 0;
		int32 NumUpdatesToWait = 0;
		double TickWaitEndSeconds = 0.0;

		/** Remembers each world's unpaused ticks and game time, and the single step events so far, for later steps to compare against. */
		void RecordWorlds()
		{
			UnpausedTicksBefore.Reset();
			TimeSecondsBefore.Reset();
			for (const UWorld* World : GetSessionWorlds())
			{
				UnpausedTicksBefore.Add(World, Counter.GetUnpausedTicks(World));
				TimeSecondsBefore.Add(World, World->GetTimeSeconds());
			}
			NumSingleStepsBefore = Counter.NumSingleSteps;
		}

		int32 GetUnpausedTicksSinceRecord(const UWorld* World) const
		{
			const int32* NumTicksBefore = UnpausedTicksBefore.Find(World);
			return Counter.GetUnpausedTicks(World) - (NumTicksBefore ? *NumTicksBefore : 0);
		}

		/** True once every world of the session ticked unpaused since RecordWorlds, or once TickWaitSeconds passed since StartTickWait. */
		bool IsTickWaitOver() const
		{
			if (FPlatformTime::Seconds() > TickWaitEndSeconds)
			{
				return true;
			}
			for (const UWorld* World : GetSessionWorlds())
			{
				if (GetUnpausedTicksSinceRecord(World) == 0)
				{
					return false;
				}
			}
			return true;
		}

		void StartTickWait()
		{
			TickWaitEndSeconds = FPlatformTime::Seconds() + TickWaitSeconds;
		}

		double GetTimeSecondsAtRecord(const UWorld* World) const
		{
			const double* TimeSeconds = TimeSecondsBefore.Find(World);
			return TimeSeconds ? *TimeSeconds : 0.0;
		}
	};

	/** A part of a test that runs while the session is up. Returns true when done, or false to run again on the next update. */
	using FPlaySessionTestStep = TFunction<bool()>;

	/**
	 * Starts a play session with Settings through EditorRequestBeginPlayWithSettings, runs Steps one after another once
	 * NumWorlds PIE worlds have begun play, then ends the session. The request is only picked up on a later tick, so this
	 * has to be latent.
	 */
	class FPlaySessionStepsCommand : public IAutomationLatentCommand
	{
	public:
		FPlaySessionStepsCommand(FAutomationTestBase& InTest, TStrongObjectPtr<ULevelEditorPlaySettings> InSettings, int32 InNumWorlds, TArray<FPlaySessionTestStep>&& InSteps)
			: Test(InTest)
			, Settings(MoveTemp(InSettings))
			, NumWorlds(InNumWorlds)
			, Steps(MoveTemp(InSteps))
		{
		}

		virtual ~FPlaySessionStepsCommand() override
		{
			if (GEditor)
			{
				EndOrCancelSession();
			}
		}

		virtual bool Update() override
		{
			switch (Phase)
			{
			case EPhase::Request:
			{
				ULevelEditorSubsystem* Subsystem = GetSubsystem();
				if (!Subsystem)
				{
					Test.AddError(TEXT("Level editor subsystem is not available."));
					return true;
				}

				FScopedScriptExceptionCapture Capture;
				FScopedScriptExceptionCapture::CallWithinScriptContext([Subsystem, this]() { Subsystem->EditorRequestBeginPlayWithSettings(Settings.Get()); });
				if (!Capture.GetCapturedMessage().IsEmpty())
				{
					Test.AddError(FString::Printf(TEXT("EditorRequestBeginPlayWithSettings raised: %s"), *Capture.GetCapturedMessage()));
					return true;
				}
				Phase = EPhase::WaitForStart;
				return false;
			}
			case EPhase::WaitForStart:
				if (CountStartedPIEWorlds() >= NumWorlds)
				{
					Phase = EPhase::RunSteps;
					StepStartSeconds = GetCurrentRunTime();
					return false;
				}
				if (GetCurrentRunTime() > TimeoutSeconds)
				{
					Test.AddError(FString::Printf(TEXT("Expected %d started PIE worlds but found %d after %.0f seconds."), NumWorlds, CountStartedPIEWorlds(), TimeoutSeconds));
					BeginEnding();
				}
				return false;
			case EPhase::RunSteps:
				if (StepIndex >= Steps.Num())
				{
					BeginEnding();
					return false;
				}
				if (Steps[StepIndex]())
				{
					++StepIndex;
					StepStartSeconds = GetCurrentRunTime();
				}
				else if (GetCurrentRunTime() - StepStartSeconds > TimeoutSeconds)
				{
					Test.AddError(FString::Printf(TEXT("Step %d of %d didn't finish within %.0f seconds."), StepIndex + 1, Steps.Num(), TimeoutSeconds));
					BeginEnding();
				}
				return false;
			case EPhase::WaitForEnd:
			default:
				if (!GEditor->IsPlayingSessionInEditor())
				{
					return true;
				}
				if (GetCurrentRunTime() - EndRequestedSeconds > TimeoutSeconds)
				{
					Test.AddError(FString::Printf(TEXT("The session did not end within %.0f seconds."), TimeoutSeconds));
					return true;
				}
				return false;
			}
		}

	private:
		enum class EPhase
		{
			Request,
			WaitForStart,
			RunSteps,
			WaitForEnd,
		};

		void BeginEnding()
		{
			EndOrCancelSession();
			EndRequestedSeconds = GetCurrentRunTime();
			Phase = EPhase::WaitForEnd;
		}

		static constexpr double TimeoutSeconds = 60.0;

		FAutomationTestBase& Test;
		TStrongObjectPtr<ULevelEditorPlaySettings> Settings;
		int32 NumWorlds = 1;
		TArray<FPlaySessionTestStep> Steps;
		int32 StepIndex = 0;
		double StepStartSeconds = 0.0;
		double EndRequestedSeconds = 0.0;
		EPhase Phase = EPhase::Request;
	};

	/**
	 * The engine's empty template map. The play session tests load it first, so they don't depend on the level open in the editor,
	 * whose game mode may not allow a standalone or listen server session. The map stays open after the tests.
	 */
	constexpr const TCHAR* TestMapPath = TEXT("/Engine/Maps/Templates/Template_Default");

	/**
	 * Checks the editor can run a play session test, loads the test map, and adds the expected messages the test can log.
	 * Returns false if the test can't run.
	 */
	bool PrepareForPlaySessionTest(FAutomationTestBase& Test)
	{
		if (!Test.TestNotNull(TEXT("Subsystem"), GetSubsystem()))
		{
			return false;
		}
		if (!Test.TestFalse(TEXT("No session is running before the test"), GEditor->IsPlaySessionInProgress()))
		{
			return false;
		}
		if (!HasActiveViewport())
		{
			Test.AddWarning(TEXT("Skipped: there is no active level viewport to play in."));
			return false;
		}

		FAutomationEditorCommonUtils::LoadMap(TestMapPath);
		const UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
		if (!Test.TestEqual(TEXT("The test map is open"), EditorWorld ? EditorWorld->GetPackage()->GetName() : FString(), FString(TestMapPath)))
		{
			return false;
		}

		Test.AddExpectedError(TEXT("LogNetworkServiceDiscovery: Windows: Registration failed"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedMessagePlain(TEXT("LogScript: A frame step is running. Wait for it to complete first."), EAutomationExpectedMessageFlags::Contains, -1);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelEditorSubsystemPlaySessionControlWithoutSessionTest,
	"Editor.LevelEditor.Subsystem.PlaySessionControlWithoutSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelEditorSubsystemPlaySessionControlWithoutSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelEditor::PlaySessionTests;

	ULevelEditorSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	if (GEditor->IsPlaySessionInProgress())
	{
		AddWarning(TEXT("Skipped: a play session is running."));
		return true;
	}

	AddExpectedMessagePlain(TEXT("LogScript: No play session is running."), EAutomationExpectedMessageFlags::Contains, -1);

	TestTrue(TEXT("Pausing without a session raises"),
		CallSetPlaySessionPaused(*Subsystem, true).Contains(TEXT("No play session is running.")));
	TestTrue(TEXT("Resuming without a session raises"),
		CallSetPlaySessionPaused(*Subsystem, false).Contains(TEXT("No play session is running.")));

	bool bIsPaused = true;
	TestTrue(TEXT("IsPlaySessionPaused without a session raises"),
		CallIsPlaySessionPaused(*Subsystem, bIsPaused).Contains(TEXT("No play session is running.")));
	TestFalse(TEXT("IsPlaySessionPaused without a session returns false"), bIsPaused);

	const UAsyncFunctionResultVoid* StepResult = Subsystem->StepPlaySessionFrames(1);
	if (TestNotNull(TEXT("StepResult"), StepResult))
	{
		TestTrue(TEXT("Stepping without a session completes at once"), StepResult->bIsComplete);
		TestEqual(TEXT("Stepping without a session fails"), StepResult->Error, FString(TEXT("No play session is running.")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelEditorSubsystemPlaySessionPauseResumeStepTest,
	"Editor.LevelEditor.Subsystem.PlaySessionPauseResumeStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLevelEditorSubsystemPlaySessionPauseResumeStepTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelEditor::PlaySessionTests;

	if (!PrepareForPlaySessionTest(*this))
	{
		return true;
	}

	TSharedRef<FPlaySessionTestState> State = MakeShared<FPlaySessionTestState>();
	TArray<FPlaySessionTestStep> Steps;

	Steps.Add([this]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		bool bIsPaused = true;
		TestEqual(TEXT("IsPlaySessionPaused doesn't raise while a session runs"), CallIsPlaySessionPaused(Subsystem, bIsPaused), FString());
		TestFalse(TEXT("A session that just started isn't paused"), bIsPaused);
		TestEqual(TEXT("Stepping a running session fails"),
			Subsystem.StepPlaySessionFrames(1)->Error, FString(TEXT("The play session isn't paused.")));
		return true;
	});

	Steps.Add([this, State]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		TestEqual(TEXT("Pausing doesn't raise"), CallSetPlaySessionPaused(Subsystem, true), FString());
		TestEqual(TEXT("Pausing sends the paused event once"), State->Counter.NumPauses, 1);
		for (const UWorld* World : GetSessionWorlds())
		{
			TestTrue(FString::Printf(TEXT("%s is paused"), *World->GetName()), World->bDebugPauseExecution != 0);
		}
		bool bIsPaused = false;
		TestEqual(TEXT("IsPlaySessionPaused doesn't raise while paused"), CallIsPlaySessionPaused(Subsystem, bIsPaused), FString());
		TestTrue(TEXT("IsPlaySessionPaused is true once paused"), bIsPaused);

		TestEqual(TEXT("Pausing a paused session doesn't raise"), CallSetPlaySessionPaused(Subsystem, true), FString());
		TestEqual(TEXT("Pausing a paused session sends no second event"), State->Counter.NumPauses, 1);
		return true;
	});

	Steps.Add([this, State]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		TestEqual(TEXT("Stepping 0 frames fails"),
			Subsystem.StepPlaySessionFrames(0)->Error, FString(TEXT("NumFrames must be at least 1, got 0.")));

		{
			TGuardValue<bool> StoppedAtBreakpoint(GIntraFrameDebuggingGameThread, true);
			Subsystem.SetPlaySessionPaused(false);
			TestEqual(TEXT("Stepping at a Blueprint breakpoint fails"),
				Subsystem.StepPlaySessionFrames(1)->Error, FString(TEXT("The editor is stopped at a Blueprint breakpoint.")));
		}
		TestEqual(TEXT("A native resume at a Blueprint breakpoint sends no event"), State->Counter.NumResumes, 0);
		for (const UWorld* World : GetSessionWorlds())
		{
			TestTrue(FString::Printf(TEXT("%s stays paused after a native resume at a Blueprint breakpoint"), *World->GetName()), World->bDebugPauseExecution != 0);
		}

		TArray<UWorld*> StoppedWorlds;
		for (UWorld* World : GetSessionWorlds())
		{
			if (World->ShouldTick())
			{
				World->SetShouldTick(false);
				StoppedWorlds.Add(World);
			}
		}
		TestEqual(TEXT("Stepping with no ticking world fails"),
			Subsystem.StepPlaySessionFrames(1)->Error, FString(TEXT("No world of the play session is ticking.")));
		for (UWorld* World : StoppedWorlds)
		{
			World->SetShouldTick(true);
		}

		TestTrue(TEXT("The session is still paused after the refused calls"), IsPlaySessionPausedForTest(*this, Subsystem));
		return true;
	});

	Steps.Add([this, State]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		State->RecordWorlds();
		State->StepResult.Reset(Subsystem.StepPlaySessionFrames(3));
		TestFalse(TEXT("A 3 frame step is pending once started"), State->StepResult->bIsComplete);

		TestFalse(TEXT("IsPlaySessionPaused is false while a step runs"), IsPlaySessionPausedForTest(*this, Subsystem));
		TestTrue(TEXT("Resuming while a step runs raises"),
			CallSetPlaySessionPaused(Subsystem, false).Contains(TEXT("A frame step is running. Wait for it to complete first.")));
		TestEqual(TEXT("Stepping while a step runs fails"),
			Subsystem.StepPlaySessionFrames(1)->Error, FString(TEXT("A frame step is already running.")));
		return true;
	});

	Steps.Add([this, State]()
	{
		if (!State->StepResult->bIsComplete)
		{
			return false;
		}

		TestEqual(TEXT("The 3 frame step succeeds"), State->StepResult->Error, FString());
		TestEqual(TEXT("The step sends the single step event once per frame"), State->Counter.NumSingleSteps, 3);
		for (const UWorld* World : GetSessionWorlds())
		{
			TestEqual(FString::Printf(TEXT("%s ticked unpaused once per frame"), *World->GetName()), State->GetUnpausedTicksSinceRecord(World), 3);
			TestTrue(FString::Printf(TEXT("%s game time advanced"), *World->GetName()), World->GetTimeSeconds() > State->GetTimeSecondsAtRecord(World));
			TestTrue(FString::Printf(TEXT("%s is paused after the step"), *World->GetName()), World->bDebugPauseExecution != 0);
			TestFalse(FString::Printf(TEXT("%s has no frame step left"), *World->GetName()), World->bDebugFrameStepExecution != 0);
		}
		TestTrue(TEXT("IsPlaySessionPaused is true after the step"), IsPlaySessionPausedForTest(*this, *GetSubsystem()));

		State->RecordWorlds();
		State->NumUpdatesToWait = 5;
		return true;
	});

	Steps.Add([this, State]()
	{
		if (--State->NumUpdatesToWait > 0)
		{
			return false;
		}

		for (const UWorld* World : GetSessionWorlds())
		{
			TestEqual(FString::Printf(TEXT("%s doesn't tick unpaused after the step"), *World->GetName()), State->GetUnpausedTicksSinceRecord(World), 0);
			TestEqual(FString::Printf(TEXT("%s game time stays put after the step"), *World->GetName()), World->GetTimeSeconds(), State->GetTimeSecondsAtRecord(World));
		}
		return true;
	});

	Steps.Add([State]()
	{
		State->RecordWorlds();
		State->StepResult.Reset(GetSubsystem()->StepPlaySessionFrames(1000));
		const UE::AsyncFunctionResult::FCancellationSource CancellationSource = MakeShared<UE::Tasks::FCancellationToken>();
		UE::AsyncFunctionResult::FAsyncFunctionResultContext CallContext;
		CallContext.CancellationToken = CancellationSource;
		State->StepResult->SetToolCallContext(MoveTemp(CallContext));
		CancellationSource->Cancel();
		return true;
	});

	Steps.Add([this, State]()
	{
		if (!State->StepResult->bIsComplete)
		{
			return false;
		}

		TestEqual(TEXT("A canceled step fails"), State->StepResult->Error, FString(TEXT("The step was canceled after 1 of 1000 frames.")));
		TestEqual(TEXT("A canceled step requests no frame after the one in progress"), State->Counter.NumSingleSteps - State->NumSingleStepsBefore, 1);
		for (const UWorld* World : GetSessionWorlds())
		{
			TestEqual(FString::Printf(TEXT("%s finishes the frame in progress of a canceled step"), *World->GetName()), State->GetUnpausedTicksSinceRecord(World), 1);
			TestTrue(FString::Printf(TEXT("%s is paused after a canceled step"), *World->GetName()), World->bDebugPauseExecution != 0);
			TestFalse(FString::Printf(TEXT("%s has no frame step left after a canceled step"), *World->GetName()), World->bDebugFrameStepExecution != 0);
		}
		TestTrue(TEXT("IsPlaySessionPaused is true after a canceled step"), IsPlaySessionPausedForTest(*this, *GetSubsystem()));
		return true;
	});

	Steps.Add([State]()
	{
		State->RecordWorlds();
		State->StepResult.Reset(GetSubsystem()->StepPlaySessionFrames(1000));
		State->StepResult->SetError(TEXT("Completed by the caller."));
		return true;
	});

	Steps.Add([this, State]()
	{
		if (!IsPlaySessionPausedForTest(*this, *GetSubsystem()))
		{
			return false;
		}

		TestEqual(TEXT("A step completed by its caller keeps the caller's error"), State->StepResult->Error, FString(TEXT("Completed by the caller.")));
		for (const UWorld* World : GetSessionWorlds())
		{
			TestEqual(FString::Printf(TEXT("%s finishes the frame in progress of a step completed by its caller"), *World->GetName()), State->GetUnpausedTicksSinceRecord(World), 1);
			TestTrue(FString::Printf(TEXT("%s is paused after a step completed by its caller"), *World->GetName()), World->bDebugPauseExecution != 0);
			TestFalse(FString::Printf(TEXT("%s has no frame step left after a step completed by its caller"), *World->GetName()), World->bDebugFrameStepExecution != 0);
		}
		return true;
	});

	Steps.Add([this, State]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		TestEqual(TEXT("Resuming doesn't raise"), CallSetPlaySessionPaused(Subsystem, false), FString());
		TestEqual(TEXT("Resuming sends the resumed event once"), State->Counter.NumResumes, 1);
		TestFalse(TEXT("IsPlaySessionPaused is false once resumed"), IsPlaySessionPausedForTest(*this, Subsystem));

		TestEqual(TEXT("Resuming a running session doesn't raise"), CallSetPlaySessionPaused(Subsystem, false), FString());
		TestEqual(TEXT("Resuming a running session sends no second event"), State->Counter.NumResumes, 1);

		State->RecordWorlds();
		State->StartTickWait();
		return true;
	});

	Steps.Add([this, State]()
	{
		if (!State->IsTickWaitOver())
		{
			return false;
		}

		for (const UWorld* World : GetSessionWorlds())
		{
			TestTrue(FString::Printf(TEXT("%s ticks unpaused once resumed"), *World->GetName()), State->GetUnpausedTicksSinceRecord(World) > 0);
		}
		return true;
	});

	ADD_LATENT_AUTOMATION_COMMAND(FPlaySessionStepsCommand(*this, MakePlaySettings(*GetSubsystem(), 1), 1, MoveTemp(Steps)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelEditorSubsystemPlaySessionStepAllWorldsTest,
	"Editor.LevelEditor.Subsystem.PlaySessionStepAllWorlds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLevelEditorSubsystemPlaySessionStepAllWorldsTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelEditor::PlaySessionTests;

	if (!PrepareForPlaySessionTest(*this))
	{
		return true;
	}

	constexpr int32 NumWorlds = 2;
	TSharedRef<FPlaySessionTestState> State = MakeShared<FPlaySessionTestState>();
	TArray<FPlaySessionTestStep> Steps;

	Steps.Add([this, State]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		TestTrue(TEXT("The session has a world per player"), GetSessionWorlds().Num() >= NumWorlds);
		TestEqual(TEXT("Pausing doesn't raise"), CallSetPlaySessionPaused(Subsystem, true), FString());
		for (const UWorld* World : GetSessionWorlds())
		{
			TestTrue(FString::Printf(TEXT("%s is paused"), *World->GetName()), World->bDebugPauseExecution != 0);
		}

		State->RecordWorlds();
		State->StepResult.Reset(Subsystem.StepPlaySessionFrames(2));
		return true;
	});

	Steps.Add([this, State]()
	{
		if (!State->StepResult->bIsComplete)
		{
			return false;
		}

		TestEqual(TEXT("The 2 frame step succeeds"), State->StepResult->Error, FString());
		for (const UWorld* World : GetSessionWorlds())
		{
			TestEqual(FString::Printf(TEXT("%s ticked unpaused once per frame"), *World->GetName()), State->GetUnpausedTicksSinceRecord(World), 2);
			TestTrue(FString::Printf(TEXT("%s is paused after the step"), *World->GetName()), World->bDebugPauseExecution != 0);
			TestFalse(FString::Printf(TEXT("%s has no frame step left"), *World->GetName()), World->bDebugFrameStepExecution != 0);
		}
		TestTrue(TEXT("IsPlaySessionPaused is true after the step"), IsPlaySessionPausedForTest(*this, *GetSubsystem()));
		return true;
	});

	Steps.Add([this, State]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		const UWorld* PlayWorld = GEditor->PlayWorld.Get();
		if (!TestNotNull(TEXT("The session has a play world"), PlayWorld))
		{
			return true;
		}

		State->StepResult.Reset(Subsystem.StepPlaySessionFrames(1000));
		GEditor->PlayWorld->bDebugFrameStepExecution = true;
		GEditor->SetPIEWorldsPaused(false);
		GEditor->PlaySessionSingleStepped();

		TestTrue(TEXT("A step stepped by the toolbar completes at once"), State->StepResult->bIsComplete);
		TestTrue(TEXT("A step stepped by the toolbar fails"),
			State->StepResult->Error.StartsWith(TEXT("The play session was stepped from elsewhere during the step, after 0 of 1000 frames.")));
		TestTrue(TEXT("The play world keeps the toolbar's frame step"), PlayWorld->bDebugFrameStepExecution != 0);
		for (const UWorld* World : GetSessionWorlds())
		{
			if (World != PlayWorld)
			{
				TestFalse(FString::Printf(TEXT("%s has no frame step left after the toolbar stepped the step"), *World->GetName()), World->bDebugFrameStepExecution != 0);
			}
		}

		TestEqual(TEXT("Pausing after the toolbar stepped the step doesn't raise"), CallSetPlaySessionPaused(Subsystem, true), FString());
		return true;
	});

	Steps.Add([this, State]()
	{
		const TArray<UWorld*> Worlds = GetSessionWorlds();
		if (!TestTrue(TEXT("The session still has its worlds"), Worlds.Num() > 0))
		{
			return true;
		}

		State->StepResult.Reset(GetSubsystem()->StepPlaySessionFrames(1000));
		TestFalse(TEXT("A step on the paused session is pending once started"), State->StepResult->bIsComplete);
		Worlds.Last()->bDebugFrameStepExecution = false;
		return true;
	});

	Steps.Add([this, State]()
	{
		if (!State->StepResult->bIsComplete)
		{
			return false;
		}

		TestTrue(TEXT("A step whose world runs outside it fails"),
			State->StepResult->Error.StartsWith(TEXT("A world of the play session started running outside the step")));
		TestEqual(TEXT("Pausing after a world ran outside the step doesn't raise"), CallSetPlaySessionPaused(*GetSubsystem(), true), FString());
		return true;
	});

	Steps.Add([this, State]()
	{
		State->StepResult.Reset(GetSubsystem()->StepPlaySessionFrames(1000));
		GEditor->SetPIEWorldsPaused(false);
		GEditor->PlaySessionResumed();

		TestTrue(TEXT("A step resumed by the toolbar completes at once"), State->StepResult->bIsComplete);
		TestTrue(TEXT("A step resumed by the toolbar fails"),
			State->StepResult->Error.StartsWith(TEXT("The play session was resumed during the step, after 0 of 1000 frames.")));
		for (const UWorld* World : GetSessionWorlds())
		{
			TestFalse(FString::Printf(TEXT("%s runs after the toolbar resumed the step"), *World->GetName()), World->bDebugPauseExecution != 0);
			TestFalse(FString::Printf(TEXT("%s has no frame step left after the toolbar resumed the step"), *World->GetName()), World->bDebugFrameStepExecution != 0);
		}
		TestFalse(TEXT("IsPlaySessionPaused is false after the toolbar resumed the step"), IsPlaySessionPausedForTest(*this, *GetSubsystem()));
		return true;
	});

	Steps.Add([this, State]()
	{
		ULevelEditorSubsystem& Subsystem = *GetSubsystem();
		TestEqual(TEXT("Pausing again doesn't raise"), CallSetPlaySessionPaused(Subsystem, true), FString());
		State->StepResult.Reset(Subsystem.StepPlaySessionFrames(1000));
		GEditor->SetPIEWorldsPaused(true);
		GEditor->PlaySessionPaused();

		TestTrue(TEXT("A step paused by the toolbar completes at once"), State->StepResult->bIsComplete);
		TestTrue(TEXT("A step paused by the toolbar fails"),
			State->StepResult->Error.StartsWith(TEXT("The play session was paused during the step")));
		for (const UWorld* World : GetSessionWorlds())
		{
			TestTrue(FString::Printf(TEXT("%s is paused after the toolbar paused the step"), *World->GetName()), World->bDebugPauseExecution != 0);
			TestFalse(FString::Printf(TEXT("%s has no frame step left after the toolbar paused the step"), *World->GetName()), World->bDebugFrameStepExecution != 0);
		}
		TestTrue(TEXT("IsPlaySessionPaused is true after the toolbar paused the step"), IsPlaySessionPausedForTest(*this, Subsystem));
		return true;
	});

	Steps.Add([State]()
	{
		State->StepResult.Reset(GetSubsystem()->StepPlaySessionFrames(1000));
		GEditor->RequestEndPlayMap();
		return true;
	});

	Steps.Add([this, State]()
	{
		if (!State->StepResult->bIsComplete)
		{
			return false;
		}

		TestTrue(TEXT("A step whose session ends fails"),
			State->StepResult->Error.StartsWith(TEXT("The play session was ended during the step")));
		return true;
	});

	ADD_LATENT_AUTOMATION_COMMAND(FPlaySessionStepsCommand(*this, MakePlaySettings(*GetSubsystem(), NumWorlds), NumWorlds, MoveTemp(Steps)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
