// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"

#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/World.h"
#include "GameplayDebuggerConfig.h"
#include "GameplayDebuggerModule.h"
#include "GameplayDebuggerScriptingTestProxy.h"
#include "GameplayDebuggerToolset.h"
#include "LevelEditor.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Scripting/GameplayDebuggerEditorSubsystem.h"
#include "Scripting/GameplayDebuggerSubsystem.h"
#include "SLevelViewport.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "ShowFlags/DebugShowFlags.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU && WITH_AUTOMATION_TESTS

namespace UE::GameplayDebugger::EditorModeTest
{
	/** FGameplayDebuggerEdMode::EM_GameplayDebugger, which its module does not export. */
	const FName EditorModeId = TEXT("EM_GameplayDebugger");

	/** How long a viewport draw or tick, or a Simulate session start, may take to arrive. */
	const FTimespan EngineReactionTimeout = FTimespan::FromSeconds(30.);

	/** Runs Func in a script frame, so UKismetSystemLibrary::RaiseScriptError broadcasts, and returns what it raised. */
	FString CaptureRaise(TFunction<void()>&& Func)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Func));
		return Capture.GetCapturedMessage();
	}

	/** Calls UGameplayDebuggerEditorSubsystem's functions through UObject::ProcessEvent, the path Python takes. */
	class FScriptedEditorSubsystem
	{
	public:
		FScriptedEditorSubsystem()
			: Subsystem(GEditor ? GEditor->GetEditorSubsystem<UGameplayDebuggerEditorSubsystem>() : nullptr)
		{
		}

		bool IsValid() const
		{
			return Subsystem.IsValid();
		}

		bool IsAIDebugShowFlagEnabled() const
		{
			return UE::GameplayDebugger::Test::CallReflected<bool>(*Subsystem.Get()
				, GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerEditorSubsystem, IsAIDebugShowFlagEnabled));
		}

		void SetAIDebugShowFlagEnabled(const bool bEnabled) const
		{
			UE::GameplayDebugger::Test::CallReflected<void>(*Subsystem.Get()
				, GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerEditorSubsystem, SetAIDebugShowFlagEnabled), bEnabled);
		}

		bool IsEditorModeActive() const
		{
			return UE::GameplayDebugger::Test::CallReflected<bool>(*Subsystem.Get()
				, GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerEditorSubsystem, IsEditorModeActive));
		}

	private:
		TWeakObjectPtr<UGameplayDebuggerEditorSubsystem> Subsystem;
	};

	/** Each level viewport's AI Debug show flag as a test found it, put back when it ends. */
	class FSavedShowFlags
	{
	public:
		void Save()
		{
			Saved.Reset();
			for (const TSharedPtr<SLevelViewport>& Viewport : UGameplayDebuggerEditorSubsystem::GetLevelViewports())
			{
				if (Viewport.IsValid())
				{
					Saved.Emplace(Viewport, Viewport->GetAssetViewportClient().EngineShowFlags.As<FDebugShowFlags>().DebugAI != 0);
				}
			}
		}

		void Restore()
		{
			for (const TPair<TWeakPtr<SLevelViewport>, bool>& Entry : Saved)
			{
				if (const TSharedPtr<SLevelViewport> Viewport = Entry.Key.Pin())
				{
					FEditorViewportClient& ViewportClient = Viewport->GetAssetViewportClient();
					ViewportClient.EngineShowFlags.AsMutable<FDebugShowFlags>().SetDebugAI(Entry.Value);
					ViewportClient.Invalidate();
				}
			}
			Saved.Reset();
		}

	private:
		TArray<TPair<TWeakPtr<SLevelViewport>, bool>> Saved;
	};

	bool EveryLevelViewportHasDebugAI(const bool bExpected)
	{
		for (const TSharedPtr<SLevelViewport>& Viewport : UGameplayDebuggerEditorSubsystem::GetLevelViewports())
		{
			if (Viewport.IsValid() && (Viewport->GetAssetViewportClient().EngineShowFlags.As<FDebugShowFlags>().DebugAI != 0) != bExpected)
			{
				return false;
			}
		}
		return true;
	}

	template<typename ResultType>
	bool IsErrorContaining(const TStrongObjectPtr<ResultType>& Result, const TCHAR* Text)
	{
		return Result.IsValid() && Result->bIsComplete && Result->Error.Contains(Text);
	}

	/** Calls a UGameplayDebuggerToolset static on its class default object, reaching the forwarders the editor module does not export. */
	template<typename ReturnType, typename... ArgTypes>
	ReturnType CallToolset(const FName FunctionName, const ArgTypes&... Args)
	{
		return UE::GameplayDebugger::Test::CallReflected<ReturnType>(*GetMutableDefault<UGameplayDebuggerToolset>(), FunctionName, Args...);
	}
} // namespace UE::GameplayDebugger::EditorModeTest

TEST_CLASS(FGameplayDebuggerEditorModeCQTest, "System.AI.GameplayDebugger.Scripting.EditorMode")
{
	UE::GameplayDebugger::EditorModeTest::FScriptedEditorSubsystem EditorSubsystem;
	UE::GameplayDebugger::EditorModeTest::FSavedShowFlags SavedShowFlags;
	TOptional<bool> SavedEnableInEditor;
	uint64 FrameAtModeLeave = 0;

	/** The level editor's viewports exist; false with an info line when this host has none. */
	bool HasLevelViewports()
	{
		if (UGameplayDebuggerEditorSubsystem::GetLevelViewports().IsEmpty())
		{
			TestRunner->AddInfo(TEXT("This host has no level editor viewport; skipped."));
			return false;
		}
		return true;
	}

	/** The mode's Enter builds its toolkit on the mode manager's toolkit host; false with an info line when there is none. */
	bool HasToolkitHost()
	{
		if (!GLevelEditorModeTools().HasToolkitHost())
		{
			TestRunner->AddInfo(TEXT("The level editor mode manager has no toolkit host in this host; skipped."));
			return false;
		}
		return true;
	}

	TOptional<bool> SavedScreenMessagesEnabled;
	/** Set when a test turned on-screen messages on that were off; AFTER_EACH turns them off again. */
	bool bForcedScreenMessagesOn = false;
	/** The settings of the play session this test requested; AFTER_EACH ends only a session it requested. */
	TStrongObjectPtr<ULevelEditorPlaySettings> PlaySettings;

	/**
	 * Leaves the editor mode, when this host has a mode manager, and runs its Exit now.
	 * DeactivateMode only queues the exit for the next mode-tools tick,
	 * and Exit puts back the on-screen messages state the mode saved, while messages are still off.
	 */
	static void LeaveEditorMode()
	{
		if (IsRunningCommandlet() || !GLevelEditorModeTools().HasToolkitHost())
		{
			return;
		}
		GLevelEditorModeTools().DeactivateMode(UE::GameplayDebugger::EditorModeTest::EditorModeId);
		const TArray<TSharedPtr<SLevelViewport>> Viewports = UGameplayDebuggerEditorSubsystem::GetLevelViewports();
		if (!Viewports.IsEmpty() && Viewports[0].IsValid())
		{
			GLevelEditorModeTools().Tick(&Viewports[0]->GetAssetViewportClient(), 0.f);
		}
	}

	BEFORE_EACH()
	{
		ASSERT_THAT(IsTrue(EditorSubsystem.IsValid()));
		// every test starts with the flag clear and the mode off; restoring the flags afterwards lets a drawing HUD bring the mode back
		SavedShowFlags.Save();
		if (!UGameplayDebuggerEditorSubsystem::GetLevelViewports().IsEmpty())
		{
			EditorSubsystem.SetAIDebugShowFlagEnabled(false);
		}
		LeaveEditorMode();
		// after the mode's Exit, which puts back the value it saved on Enter while messages are still off
		SavedScreenMessagesEnabled = GAreScreenMessagesEnabled;
	}

	AFTER_EACH()
	{
		LeaveEditorMode();
		if (SavedEnableInEditor.IsSet())
		{
			UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (UGameplayDebuggerSubsystem* EditorWorldSubsystem = EditorWorld ? EditorWorld->GetSubsystem<UGameplayDebuggerSubsystem>() : nullptr)
			{
				const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem(EditorWorldSubsystem);
				if (Subsystem.IsAvailable() && Subsystem.IsGameplayDebuggerActive())
				{
					Subsystem.SetGameplayDebuggerActive(false);
				}
			}
			GetMutableDefault<UGameplayDebuggerUserSettings>()->bEnableGameplayDebuggerInEditor = SavedEnableInEditor.GetValue();
			// the player manager reads the setting once per map, so a fresh map takes this test's editor debugger away again
			if (!SavedEnableInEditor.GetValue())
			{
				FAutomationEditorCommonUtils::CreateNewMap();
			}
			SavedEnableInEditor.Reset();
		}
		SavedShowFlags.Restore();
		if (SavedScreenMessagesEnabled.IsSet())
		{
			if (GAreScreenMessagesEnabled != SavedScreenMessagesEnabled.GetValue())
			{
				TestRunner->AddError(TEXT("The test left on-screen messages in a different state than it found them; restored."));
				GAreScreenMessagesEnabled = SavedScreenMessagesEnabled.GetValue();
			}
			SavedScreenMessagesEnabled.Reset();
		}
		if (bForcedScreenMessagesOn)
		{
			GAreScreenMessagesEnabled = false;
			bForcedScreenMessagesOn = false;
		}
		if (PlaySettings.IsValid() && GEditor)
		{
			if (GEditor->IsPlaySessionRequestQueued())
			{
				GEditor->CancelRequestPlaySession();
			}
			if (GEditor->PlayWorld)
			{
				GEditor->RequestEndPlayMap();
			}
		}
		PlaySettings.Reset();
	}

	TEST_METHOD(ShowFlag_SetAndClear_WritesEveryLevelViewport)
	{
		using namespace UE::GameplayDebugger::EditorModeTest;
		if (!HasLevelViewports())
		{
			return;
		}
		EditorSubsystem.SetAIDebugShowFlagEnabled(true);
		ASSERT_THAT(IsTrue(EveryLevelViewportHasDebugAI(true)));
		ASSERT_THAT(IsTrue(EditorSubsystem.IsAIDebugShowFlagEnabled()));
		EditorSubsystem.SetAIDebugShowFlagEnabled(false);
		ASSERT_THAT(IsTrue(EveryLevelViewportHasDebugAI(false)));
		ASSERT_THAT(IsFalse(EditorSubsystem.IsAIDebugShowFlagEnabled()));
	}

	TEST_METHOD(ShowFlag_OneViewportSetByHand_ReadsTrue)
	{
		using namespace UE::GameplayDebugger::EditorModeTest;
		if (!HasLevelViewports())
		{
			return;
		}
		EditorSubsystem.SetAIDebugShowFlagEnabled(false);
		UGameplayDebuggerEditorSubsystem::GetLevelViewports()[0]->GetAssetViewportClient().EngineShowFlags.AsMutable<FDebugShowFlags>().SetDebugAI(true);
		ASSERT_THAT(IsTrue(EditorSubsystem.IsAIDebugShowFlagEnabled()));
	}

	TEST_METHOD(ShowFlag_SetWithoutLevelViewport_Raises)
	{
		using namespace UE::GameplayDebugger::EditorModeTest;
		if (!UGameplayDebuggerEditorSubsystem::GetLevelViewports().IsEmpty())
		{
			TestRunner->AddInfo(TEXT("This host has a level viewport, so the raise cannot happen; skipped."));
			return;
		}
		const FString Raised = CaptureRaise([this]() { EditorSubsystem.SetAIDebugShowFlagEnabled(true); });
		ASSERT_THAT(IsTrue(Raised.Contains(TEXT("no level viewport"))));
	}

	TEST_METHOD(EditorMode_ReadMirrorsTheModeManager)
	{
		using namespace UE::GameplayDebugger::EditorModeTest;
		if (!HasLevelViewports() || !HasToolkitHost())
		{
			return;
		}
		ASSERT_THAT(IsFalse(EditorSubsystem.IsEditorModeActive()));

		// what the HUD draw does in Simulate and in the editor world
		EditorSubsystem.SetAIDebugShowFlagEnabled(true);
		FGameplayDebuggerModule::OnDebuggerEdModeActivation.Broadcast();
		ASSERT_THAT(IsTrue(GLevelEditorModeTools().IsModeActive(EditorModeId)));
		ASSERT_THAT(IsTrue(EditorSubsystem.IsEditorModeActive()));

		EditorSubsystem.SetAIDebugShowFlagEnabled(false);
		if (!FApp::CanEverRender())
		{
			TestRunner->AddInfo(TEXT("This host does not tick viewports; the mode is left through DeactivateMode instead of the viewport tick."));
			GLevelEditorModeTools().DeactivateMode(EditorModeId);
		}
		TestCommandBuilder.Until(TEXT("the editor mode leaves once the flag is clear"), [this]()
		{
			return !EditorSubsystem.IsEditorModeActive();
		}, EngineReactionTimeout)
		.Then([this]()
		{
			ASSERT_THAT(IsFalse(GLevelEditorModeTools().IsModeActive(UE::GameplayDebugger::EditorModeTest::EditorModeId)));
		});
	}

	TEST_METHOD(EditorWorld_HudPath_FlagDrivesTheEditorMode)
	{
		RunEditorWorldHudPath(/*bDeactivateBeforeModeExit=*/false);
	}

	TEST_METHOD(EditorWorld_HudPath_DeactivateBeforeModeExit_RestoresMessages)
	{
		RunEditorWorldHudPath(/*bDeactivateBeforeModeExit=*/true);
	}

	/**
	 * Activates the editor world's debugger and sets the flag until the HUD brings the mode up, then turns both off.
	 * @param bDeactivateBeforeModeExit deactivates the debugger before clearing the flag, so the mode's Exit runs after the debugger's restore
	 */
	void RunEditorWorldHudPath(const bool bDeactivateBeforeModeExit)
	{
		using namespace UE::GameplayDebugger::EditorModeTest;
		if (!HasLevelViewports() || !HasToolkitHost())
		{
			return;
		}
		if (!FApp::CanEverRender())
		{
			TestRunner->AddInfo(TEXT("This host does not draw viewports, so the HUD never activates the editor mode; skipped."));
			return;
		}

		// with messages off from the start every save and restore writes false, so a lost restore could not show
		if (!GAreScreenMessagesEnabled)
		{
			GAreScreenMessagesEnabled = true;
			SavedScreenMessagesEnabled = true;
			bForcedScreenMessagesOn = true;
		}

		// the editor world's player manager reads the setting once, as the map loads
		UGameplayDebuggerUserSettings* Settings = GetMutableDefault<UGameplayDebuggerUserSettings>();
		SavedEnableInEditor = Settings->bEnableGameplayDebuggerInEditor != 0;
		Settings->bEnableGameplayDebuggerInEditor = true;
		UWorld* EditorWorld = FAutomationEditorCommonUtils::CreateNewMap();
		ASSERT_THAT(IsNotNull(EditorWorld));
		const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem(EditorWorld->GetSubsystem<UGameplayDebuggerSubsystem>());
		ASSERT_THAT(IsTrue(Subsystem.IsValid()));

		TestCommandBuilder.Until(TEXT("the editor world's debugger exists"), [Subsystem]()
		{
			return Subsystem.IsAvailable();
		}, EngineReactionTimeout)
		.Then([this, Subsystem]()
		{
			ASSERT_THAT(IsTrue(Subsystem.GetState().bIsEditorWorld));
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(true))));
			EditorSubsystem.SetAIDebugShowFlagEnabled(true);
		})
		.Until(TEXT("the HUD draw activates the editor mode"), [this]()
		{
			return EditorSubsystem.IsEditorModeActive();
		}, EngineReactionTimeout)
		.Then([this, Subsystem, bDeactivateBeforeModeExit]()
		{
			if (bDeactivateBeforeModeExit)
			{
				ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(false))));
			}
			EditorSubsystem.SetAIDebugShowFlagEnabled(false);
		})
		.Until(TEXT("the viewport tick leaves the editor mode"), [this]()
		{
			return !EditorSubsystem.IsEditorModeActive();
		}, EngineReactionTimeout)
		.Then([this]()
		{
			FrameAtModeLeave = GFrameCounter;
		})
		// the mode's Exit, which puts back on-screen messages while they are still off,
		// runs at the mode-tools tick after IsEditorModeActive reads false
		.Until(TEXT("one more frame for the mode's Exit"), [this]()
		{
			return GFrameCounter > FrameAtModeLeave + 1;
		}, EngineReactionTimeout)
		.Then([this, Subsystem, bDeactivateBeforeModeExit]()
		{
			if (!bDeactivateBeforeModeExit)
			{
				ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(false))));
			}
			ASSERT_THAT(IsTrue(GAreScreenMessagesEnabled == SavedScreenMessagesEnabled.Get(true)));
		});
	}

	TEST_METHOD(Simulate_IsActiveFromTheStart)
	{
		using namespace UE::GameplayDebugger::EditorModeTest;
		FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor"));
		const TSharedPtr<IAssetViewport> ActiveViewport = LevelEditorModule ? LevelEditorModule->GetFirstActiveViewport() : nullptr;
		if (!ActiveViewport.IsValid())
		{
			TestRunner->AddInfo(TEXT("This host has no active level viewport to simulate in; skipped."));
			return;
		}
		ASSERT_THAT(IsTrue(GEditor->PlayWorld == nullptr));

		// the user's settings can ask for separate processes, which saves content first and can prompt
		PlaySettings.Reset(NewObject<ULevelEditorPlaySettings>());
		PlaySettings->SetRunUnderOneProcess(true);
		PlaySettings->SetPlayNumberOfClients(1);
		PlaySettings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
		PlaySettings->bLaunchSeparateServer = false;

		FRequestPlaySessionParams Params;
		Params.WorldType = EPlaySessionWorldType::SimulateInEditor;
		Params.EditorPlaySettings = PlaySettings.Get();
		Params.DestinationSlateViewport = ActiveViewport;
		GEditor->RequestPlaySession(Params);

		// the request is queued, and the debugger appears with the player manager's next update after the session starts
		TestCommandBuilder.Until(TEXT("a Simulate world with a Gameplay Debugger"), []()
		{
			UGameplayDebuggerSubsystem* PlaySubsystem = GEditor->PlayWorld ? GEditor->PlayWorld->GetSubsystem<UGameplayDebuggerSubsystem>() : nullptr;
			return PlaySubsystem && UE::GameplayDebugger::Test::FScriptedSubsystem(PlaySubsystem).IsAvailable();
		}, EngineReactionTimeout)
		.Then([this]()
		{
			using UE::GameplayDebugger::Test::IsCompleteWithoutError;
			const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem(GEditor->PlayWorld->GetSubsystem<UGameplayDebuggerSubsystem>());
			ASSERT_THAT(IsTrue(GEditor->IsSimulateInEditorInProgress()));

			// the session's start enabled the debugger, not a toggle
			ASSERT_THAT(IsTrue(Subsystem.IsGameplayDebuggerActive()));
			const FGameplayDebuggerState State = Subsystem.GetState();
			ASSERT_THAT(IsTrue(State.bIsEnabled));
			ASSERT_THAT(IsFalse(State.bIsLocallyEnabled));
			ASSERT_THAT(IsTrue(CaptureRaise([&Subsystem]() { Subsystem.GetCategorySnapshots({}); }).IsEmpty()));
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD")), TEXT("disabled in Simulate"))));

			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(true))));
			ASSERT_THAT(IsTrue(Subsystem.GetState().bIsEnabled));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(false))));
			ASSERT_THAT(IsFalse(Subsystem.IsGameplayDebuggerActive()));
			ASSERT_THAT(IsFalse(Subsystem.GetState().bIsEnabled));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(true))));
			ASSERT_THAT(IsTrue(Subsystem.IsGameplayDebuggerActive()));
			ASSERT_THAT(IsTrue(Subsystem.GetState().bIsEnabled));
			GEditor->RequestEndPlayMap();
		})
		.Until(TEXT("the Simulate session ends"), []()
		{
			return GEditor->PlayWorld == nullptr;
		}, EngineReactionTimeout);
	}

	TEST_METHOD(Toolset_ForwardsTheEditorCalls)
	{
		using namespace UE::GameplayDebugger::EditorModeTest;
		if (!HasLevelViewports())
		{
			return;
		}
		CallToolset<void>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SetAIDebugShowFlagEnabled), true);
		ASSERT_THAT(IsTrue(EveryLevelViewportHasDebugAI(true)));
		ASSERT_THAT(IsTrue(CallToolset<bool>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, IsAIDebugShowFlagEnabled))));
		CallToolset<void>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SetAIDebugShowFlagEnabled), false);
		ASSERT_THAT(IsFalse(CallToolset<bool>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, IsAIDebugShowFlagEnabled))));
		ASSERT_THAT(IsFalse(CallToolset<bool>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, IsEditorModeActive))));
		if (!HasToolkitHost())
		{
			return;
		}
		CallToolset<void>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SetAIDebugShowFlagEnabled), true);
		FGameplayDebuggerModule::OnDebuggerEdModeActivation.Broadcast();
		ASSERT_THAT(IsTrue(CallToolset<bool>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, IsEditorModeActive))));
	}
};

#endif // WITH_GAMEPLAY_DEBUGGER_MENU && WITH_AUTOMATION_TESTS
