// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_GAMEPLAY_DEBUGGER_MENU

#include "CQTest.h"
#include "Components/MapTestSpawner.h"
#include "Components/PIENetworkComponent.h"

#include "AsyncFunctionResult/AsyncFunctionResultObject.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Components/InputComponent.h"
#include "Editor.h"
#include "Engine/DebugCameraController.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "GameplayDebugger.h"
#include "GameplayDebuggerCategory.h"
#include "GameplayDebuggerCategoryReplicator.h"
#include "GameplayDebuggerConfig.h"
#include "GameplayDebuggerLocalController.h"
#include "NavigationSystem.h"
#include "GameplayDebuggerScriptingTestProxy.h"
#include "GameplayDebuggerTestListener.h"
#include "GameplayDebuggerToolset.h"
#include "Scripting/GameplayDebuggerSubsystem.h"

#if WITH_AUTOMATION_TESTS

namespace UE::GameplayDebugger::Test
{
	const FName CategoryName = TEXT("ScriptingTest");

	/** Runs Func in a script frame, so UKismetSystemLibrary::RaiseScriptError broadcasts, and returns what it raised. */
	FString CaptureScriptError(TFunction<void()>&& Func)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Func));
		return Capture.GetCapturedMessage();
	}

	/**
	 * Category with a known output on every channel the subsystem reads: a replicated line and shape, a per-actor data pack,
	 * a data pack whose content never changes, and DrawData text including a two-cell PrintAt row.
	 * DrawData also prints what the text capture must translate: a named color, a two-line Print, and a one-line cell after a two-line one.
	 * Every handler counts its runs.
	 * The count travels in the actor pack (HandlerRuns, so a client sees the server's) and stays on the instance (LocalHandlerRuns, what ran here).
	 * A third pack outgrows one packet after compression (random bytes seeded by the count), so a handler's collect starts a multi-packet transfer.
	 * After ChurnBigPack runs, that pack's bytes change on every collect, from seeds no handler count reaches.
	 * BraceLines are replicated lines too, and so is a two-line one whose color tag carries across its newline.
	 */
	class FTestCategory : public FGameplayDebuggerCategory
	{
	public:
		FTestCategory()
		{
			SetDataPackReplication<FActorPack>(&ActorPack);
			SetDataPackReplication<FConstantPack>(&ConstantPack);
			SetDataPackReplication<FBigPack>(&BigPack);
			BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("LocalHandler"), TEXT("Seven")), this, &FTestCategory::OnLocalHandler);
			BindKeyPress(TEXT("Eight"), this, &FTestCategory::OnKeyOnlyHandler);
			BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("ReplicatedHandler"), TEXT("Nine")), this, &FTestCategory::OnReplicatedHandler
				, EGameplayDebuggerInputMode::Replicated);
			BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("ChurnBigPack"), TEXT("Zero")), this, &FTestCategory::OnChurnBigPack
				, EGameplayDebuggerInputMode::Replicated);
		}

		virtual void DescribeState(TArray<FGameplayDebuggerStateValue>& OutState) const override
		{
			OutState.Add({ TEXT("HandlerRuns"), LexToString(ActorPack.HandlerRuns) });
			OutState.Add({ TEXT("LocalHandlerRuns"), LexToString(HandlerRuns) });
		}

		/** The config-named Local handler, the key-only handler and the two config-named Replicated handlers, as GetCategories should list them. */
		static TArray<FName> ExpectedHandlerNames()
		{
			return { TEXT("LocalHandler"), TEXT("Eight"), TEXT("ReplicatedHandler"), TEXT("ChurnBigPack") };
		}

		static TSharedRef<FGameplayDebuggerCategory> MakeInstance()
		{
			return MakeShared<FTestCategory>();
		}

		/** Lines with braces outside well-formed markup, each paired with what stripping the markup leaves of it. */
		static TArray<TPair<FString, FString>> BraceLines()
		{
			return {
				{ TEXT("{"), TEXT("{") },
				{ TEXT("{yellow}a}b{c"), TEXT("a}b{c") },
				{ TEXT("{green}tagged{white} then {"), TEXT("tagged then {") },
			};
		}

		/** Wider than one packet even compressed, so its transfer needs the client's confirmation. */
		struct FBigPack
		{
			TArray<uint8> Bytes;
			void Serialize(FArchive& Ar)
			{
				Ar << Bytes;
			}
		};

		virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override
		{
			AddTextLine(FString::Printf(TEXT("Collected for: {yellow}%s"), *GetNameSafe(DebugActor)));
			for (const TPair<FString, FString>& BraceLine : BraceLines())
			{
				AddTextLine(BraceLine.Key);
			}
			AddTextLine(TEXT("{red}ReplicatedA\nReplicatedB"));
			AddShape(FGameplayDebuggerShape::MakePoint(FVector(1., 2., 3.), 10.f, FColor::Red, TEXT("TestPoint")));
			ActorPack.ActorName = GetNameSafe(DebugActor);
			ActorPack.HandlerRuns = HandlerRuns;
			if (bChurnBigPack)
			{
				++ChurnCollects;
			}
			FRandomStream Noise(bChurnBigPack ? ChurnSeedBase + ChurnCollects : HandlerRuns);
			// PacketSize is a non-const static, so this cannot be constexpr
			const int32 MoreThanThreePacketsBytes = 3 * FGameplayDebuggerDataPack::PacketSize + 1;
			BigPack.Bytes.SetNumUninitialized(MoreThanThreePacketsBytes);
			for (uint8& Byte : BigPack.Bytes)
			{
				Byte = static_cast<uint8>(Noise.RandHelper(256));
			}
		}

		virtual void DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext) override
		{
			CanvasContext.Printf(TEXT("DataPack: %s"), *ActorPack.ActorName);
			const float RowY = CanvasContext.CursorY;
			constexpr float SecondColumnX = 200.f;
			CanvasContext.PrintAt(0.f, RowY, TEXT("CellA"));
			CanvasContext.PrintAt(SecondColumnX, RowY, TEXT("CellB"));

			CanvasContext.Print(FColor::Red, TEXT("RedA\nRedB"));
			// a cell at the cursor joins one placed two lines below the two-line Print's start only if that Print advanced by both lines
			const float LineHeight = CanvasContext.GetLineHeight();
			float TwoLinesBelowY = CanvasContext.CursorY;
			TwoLinesBelowY += LineHeight;
			TwoLinesBelowY += LineHeight;
			CanvasContext.Print(TEXT("TwoLinesA\nTwoLinesB"));
			CanvasContext.PrintAt(0.f, CanvasContext.CursorY, TEXT("AtCursor"));
			CanvasContext.PrintAt(SecondColumnX, TwoLinesBelowY, TEXT("TwoLinesBelow"));
			const float TallRowY = TwoLinesBelowY + 2.f * LineHeight;
			CanvasContext.PrintAt(0.f, TallRowY, TEXT("TallA\nTallB"));
			CanvasContext.PrintAt(SecondColumnX, TallRowY, TEXT("Short"));

			CanvasContext.Print(FColor(1, 2, 3), TEXT("Unnamed"));
			CanvasContext.Print(TEXT("{yellow}Carried\nOn"));
			const float ColoredRowY = CanvasContext.CursorY;
			CanvasContext.PrintAt(0.f, ColoredRowY, FColor::Red, TEXT("RedCell"));
			CanvasContext.PrintAt(SecondColumnX, ColoredRowY, TEXT("WhiteCell"));
		}

	private:
		void OnLocalHandler()
		{
			++HandlerRuns;
		}

		void OnKeyOnlyHandler()
		{
			++HandlerRuns;
		}

		void OnReplicatedHandler()
		{
			++HandlerRuns;
		}

		void OnChurnBigPack()
		{
			++HandlerRuns;
			bChurnBigPack = true;
		}

		struct FActorPack
		{
			FString ActorName;
			int32 HandlerRuns = 0;
			void Serialize(FArchive& Ar)
			{
				Ar << ActorName << HandlerRuns;
			}
		};

		struct FConstantPack
		{
			int32 Value = 7;
			void Serialize(FArchive& Ar)
			{
				Ar << Value;
			}
		};


		FActorPack ActorPack;
		FConstantPack ConstantPack;
		FBigPack BigPack;
		static constexpr int32 ChurnSeedBase = 1000;
		int32 HandlerRuns = 0;
		int32 ChurnCollects = 0;
		bool bChurnBigPack = false;
	};

	void RegisterTestCategory()
	{
		IGameplayDebugger& GameplayDebugger = IGameplayDebugger::Get();
		GameplayDebugger.RegisterCategory(CategoryName, IGameplayDebugger::FOnGetCategory::CreateStatic(&FTestCategory::MakeInstance)
			, EGameplayDebuggerCategoryState::Disabled);
		GameplayDebugger.NotifyCategoriesChanged();
	}

	void UnregisterTestCategory()
	{
		if (IGameplayDebugger::IsAvailable())
		{
			IGameplayDebugger& GameplayDebugger = IGameplayDebugger::Get();
			GameplayDebugger.UnregisterCategory(CategoryName);
			GameplayDebugger.NotifyCategoriesChanged();
		}
	}

	const FGameplayDebuggerCategorySnapshot* FindSnapshot(const TArray<FGameplayDebuggerCategorySnapshot>& Snapshots, const FName Name)
	{
		return Snapshots.FindByPredicate([Name](const FGameplayDebuggerCategorySnapshot& Snapshot) { return Snapshot.Category == Name; });
	}

	bool HasLine(const FGameplayDebuggerCategorySnapshot& Snapshot, const FString& Line)
	{
		return Snapshot.Lines.Contains(Line);
	}

	/** Test category snapshot once its data belongs to ExpectedActorName and is not pending; null until then. */
	const FGameplayDebuggerCategorySnapshot* FindSettledSnapshot(const TArray<FGameplayDebuggerCategorySnapshot>& Snapshots
		, const FString& ExpectedActorName)
	{
		const FGameplayDebuggerCategorySnapshot* Snapshot = FindSnapshot(Snapshots, CategoryName);
		const bool bSettled = Snapshot && !Snapshot->bDataPending
			&& HasLine(*Snapshot, FString::Printf(TEXT("DataPack: %s"), *ExpectedActorName));
		return bSettled ? Snapshot : nullptr;
	}

	const FGameplayDebuggerCategoryState* FindTestCategoryState(const TArray<FGameplayDebuggerCategoryState>& States)
	{
		return States.FindByPredicate([](const FGameplayDebuggerCategoryState& State) { return State.Name == CategoryName; });
	}

	const FGameplayDebuggerExtensionDescription* FindExtension(const TArray<FGameplayDebuggerExtensionDescription>& Extensions, const FName Name)
	{
		return Extensions.FindByPredicate([Name](const FGameplayDebuggerExtensionDescription& Extension) { return Extension.Name == Name; });
	}

	const FGameplayDebuggerStateValue* FindStateValue(const TArray<FGameplayDebuggerStateValue>& State, const FName Name)
	{
		return State.FindByPredicate([Name](const FGameplayDebuggerStateValue& Value) { return Value.Name == Name; });
	}

	const FGameplayDebuggerInputHandlerDescription* FindHandler(const TArray<FGameplayDebuggerInputHandlerDescription>& Handlers, const FName Name)
	{
		return Handlers.FindByPredicate([Name](const FGameplayDebuggerInputHandlerDescription& Handler) { return Handler.Name == Name; });
	}

	template<typename ResultType>
	bool IsErrorContaining(const TStrongObjectPtr<ResultType>& Result, const TCHAR* Text)
	{
		return Result.IsValid() && Result->bIsComplete && Result->Error.Contains(Text);
	}

	/** The last player controller in World that is not locally controlled, or nullptr. */
	APlayerController* FindRemotePlayerController(UWorld& World)
	{
		APlayerController* RemotePC = nullptr;
		for (FConstPlayerControllerIterator It = World.GetPlayerControllerIterator(); It; ++It)
		{
			if (It->IsValid() && !It->Get()->IsLocalController())
			{
				RemotePC = It->Get();
			}
		}
		return RemotePC;
	}

	/** Calls a UGameplayDebuggerToolset static on its class default object, reaching the forwarders the editor module does not export. */
	template<typename ReturnType, typename... ArgTypes>
	ReturnType CallToolset(const FName FunctionName, const ArgTypes&... Args)
	{
		return CallReflected<ReturnType>(*GetMutableDefault<UGameplayDebuggerToolset>(), FunctionName, Args...);
	}

	/** Binds a press and a release handler on one key, both key-named, then two handlers on other keys under one explicit HandlerName. */
	class FInputHandlerNamingCategory : public FGameplayDebuggerCategory
	{
	public:
		FInputHandlerNamingCategory()
		{
			FGameplayDebuggerInputModifier Release;
			Release.bPressed = false;
			Release.bReleased = true;
			PressId = BindKeyPress(TEXT("Seven"), FGameplayDebuggerInputModifier(), this, &FInputHandlerNamingCategory::OnInput);
			ReleaseId = BindKeyPress(TEXT("Seven"), Release, this, &FInputHandlerNamingCategory::OnInput);
			FirstNamedId = BindKeyPress(TEXT("Eight"), FGameplayDebuggerInputModifier(), SharedName, this, &FInputHandlerNamingCategory::OnInput);
			SecondNamedId = BindKeyPress(TEXT("Nine"), FGameplayDebuggerInputModifier(), SharedName, this, &FInputHandlerNamingCategory::OnInput);
		}

		void OnInput()
		{
		}

		inline static const FName SharedName = TEXT("SharedName");
		int32 PressId = INDEX_NONE;
		int32 ReleaseId = INDEX_NONE;
		int32 FirstNamedId = INDEX_NONE;
		int32 SecondNamedId = INDEX_NONE;
	};
} // namespace UE::GameplayDebugger::Test

TEST_CLASS(FGameplayDebuggerSubsystemStandaloneCQTest, "System.AI.GameplayDebugger.Scripting.Standalone")
{
	TUniquePtr<FMapTestSpawner> Spawner;
	UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem;
	AActor* ActorA = nullptr;
	AActor* ActorB = nullptr;

	BEFORE_ALL()
	{
		UE::GameplayDebugger::Test::RegisterTestCategory();
	}

	AFTER_ALL()
	{
		UE::GameplayDebugger::Test::UnregisterTestCategory();
	}

	BEFORE_EACH()
	{
		Spawner = FMapTestSpawner::CreateFromTempLevel(TestCommandBuilder);
		ASSERT_THAT(IsNotNull(Spawner));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]()
		{
			Subsystem = UE::GameplayDebugger::Test::FScriptedSubsystem(Spawner->GetWorld().GetSubsystem<UGameplayDebuggerSubsystem>());
			ASSERT_THAT(IsTrue(Subsystem.IsValid()));
			ActorA = &Spawner->SpawnActor<APawn>();
			ActorB = &Spawner->SpawnActor<APawn>();
		});
	}

	/** Activates the debugger and enables the test category; false, with an error naming the step, on the first request that failed. */
	bool ActivateWithTestCategory()
	{
		using namespace UE::GameplayDebugger::Test;
		const TStrongObjectPtr<UAsyncFunctionResultVoid> Activation = Subsystem.SetGameplayDebuggerActive(true);
		if (!IsCompleteWithoutError(Activation))
		{
			TestRunner->AddError(FString::Printf(TEXT("SetGameplayDebuggerActive(true) failed: %s"), *Activation->Error));
			return false;
		}
		const TStrongObjectPtr<UAsyncFunctionResultVoid> Toggle = Subsystem.SetCategoryEnabled(CategoryName, true);
		if (!IsCompleteWithoutError(Toggle))
		{
			TestRunner->AddError(FString::Printf(TEXT("SetCategoryEnabled(%s, true) failed: %s"), *CategoryName.ToString(), *Toggle->Error));
			return false;
		}
		return true;
	}

	TEST_METHOD(SetGameplayDebuggerActive_TogglesLikeTheActivationKey)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsFalse(Subsystem.IsGameplayDebuggerActive()));
			// authority completes in the call
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(true))));
			ASSERT_THAT(IsTrue(Subsystem.IsGameplayDebuggerActive()));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(false))));
			ASSERT_THAT(IsFalse(Subsystem.IsGameplayDebuggerActive()));
		});
	}

	TEST_METHOD(DefaultObject_HasNoWorld_Raises)
	{
		const UE::GameplayDebugger::Test::FScriptedSubsystem DefaultObject(GetMutableDefault<UGameplayDebuggerSubsystem>());
		const FString Error = UE::GameplayDebugger::Test::CaptureScriptError([&DefaultObject]() { DefaultObject.GetCategories(); });
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("belongs to no world"))));
	}

	TEST_METHOD(GetCategorySnapshots_WhileInactive_Raises)
	{
		TestCommandBuilder.Do([this]()
		{
			const FString Error = UE::GameplayDebugger::Test::CaptureScriptError([this]()
			{
				Subsystem.GetCategorySnapshots({}, /*bStripMarkup*/ false);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("not active"))));
		});
	}

	TEST_METHOD(SetCategoryEnabled_ByExactName_ShowsInGetCategories)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			const TArray<FGameplayDebuggerCategoryState> Before = Subsystem.GetCategories();
			const FGameplayDebuggerCategoryState* BeforeState = FindTestCategoryState(Before);
			ASSERT_THAT(IsNotNull(BeforeState));
			ASSERT_THAT(IsFalse(BeforeState->bEnabled));

			Subsystem.SetCategoryEnabled(CategoryName, true);
			const TArray<FGameplayDebuggerCategoryState> After = Subsystem.GetCategories();
			const FGameplayDebuggerCategoryState* AfterState = FindTestCategoryState(After);
			ASSERT_THAT(IsNotNull(AfterState));
			ASSERT_THAT(IsTrue(AfterState->bEnabled));
		});
	}

	TEST_METHOD(SetCategoryEnabled_UnknownName_ErrorResultWithKnownNames)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			const TStrongObjectPtr<UAsyncFunctionResultVoid> Result = Subsystem.SetCategoryEnabled(TEXT("NoSuchCategory"), true);
			ASSERT_THAT(IsTrue(IsErrorContaining(Result, TEXT("Unknown Gameplay Debugger category 'NoSuchCategory'"))));
			ASSERT_THAT(IsTrue(Result->Error.Contains(CategoryName.ToString())));
		});
	}

	TEST_METHOD(IsAvailable_TrueHere_FalseForAWorldWithoutContext)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(Subsystem.IsAvailable()));
			UWorld* Orphan = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("GameplayDebuggerScriptingOrphan"));
			ASSERT_THAT(IsNotNull(Orphan));
			ON_SCOPE_EXIT
			{
				Orphan->DestroyWorld(/*bInformEngineOfWorld*/ false);
			};
			const FScriptedSubsystem OrphanSubsystem(Orphan->GetSubsystem<UGameplayDebuggerSubsystem>());
			ASSERT_THAT(IsTrue(OrphanSubsystem.IsValid()));
			ASSERT_THAT(IsFalse(OrphanSubsystem.IsAvailable()));

			// every reader raises the same reason, every mutator returns it
			const TCHAR* Reason = TEXT("no world context");
			ASSERT_THAT(IsTrue(CaptureScriptError([&OrphanSubsystem]() { OrphanSubsystem.GetState(); }).Contains(Reason)));
			ASSERT_THAT(IsTrue(CaptureScriptError([&OrphanSubsystem]() { OrphanSubsystem.GetExtensions(); }).Contains(Reason)));
			ASSERT_THAT(IsTrue(CaptureScriptError([&OrphanSubsystem]() { OrphanSubsystem.GetDebugActor(); }).Contains(Reason)));
			ASSERT_THAT(IsTrue(CaptureScriptError([&OrphanSubsystem]() { OrphanSubsystem.IsGameplayDebuggerActive(); }).Contains(Reason)));
			ASSERT_THAT(IsTrue(IsErrorContaining(OrphanSubsystem.SetGameplayDebuggerActive(true), Reason)));
			ASSERT_THAT(IsTrue(IsErrorContaining(OrphanSubsystem.SetDebugActor(nullptr), Reason)));
			ASSERT_THAT(IsTrue(IsErrorContaining(OrphanSubsystem.SetCategoryEnabled(CategoryName, true), Reason)));
			ASSERT_THAT(IsTrue(CaptureScriptError([&OrphanSubsystem]() { OrphanSubsystem.SetActiveRow(0); }).Contains(Reason)));
			ASSERT_THAT(IsTrue(IsErrorContaining(OrphanSubsystem.SetDebugActorByName(TEXT("Any")), Reason)));
			ASSERT_THAT(IsTrue(IsErrorContaining(OrphanSubsystem.PickDebugActor(), Reason)));
			ASSERT_THAT(IsTrue(IsErrorContaining(OrphanSubsystem.SendCategoryInput(CategoryName, TEXT("LocalHandler")), Reason)));
			ASSERT_THAT(IsTrue(IsErrorContaining(OrphanSubsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD")), Reason)));
		});
	}

	TEST_METHOD(Player_FromAnotherWorld_Raises)
	{
		TestCommandBuilder.Do([this]()
		{
			UWorld* Other = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("GameplayDebuggerScriptingOtherWorld"));
			ASSERT_THAT(IsNotNull(Other));
			ON_SCOPE_EXIT
			{
				Other->DestroyWorld(/*bInformEngineOfWorld*/ false);
			};
			Other->InitializeActorsForPlay(FURL());
			APlayerController* ForeignPC = Other->SpawnActor<APlayerController>();
			ASSERT_THAT(IsNotNull(ForeignPC));
			ASSERT_THAT(IsFalse(Subsystem.IsAvailable(ForeignPC)));
			const FString Error = UE::GameplayDebugger::Test::CaptureScriptError([this, ForeignPC]() { Subsystem.GetCategories(ForeignPC); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("this subsystem in"))));
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Subsystem.SetDebugActor(nullptr, ForeignPC)
				, TEXT("this subsystem in"))));

			// the toolset resolves a given player's own world, not the first world with a local player
			ASSERT_THAT(AreEqual(Other->GetSubsystem<UGameplayDebuggerSubsystem>(), UGameplayDebuggerToolset::ResolveSubsystem(ForeignPC)));
			ASSERT_THAT(AreEqual(Spawner->GetWorld().GetSubsystem<UGameplayDebuggerSubsystem>(), UGameplayDebuggerToolset::ResolveSubsystem()));
		});
	}

	TEST_METHOD(GetState_ReportsActivationActorAndRows)
	{
		TestCommandBuilder.Do([this]()
		{
			FGameplayDebuggerState State = Subsystem.GetState();
			ASSERT_THAT(IsFalse(State.bIsEnabled));
			ASSERT_THAT(IsFalse(State.bIsLocallyEnabled));
			ASSERT_THAT(IsFalse(State.bIsEditorWorld));
			ASSERT_THAT(IsTrue(State.NumRows >= 1));

			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(ActorA);
			State = Subsystem.GetState();
			ASSERT_THAT(IsTrue(State.bIsEnabled));
			ASSERT_THAT(IsTrue(State.bIsLocallyEnabled));
			ASSERT_THAT(AreEqual(ActorA, State.DebugActor.Get()));
			ASSERT_THAT(AreEqual(ActorA->GetFName(), State.DebugActorName));
			ASSERT_THAT(AreEqual(static_cast<int32>(ROLE_Authority), static_cast<int32>(State.DebugActorRole.GetValue())));
			ASSERT_THAT(AreEqual(0, State.ActiveRowIndex));
		});
	}

	TEST_METHOD(GetCategories_ListsSlotRowAndHandlerNames)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			const TArray<FGameplayDebuggerCategoryState> Categories = Subsystem.GetCategories();
			const FGameplayDebuggerCategoryState* State = FindTestCategoryState(Categories);
			ASSERT_THAT(IsNotNull(State));
			ASSERT_THAT(IsTrue(State->SlotIndex >= 0));
			ASSERT_THAT(AreEqual(State->SlotIndex / UGameplayDebuggerLocalController::GetNumCategoriesPerRow(), State->RowIndex));
			ASSERT_THAT(IsTrue(State->SlotName.Contains(CategoryName.ToString())));
			ASSERT_THAT(IsTrue(State->bIsLocal));
			ASSERT_THAT(IsTrue(State->bHasAuthority));
			ASSERT_THAT(AreEqual(FTestCategory::ExpectedHandlerNames(), HandlerNames(State->InputHandlers)));
			const FGameplayDebuggerInputHandlerDescription* Replicated = FindHandler(State->InputHandlers, TEXT("ReplicatedHandler"));
			const FGameplayDebuggerInputHandlerDescription* KeyOnly = FindHandler(State->InputHandlers, TEXT("Eight"));
			ASSERT_THAT(IsNotNull(Replicated));
			ASSERT_THAT(IsNotNull(KeyOnly));
			ASSERT_THAT(AreEqual(static_cast<int32>(EGameplayDebuggerInputMode::Replicated), static_cast<int32>(Replicated->Mode)));
			ASSERT_THAT(AreEqual(FString(TEXT("Eight")), KeyOnly->KeyDescription));
		});
	}

	TEST_METHOD(GetExtensions_ListsHUDAndSpectatorWithStateAndHandlers)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			const TArray<FGameplayDebuggerExtensionDescription> Extensions = Subsystem.GetExtensions();
			const FGameplayDebuggerExtensionDescription* HUD = FindExtension(Extensions, TEXT("GameHUD"));
			const FGameplayDebuggerExtensionDescription* Spectator = FindExtension(Extensions, TEXT("Spectator"));
			ASSERT_THAT(IsNotNull(HUD));
			ASSERT_THAT(IsNotNull(Spectator));
			ASSERT_THAT(AreEqual(TArray<FName>({ TEXT("ToggleHUD"), TEXT("ToggleMessages") }), HandlerNames(HUD->InputHandlers)));
			ASSERT_THAT(IsNotNull(FindStateValue(HUD->State, TEXT("GameHUD"))));
			ASSERT_THAT(IsNotNull(FindStateValue(HUD->State, TEXT("DebugMessages"))));
			ASSERT_THAT(AreEqual(TArray<FName>({ TEXT("Toggle") }), HandlerNames(Spectator->InputHandlers)));
			ASSERT_THAT(IsFalse(Spectator->bActive));
		});
	}

	TEST_METHOD(GetRememberedCategories_ReadsTheRuntimeSettings)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
			const TSet<FName> Saved = Settings->EnabledCategories;
			ON_SCOPE_EXIT
			{
				// bRemember saved the config, so the restore must too
				Settings->EnabledCategories = Saved;
				Settings->SaveConfig();
			};
			Settings->EnabledCategories = { TEXT("Zeta"), TEXT("Alpha") };
			ASSERT_THAT(AreEqual(TArray<FName>({ TEXT("Alpha"), TEXT("Zeta") }), Subsystem.GetRememberedCategories()));

			// bRemember writes the setting the HUD slot key does, for this one category
			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetCategoryEnabled(CategoryName, true, /*bRemember*/ true))));
			ASSERT_THAT(IsTrue(Subsystem.GetRememberedCategories().Contains(CategoryName)));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetCategoryEnabled(CategoryName, false, /*bRemember*/ true))));
			ASSERT_THAT(IsFalse(Subsystem.GetRememberedCategories().Contains(CategoryName)));
		});
	}

	TEST_METHOD(GetCategorySnapshots_CapturesLinesShapesAndDrawText)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(ActorA);
			ASSERT_THAT(AreEqual(ActorA, Subsystem.GetDebugActor()));

			const TArray<FGameplayDebuggerCategorySnapshot> Raw = Subsystem.GetCategorySnapshots({ CategoryName }, /*bStripMarkup*/ false);
			ASSERT_THAT(AreEqual(1, Raw.Num()));
			const FGameplayDebuggerCategorySnapshot& Snapshot = Raw[0];
			ASSERT_THAT(IsFalse(Snapshot.bDataPending));
			ASSERT_THAT(IsTrue(Snapshot.bDrawnOnHud));
			ASSERT_THAT(AreEqual(3, Snapshot.DataPacks.Num()));
			ASSERT_THAT(IsFalse(Snapshot.DataPacks[0].bIsReplicating));
			const FGameplayDebuggerStateValue* HandlerRuns = FindStateValue(Snapshot.State, TEXT("HandlerRuns"));
			ASSERT_THAT(IsNotNull(HandlerRuns));
			ASSERT_THAT(AreEqual(FString(TEXT("0")), HandlerRuns->Value));
			ASSERT_THAT(IsTrue(HasLine(Snapshot, FString::Printf(TEXT("Collected for: {yellow}%s"), *ActorA->GetName()))));
			ASSERT_THAT(IsTrue(HasLine(Snapshot, FString::Printf(TEXT("DataPack: %s"), *ActorA->GetName()))));
			ASSERT_THAT(IsTrue(HasLine(Snapshot, TEXT("CellA  CellB"))));
			ASSERT_THAT(AreEqual(1, Snapshot.Shapes.Num()));
			ASSERT_THAT(AreEqual(FString(TEXT("TestPoint")), Snapshot.Shapes[0].Description));

			const TArray<FGameplayDebuggerCategorySnapshot> Stripped = Subsystem.GetCategorySnapshots({ CategoryName });
			ASSERT_THAT(AreEqual(1, Stripped.Num()));
			ASSERT_THAT(IsTrue(HasLine(Stripped[0], FString::Printf(TEXT("Collected for: %s"), *ActorA->GetName()))));
		});
	}

	TEST_METHOD(GetCategorySnapshots_StripMarkup_KeepsBracesOutsideMarkup)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(ActorA);

			const TArray<FGameplayDebuggerCategorySnapshot> Raw = Subsystem.GetCategorySnapshots({ CategoryName }, /*bStripMarkup*/ false);
			const TArray<FGameplayDebuggerCategorySnapshot> Stripped = Subsystem.GetCategorySnapshots({ CategoryName });
			ASSERT_THAT(AreEqual(1, Raw.Num()));
			ASSERT_THAT(AreEqual(1, Stripped.Num()));
			for (const TPair<FString, FString>& BraceLine : FTestCategory::BraceLines())
			{
				ASSERT_THAT(IsTrue(HasLine(Raw[0], BraceLine.Key), *BraceLine.Key));
				ASSERT_THAT(IsTrue(HasLine(Stripped[0], BraceLine.Value), *BraceLine.Key));
			}
		});
	}

	TEST_METHOD(GetCategorySnapshots_CaptureKeepsNamedColors_AdvancesPerLine_JoinsACellToItsRowsFirstLine)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(ActorA);

			const TArray<FGameplayDebuggerCategorySnapshot> Raw = Subsystem.GetCategorySnapshots({ CategoryName }, /*bStripMarkup*/ false);
			ASSERT_THAT(AreEqual(1, Raw.Num()));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{red}RedA"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{red}RedB"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("AtCursor  TwoLinesBelow"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("TallA  Short"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("TallB"))));
			// an unnamed color keeps its value, an inline tag carries across the newline, and each cell states the color it draws in
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{R=1,G=2,B=3,A=255}Unnamed"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{yellow}Carried"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{yellow}On"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{red}RedCell  {white}WhiteCell"))));
		});
	}

	TEST_METHOD(GetCategorySnapshots_ReplicatedLineCarriesColorAcrossNewline)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(ActorA);

			const TArray<FGameplayDebuggerCategorySnapshot> Raw = Subsystem.GetCategorySnapshots({ CategoryName }, /*bStripMarkup*/ false);
			ASSERT_THAT(AreEqual(1, Raw.Num()));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{red}ReplicatedA"))));
			ASSERT_THAT(IsTrue(HasLine(Raw[0], TEXT("{red}ReplicatedB"))));

			const TArray<FGameplayDebuggerCategorySnapshot> Stripped = Subsystem.GetCategorySnapshots({ CategoryName });
			ASSERT_THAT(AreEqual(1, Stripped.Num()));
			ASSERT_THAT(IsTrue(HasLine(Stripped[0], TEXT("ReplicatedA"))));
			ASSERT_THAT(IsTrue(HasLine(Stripped[0], TEXT("ReplicatedB"))));
		});
	}

	TEST_METHOD(SetDebugActor_OnAuthority_NextSnapshotIsCurrent)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(ActorA);
			Subsystem.SetDebugActor(ActorB);
			const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ CategoryName });
			ASSERT_THAT(IsNotNull(FindSettledSnapshot(Snapshots, ActorB->GetName())));
		});
	}

	TEST_METHOD(GetCategorySnapshots_WithoutDebugActor_HidesActorCategory)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(nullptr);
			const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ CategoryName });
			ASSERT_THAT(AreEqual(1, Snapshots.Num()));
			ASSERT_THAT(IsFalse(Snapshots[0].bDrawnOnHud));
			ASSERT_THAT(IsTrue(Snapshots[0].Lines.IsEmpty()));
			ASSERT_THAT(IsTrue(Snapshots[0].Shapes.IsEmpty()));
		});
	}

	TEST_METHOD(GetCategorySnapshots_DisabledOrUnknownCategory_Raises)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			Subsystem.SetGameplayDebuggerActive(true);
			Subsystem.SetCategoryEnabled(CategoryName, false);
			const FString Disabled = CaptureScriptError([this]() { Subsystem.GetCategorySnapshots({ CategoryName }); });
			ASSERT_THAT(IsTrue(Disabled.Contains(TEXT("is disabled"))));
			const FString Unknown = CaptureScriptError([this]() { Subsystem.GetCategorySnapshots({ TEXT("NoSuchCategory") }); });
			ASSERT_THAT(IsTrue(Unknown.Contains(TEXT("Unknown Gameplay Debugger category"))));
		});
	}

	TEST_METHOD(SetDebugActor_ActorFromAnotherWorld_ErrorResult)
	{
		TestCommandBuilder.Do([this]()
		{
			UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			ASSERT_THAT(IsNotNull(EditorWorld));
			AActor* EditorActor = EditorWorld ? EditorWorld->GetWorldSettings() : nullptr;
			ASSERT_THAT(IsNotNull(EditorActor));
			const TStrongObjectPtr<UAsyncFunctionResultVoid> Result = Subsystem.SetDebugActor(EditorActor);
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Result, TEXT("the debugger in"))));
			ASSERT_THAT(IsTrue(Subsystem.GetDebugActor() != EditorActor));
		});
	}

	TEST_METHOD(SetGameplayDebuggerActive_WhileActivationKeyHeld_ErrorResult)
	{
		TestCommandBuilder.Do([this]()
		{
			APlayerController* PC = Spawner->GetWorld().GetFirstPlayerController();
			ASSERT_THAT(IsNotNull(PC));
			UInputComponent* DebuggerInput = FindObject<UInputComponent>(PC, TEXT("GameplayDebug_Input"));
			ASSERT_THAT(IsNotNull(DebuggerInput));

			const FKey ActivationKey = GetDefault<UGameplayDebuggerConfig>()->ActivationKey;
			auto ExecuteActivationBinding = [DebuggerInput, &ActivationKey](const EInputEvent Event)
			{
				for (FInputKeyBinding& Binding : DebuggerInput->KeyBindings)
				{
					if (Binding.KeyEvent == Event && Binding.Chord == FInputChord(EModifierKey::None, ActivationKey))
					{
						Binding.KeyDelegate.Execute(ActivationKey);
						return true;
					}
				}
				return false;
			};

			ASSERT_THAT(IsTrue(ExecuteActivationBinding(IE_Pressed)));
			const TStrongObjectPtr<UAsyncFunctionResultVoid> Result = Subsystem.SetGameplayDebuggerActive(true);
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Result, TEXT("holding the Gameplay Debugger activation key"))));
			ASSERT_THAT(IsFalse(Subsystem.IsGameplayDebuggerActive()));

			// a short press toggles on release, as for a user tapping the key
			ASSERT_THAT(IsTrue(ExecuteActivationBinding(IE_Released)));
			ASSERT_THAT(IsTrue(Subsystem.IsGameplayDebuggerActive()));
		});
	}

	TEST_METHOD(Toolset_ForwardsToThisWorldsSubsystem)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
			const TSet<FName> Saved = Settings->EnabledCategories;
			ON_SCOPE_EXIT
			{
				Settings->EnabledCategories = Saved;
				Settings->SaveConfig();
			};

			// the editor toolset resolves the PIE world's subsystem and forwards readers, mutators and the statics to it
			ASSERT_THAT(AreEqual(Spawner->GetWorld().GetSubsystem<UGameplayDebuggerSubsystem>(), UGameplayDebuggerToolset::ResolveSubsystem()));
			ASSERT_THAT(IsTrue(UGameplayDebuggerToolset::IsAvailable()));
			ASSERT_THAT(IsTrue(IsErrorContaining(TStrongObjectPtr<UAsyncFunctionResultVoid>(
				UGameplayDebuggerToolset::SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD"))), TEXT("not active"))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(
				TStrongObjectPtr<UAsyncFunctionResultVoid>(UGameplayDebuggerToolset::SetGameplayDebuggerActive(true)))));
			ASSERT_THAT(IsTrue(Subsystem.IsGameplayDebuggerActive()));
			ASSERT_THAT(IsTrue(UGameplayDebuggerToolset::GetState().bIsEnabled));
			ASSERT_THAT(AreEqual(Subsystem.GetCategories().Num(), UGameplayDebuggerToolset::GetCategories().Num()));
			ASSERT_THAT(AreEqual(Subsystem.GetRememberedCategories(), UGameplayDebuggerToolset::GetRememberedCategories()));
			ASSERT_THAT(IsTrue(CaptureScriptError([]() { UGameplayDebuggerToolset::SetActiveRow(-1); }).Contains(TEXT("out of range"))));

			// the unexported forwarders, reached through reflection; each effect is read back from this world's subsystem
			ASSERT_THAT(IsTrue(CallToolset<bool>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, IsGameplayDebuggerActive))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(TStrongObjectPtr<UAsyncFunctionResultVoid>(CallToolset<UAsyncFunctionResultVoid*>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SetDebugActor), ActorA)))));
			ASSERT_THAT(AreEqual(ActorA, Subsystem.GetDebugActor()));
			ASSERT_THAT(AreEqual(ActorA, CallToolset<AActor*>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, GetDebugActor))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(TStrongObjectPtr<UAsyncFunctionResultVoid>(CallToolset<UAsyncFunctionResultVoid*>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SetDebugActorByName), ActorB->GetFName())))));
			ASSERT_THAT(AreEqual(ActorB, Subsystem.GetDebugActor()));

			// the fixture's rootless pawns sit at the view location, which the pick treats as in view
			Subsystem.SetDebugActor(nullptr);
			const TStrongObjectPtr<UAsyncFunctionResultObject> Picked(
				CallToolset<UAsyncFunctionResultObject*>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, PickDebugActor)));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Picked)));
			ASSERT_THAT(IsNotNull(Picked->Value.Get()));
			ASSERT_THAT(AreEqual(Picked->Value.Get(), static_cast<UObject*>(Subsystem.GetDebugActor())));

			const TArray<FGameplayDebuggerExtensionDescription> Extensions = CallToolset<TArray<FGameplayDebuggerExtensionDescription>>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, GetExtensions));
			ASSERT_THAT(IsNotNull(FindExtension(Extensions, TEXT("GameHUD"))));
			ASSERT_THAT(AreEqual(Subsystem.GetExtensions().Num(), Extensions.Num()));

			ASSERT_THAT(IsTrue(IsCompleteWithoutError(TStrongObjectPtr<UAsyncFunctionResultVoid>(CallToolset<UAsyncFunctionResultVoid*>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SetCategoryEnabled), CategoryName, true)))));
			const TArray<FGameplayDebuggerCategoryState> Categories = Subsystem.GetCategories();
			const FGameplayDebuggerCategoryState* TestCategory = FindTestCategoryState(Categories);
			ASSERT_THAT(IsNotNull(TestCategory));
			ASSERT_THAT(IsTrue(TestCategory->bEnabled));

			ASSERT_THAT(IsTrue(IsCompleteWithoutError(TStrongObjectPtr<UAsyncFunctionResultVoid>(CallToolset<UAsyncFunctionResultVoid*>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SendCategoryInput), CategoryName, FName(TEXT("LocalHandler")))))));
			ASSERT_THAT(AreEqual(FString(TEXT("1"))
				, StateValue(Subsystem.GetCategorySnapshots({ CategoryName }), CategoryName, TEXT("LocalHandlerRuns"))));
			const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = CallToolset<TArray<FGameplayDebuggerCategorySnapshot>>(
				GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, GetCategorySnapshots), TArray<FName>({ CategoryName }), true);
			ASSERT_THAT(AreEqual(FString(TEXT("1")), StateValue(Snapshots, CategoryName, TEXT("LocalHandlerRuns"))));

			CallToolset<void>(GET_FUNCTION_NAME_CHECKED(UGameplayDebuggerToolset, SetRememberedCategories)
				, TArray<FName>({ TEXT("Zeta"), TEXT("Alpha") }));
			ASSERT_THAT(AreEqual(TArray<FName>({ TEXT("Alpha"), TEXT("Zeta") }), Subsystem.GetRememberedCategories()));
		});
	}

	TEST_METHOD(SetDebugActorByName_SelectsTheNamedActor_ErrorsOnUnknown)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			Subsystem.SetGameplayDebuggerActive(true);
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetDebugActorByName(ActorB->GetFName()))));
			ASSERT_THAT(AreEqual(ActorB, Subsystem.GetDebugActor()));
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SetDebugActorByName(TEXT("NoSuchActor")), TEXT("No actor named 'NoSuchActor'"))));
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SetDebugActorByName(NAME_None), TEXT("No actor name given"))));
			ASSERT_THAT(AreEqual(ActorB, Subsystem.GetDebugActor()));
		});
	}

	TEST_METHOD(PickDebugActor_PicksThePawnInView_ErrorsWithNone)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			APlayerController* PC = Spawner->GetWorld().GetFirstPlayerController();
			ASSERT_THAT(IsNotNull(PC));
			FVector ViewLocation;
			FRotator ViewRotation;
			PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
			constexpr double PickDistance = 500.;
			constexpr double SideStep = 200.;
			const FVector Ahead = ViewRotation.Vector() * PickDistance;

			// the fixture's rootless pawns sit at the view location, which the pick treats as in view, so they go
			ActorA->Destroy();
			ActorB->Destroy();
			ActorA = nullptr;
			ActorB = nullptr;
			AActor* InView = &Spawner->SpawnActorAt<ADefaultPawn>(ViewLocation + Ahead, FRotator::ZeroRotator);
			AActor* Behind = &Spawner->SpawnActorAt<ADefaultPawn>(ViewLocation - Ahead, FRotator::ZeroRotator);

			Subsystem.SetGameplayDebuggerActive(true);
			Subsystem.SetDebugActor(nullptr);
			const TStrongObjectPtr<UAsyncFunctionResultObject> Picked = Subsystem.PickDebugActor();
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Picked)));
			ASSERT_THAT(AreEqual(static_cast<UObject*>(InView), Picked->Value.Get()));
			ASSERT_THAT(AreEqual(InView, Subsystem.GetDebugActor()));

			// nothing ahead: the selection stays
			ASSERT_THAT(IsTrue(InView->SetActorLocation(Behind->GetActorLocation() + FVector(0., SideStep, 0.))));
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.PickDebugActor(), TEXT("No pawn in view"))));
			ASSERT_THAT(AreEqual(InView, Subsystem.GetDebugActor()));
		});
	}

	TEST_METHOD(SetActiveRow_ShowsTheRow_RaisesOutOfRange)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			const int32 NumRows = Subsystem.GetState().NumRows;
			ASSERT_THAT(IsTrue(NumRows >= 1));
			Subsystem.SetActiveRow(NumRows - 1);
			ASSERT_THAT(AreEqual(NumRows - 1, Subsystem.GetState().ActiveRowIndex));
			ASSERT_THAT(IsTrue(CaptureScriptError([this, NumRows]() { Subsystem.SetActiveRow(NumRows); }).Contains(TEXT("out of range"))));
			ASSERT_THAT(IsTrue(CaptureScriptError([this]() { Subsystem.SetActiveRow(-1); }).Contains(TEXT("out of range"))));
			ASSERT_THAT(AreEqual(NumRows - 1, Subsystem.GetState().ActiveRowIndex));
			Subsystem.SetActiveRow(0);
			ASSERT_THAT(AreEqual(0, Subsystem.GetState().ActiveRowIndex));
		});
	}

	TEST_METHOD(SetRememberedCategories_ReplacesTheSet_EmptyRestoresDefaults)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
			const TSet<FName> Saved = Settings->EnabledCategories;
			ON_SCOPE_EXIT
			{
				Settings->EnabledCategories = Saved;
				Settings->SaveConfig();
			};
			Subsystem.SetRememberedCategories({ TEXT("Zeta"), TEXT("Alpha") });
			ASSERT_THAT(AreEqual(TArray<FName>({ TEXT("Alpha"), TEXT("Zeta") }), Subsystem.GetRememberedCategories()));
			Subsystem.SetRememberedCategories({});
			ASSERT_THAT(IsTrue(Subsystem.GetRememberedCategories().IsEmpty()));
		});
	}

	TEST_METHOD(SendCategoryInput_RunsTheNamedHandler_ErrorsOnUnknownDisabledAndInactive)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendCategoryInput(CategoryName, TEXT("LocalHandler")), TEXT("not active"))));

			ASSERT_THAT(IsTrue(ActivateWithTestCategory()));
			Subsystem.SetDebugActor(ActorA);
			ASSERT_THAT(AreEqual(FString(TEXT("0"))
				, StateValue(Subsystem.GetCategorySnapshots({ CategoryName }), CategoryName, TEXT("HandlerRuns"))));

			// config-named, key-only and Replicated handlers all run in place on authority, and the collect that follows shows it
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(CategoryName, TEXT("LocalHandler")))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(CategoryName, TEXT("Eight")))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(CategoryName, TEXT("ReplicatedHandler")))));
			const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ CategoryName });
			ASSERT_THAT(AreEqual(FString(TEXT("3")), StateValue(Snapshots, CategoryName, TEXT("HandlerRuns"))));
			ASSERT_THAT(AreEqual(FString(TEXT("3")), StateValue(Snapshots, CategoryName, TEXT("LocalHandlerRuns"))));

			const TStrongObjectPtr<UAsyncFunctionResultVoid> Unknown = Subsystem.SendCategoryInput(CategoryName, TEXT("NoSuchHandler"));
			ASSERT_THAT(IsTrue(IsErrorContaining(Unknown, TEXT("has no input handler 'NoSuchHandler'"))));
			ASSERT_THAT(IsTrue(Unknown->Error.Contains(TEXT("LocalHandler, Eight, ReplicatedHandler"))));
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendCategoryInput(TEXT("NoSuchCategory"), TEXT("LocalHandler"))
				, TEXT("Unknown Gameplay Debugger category"))));

			Subsystem.SetCategoryEnabled(CategoryName, false);
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendCategoryInput(CategoryName, TEXT("LocalHandler")), TEXT("is disabled"))));
		});
	}

	TEST_METHOD(SendExtensionInput_TogglesTheHUDAndMessages_ErrorsOnUnknown)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD")), TEXT("not active"))));
			Subsystem.SetGameplayDebuggerActive(true);

			// the HUD's on state and its DebugMessages value, read fresh each time
			const auto ReadHUD = [this](bool& bOutActive, FString& OutMessages)
			{
				const TArray<FGameplayDebuggerExtensionDescription> Extensions = Subsystem.GetExtensions();
				const FGameplayDebuggerExtensionDescription* HUD = FindExtension(Extensions, TEXT("GameHUD"));
				const FGameplayDebuggerStateValue* Messages = HUD ? FindStateValue(HUD->State, TEXT("DebugMessages")) : nullptr;
				bOutActive = HUD && HUD->bActive;
				OutMessages = Messages ? Messages->Value : FString();
				return Messages != nullptr;
			};
			bool bHUDBefore = false;
			FString MessagesBefore;
			ASSERT_THAT(IsTrue(ReadHUD(bHUDBefore, MessagesBefore)));
			// the messages flag is the engine's global, so it goes back whatever the asserts below do
			ON_SCOPE_EXIT
			{
				bool bHUDNow = false;
				FString MessagesNow;
				if (ReadHUD(bHUDNow, MessagesNow))
				{
					if (bHUDNow != bHUDBefore)
					{
						Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD"));
					}
					if (MessagesNow != MessagesBefore)
					{
						Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleMessages"));
					}
				}
			};

			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD")))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleMessages")))));
			bool bHUDAfter = false;
			FString MessagesAfter;
			ASSERT_THAT(IsTrue(ReadHUD(bHUDAfter, MessagesAfter)));
			ASSERT_THAT(AreEqual(!bHUDBefore, bHUDAfter));
			ASSERT_THAT(IsTrue(MessagesBefore != MessagesAfter));

			// toggled back
			Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD"));
			Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleMessages"));
			ASSERT_THAT(IsTrue(ReadHUD(bHUDAfter, MessagesAfter)));
			ASSERT_THAT(AreEqual(bHUDBefore, bHUDAfter));
			ASSERT_THAT(AreEqual(MessagesBefore, MessagesAfter));

			const TStrongObjectPtr<UAsyncFunctionResultVoid> Unknown = Subsystem.SendExtensionInput(TEXT("NoSuchExtension"), TEXT("Toggle"));
			ASSERT_THAT(IsTrue(IsErrorContaining(Unknown, TEXT("Unknown Gameplay Debugger extension 'NoSuchExtension'"))));
			ASSERT_THAT(IsTrue(Unknown->Error.Contains(TEXT("GameHUD"))));
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("NoSuchHandler"))
				, TEXT("has no input handler 'NoSuchHandler'"))));
		});
	}
};

/**
 * The Navmesh handlers Cycle Actor Reference, Cycle NavData and Lock Reference Location, run by name on a map with a navmesh,
 * their effect read back through State.
 */
TEST_CLASS(FGameplayDebuggerSubsystemNavmeshCQTest, "System.AI.GameplayDebugger.Scripting.Navmesh")
{
	const FName NavmeshCategory = TEXT("Navmesh");
	TUniquePtr<FMapTestSpawner> Spawner;
	UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem;
	APawn* Pawn = nullptr;

	/** The user's remembered categories, cleared while the test runs so Navmesh starts at its registered default, disabled. */
	TOptional<TSet<FName>> SavedRemembered;

	AFTER_EACH()
	{
		if (SavedRemembered.IsSet())
		{
			UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
			Settings->EnabledCategories = MoveTemp(SavedRemembered.GetValue());
			Settings->SaveConfig();
			SavedRemembered.Reset();
		}
	}

	BEFORE_EACH()
	{
		// the local controller restores the remembered categories when it is created with the world
		UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
		SavedRemembered = Settings->EnabledCategories;
		Settings->EnabledCategories.Reset();
		Spawner = MakeUnique<FMapTestSpawner>(TEXT("/Game/Tests/AI"), TEXT("MoveTo"));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]()
		{
			UWorld& World = Spawner->GetWorld();
			Subsystem = UE::GameplayDebugger::Test::FScriptedSubsystem(World.GetSubsystem<UGameplayDebuggerSubsystem>());
			ASSERT_THAT(IsTrue(Subsystem.IsValid()));
			UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
			ASSERT_THAT(IsNotNull(NavSys));
			FNavLocation OnNavmesh;
			ASSERT_THAT(IsTrue(NavSys->GetRandomPoint(OnNavmesh)));
			constexpr double SpawnHeight = 50.;
			Pawn = &Spawner->SpawnActorAt<ADefaultPawn>(OnNavmesh.Location + FVector(0., 0., SpawnHeight), FRotator::ZeroRotator);
		});
	}

	TArray<FGameplayDebuggerCategorySnapshot> Snapshot() const
	{
		return Subsystem.GetCategorySnapshots({ NavmeshCategory });
	}

	TEST_METHOD(Navmesh_StateAndActionsByName)
	{
		using namespace UE::GameplayDebugger::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendCategoryInput(NavmeshCategory, TEXT("Cycle NavData")), TEXT("not active"))));
			Subsystem.SetGameplayDebuggerActive(true);
			ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendCategoryInput(NavmeshCategory, TEXT("Cycle NavData")), TEXT("is disabled"))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetCategoryEnabled(NavmeshCategory, true))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetDebugActor(Pawn))));

			TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Snapshot();
			ASSERT_THAT(AreEqual(1, Snapshots.Num()));
			for (const TCHAR* Name : { TEXT("NavDataName"), TEXT("bCanCycleNavigationData"), TEXT("bCanChangeReference")
				, TEXT("bIsUsingPlayerActor"), TEXT("LockedReferenceLocation") })
			{
				ASSERT_THAT(IsNotNull(FindStateValue(Snapshots[0].State, Name), Name));
			}
			const FString NavDataBefore = StateValue(Snapshots, NavmeshCategory, TEXT("NavDataName"));
			ASSERT_THAT(IsFalse(NavDataBefore.IsEmpty()));
			ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, NavmeshCategory, TEXT("bCanChangeReference"))));
			ASSERT_THAT(AreEqual(FString(TEXT("false")), StateValue(Snapshots, NavmeshCategory, TEXT("bIsUsingPlayerActor"))));
			ASSERT_THAT(IsTrue(StateValue(Snapshots, NavmeshCategory, TEXT("LockedReferenceLocation")).IsEmpty()));
			const bool bCanCycle = StateValue(Snapshots, NavmeshCategory, TEXT("bCanCycleNavigationData")) == TEXT("true");

			// the handler's effect lands in the collect that follows it; with one navmesh the cycle is the category's own no-op
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(NavmeshCategory, TEXT("Cycle NavData")))));
			Snapshots = Snapshot();
			ASSERT_THAT(AreEqual(bCanCycle, NavDataBefore != StateValue(Snapshots, NavmeshCategory, TEXT("NavDataName"))));

			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(NavmeshCategory, TEXT("Lock Reference Location")))));
			ASSERT_THAT(AreEqual(Pawn->GetActorLocation().ToString(), StateValue(Snapshot(), NavmeshCategory, TEXT("LockedReferenceLocation"))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(NavmeshCategory, TEXT("Lock Reference Location")))));
			ASSERT_THAT(IsTrue(StateValue(Snapshot(), NavmeshCategory, TEXT("LockedReferenceLocation")).IsEmpty()));

			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(NavmeshCategory, TEXT("Cycle Actor Reference")))));
			ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshot(), NavmeshCategory, TEXT("bIsUsingPlayerActor"))));

			const TStrongObjectPtr<UAsyncFunctionResultVoid> Unknown = Subsystem.SendCategoryInput(NavmeshCategory, TEXT("Cycle Nothing"));
			ASSERT_THAT(IsTrue(IsErrorContaining(Unknown, TEXT("has no input handler 'Cycle Nothing'"))));
			ASSERT_THAT(IsTrue(Unknown->Error.Contains(TEXT("Cycle Actor Reference, Cycle NavData, Lock Reference Location"))));
		});
	}
};

TEST_CLASS(FGameplayDebuggerSubsystemEditorWorldCQTest, "System.AI.GameplayDebugger.Scripting.EditorWorld")
{
	TEST_METHOD(EditorWorld_WithoutEditorDebugger_RaisesNamingTheSetting)
	{
		UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		ASSERT_THAT(IsNotNull(EditorWorld));
		const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem(
			EditorWorld ? EditorWorld->GetSubsystem<UGameplayDebuggerSubsystem>() : nullptr);
		ASSERT_THAT(IsTrue(Subsystem.IsValid()));

		// the editor debugger exists only when the user setting was on as the world's player manager was created, whatever it is now
		if (Subsystem.IsAvailable())
		{
			TestRunner->AddInfo(TEXT("The editor world has a Gameplay Debugger in this session; the raise path is not reachable."));
			// the editor world's debugger has no player: extensions and the pick refuse
			const bool bWasActive = Subsystem.IsGameplayDebuggerActive();
			Subsystem.SetGameplayDebuggerActive(true);
			ON_SCOPE_EXIT
			{
				Subsystem.SetGameplayDebuggerActive(bWasActive);
			};
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD"))
				, TEXT("no player"))));
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Subsystem.PickDebugActor(), TEXT("needs a player"))));
			return;
		}
		const FString Error = UE::GameplayDebugger::Test::CaptureScriptError([Subsystem]() { Subsystem.GetCategories(); });
		ASSERT_THAT(IsTrue(Error.Contains(TEXT("Enable Gameplay Debugger In Editor"))));
	}
};

TEST_CLASS(FGameplayDebuggerInputHandlerNamingCQTest, "System.AI.GameplayDebugger.Scripting.InputHandlerNaming")
{
	TEST_METHOD(BindKeyPress_KeyNamedCollisionsBind_ExplicitCollisionFallsBackToKeyName)
	{
		using namespace UE::GameplayDebugger::Test;
		// these match the ensure's report for the explicit-name collision, which fires once per process and only with DO_ENSURE
		TestRunner->AddExpectedErrorPlain(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
		TestRunner->AddExpectedErrorPlain(TEXT(""), EAutomationExpectedErrorFlags::Exact, -1);
		TestRunner->AddExpectedErrorPlain(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
		TestRunner->AddExpectedErrorPlain(TEXT("input handler 'SharedName' is already bound on this addon")
			, EAutomationExpectedErrorFlags::Contains, -1);
		TestRunner->AddExpectedErrorPlain(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
		TestRunner->AddExpectedErrorPlain(TEXT("[Callstack]"), EAutomationExpectedErrorFlags::Contains, -1);
		TestRunner->AddExpectedErrorPlain(TEXT("stack for UAT"), EAutomationExpectedErrorFlags::Contains, -1);
		const TSharedRef<FInputHandlerNamingCategory> Category = MakeShared<FInputHandlerNamingCategory>();

		ASSERT_THAT(IsTrue(Category->PressId != INDEX_NONE && Category->ReleaseId != INDEX_NONE && Category->PressId != Category->ReleaseId));
		ASSERT_THAT(AreEqual(FName(TEXT("Seven")), Category->GetInputHandler(Category->PressId).Name));
		ASSERT_THAT(AreEqual(FName(TEXT("Seven")), Category->GetInputHandler(Category->ReleaseId).Name));
		ASSERT_THAT(IsTrue(Category->GetInputHandler(Category->ReleaseId).Modifier.bReleased));
		ASSERT_THAT(AreEqual(Category->PressId, Category->FindInputHandlerIdByName(TEXT("Seven"))));

		ASSERT_THAT(IsTrue(Category->FirstNamedId != INDEX_NONE && Category->SecondNamedId != INDEX_NONE));
		ASSERT_THAT(AreEqual(FInputHandlerNamingCategory::SharedName, Category->GetInputHandler(Category->FirstNamedId).Name));
		ASSERT_THAT(AreEqual(FName(TEXT("Nine")), Category->GetInputHandler(Category->SecondNamedId).Name));
		ASSERT_THAT(AreEqual(4, Category->GetNumInputHandlers()));
	}
};

#endif // WITH_AUTOMATION_TESTS

#if ENABLE_PIE_NETWORK_TEST

/** Client paths against a dedicated server: requests travel to the server and the snapshot waits for their echo. */
NETWORK_TEST_CLASS(FGameplayDebuggerSubsystemClientCQTest, "System.AI.GameplayDebugger.Scripting.Client")
{
	struct FState : public FBasePIENetworkComponentState
	{
		APawn* PawnA = nullptr;
		APawn* PawnB = nullptr;
		APawn* PawnC = nullptr;
		TStrongObjectPtr<UAsyncFunctionResultVoid> Activation;
		TStrongObjectPtr<UAsyncFunctionResultVoid> CategoryToggle;
		TStrongObjectPtr<UAsyncFunctionResultVoid> ActorRequestA;
		TStrongObjectPtr<UAsyncFunctionResultVoid> ActorRequestB;
		TStrongObjectPtr<UAsyncFunctionResultVoid> ActorRequestC;
		TStrongObjectPtr<UGameplayDebuggerTestListener> Listener;
		TStrongObjectPtr<UAsyncFunctionResultVoid> Input;
		TStrongObjectPtr<UAsyncFunctionResultObject> Pick;
		ADefaultPawn* Target = nullptr;
		FVector ClientViewLocation = FVector::ZeroVector;
		FVector ClientViewDirection = FVector::ForwardVector;
	};

	FPIENetworkComponent<FState> Network{ TestRunner, TestCommandBuilder, bInitializing };

	static UE::GameplayDebugger::Test::FScriptedSubsystem GetSubsystem(FState& State)
	{
		UGameplayDebuggerSubsystem* Subsystem = State.World ? State.World->GetSubsystem<UGameplayDebuggerSubsystem>() : nullptr;
		check(Subsystem);
		return UE::GameplayDebugger::Test::FScriptedSubsystem(Subsystem);
	}

	/** The client's own replicator, for driving the name-keyed input RPC directly. */
	static AGameplayDebuggerCategoryReplicator* FindLocalReplicator(FState& State)
	{
		for (AGameplayDebuggerCategoryReplicator* Replicator : TActorRange<AGameplayDebuggerCategoryReplicator>(State.World))
		{
			if (Replicator->IsLocal())
			{
				return Replicator;
			}
		}
		return nullptr;
	}

	/** On the server, the replicator of the remote client's player. */
	static AGameplayDebuggerCategoryReplicator* FindRemoteReplicator(FState& State)
	{
		for (AGameplayDebuggerCategoryReplicator* Replicator : TActorRange<AGameplayDebuggerCategoryReplicator>(State.World))
		{
			if (Replicator->GetReplicationOwner() && !Replicator->GetReplicationOwner()->IsLocalController())
			{
				return Replicator;
			}
		}
		return nullptr;
	}

	static const FGameplayDebuggerCategoryInputAck* FindAck(FState& State, const uint16 Serial)
	{
		const AGameplayDebuggerCategoryReplicator* Replicator = FindLocalReplicator(State);
		return Replicator ? Replicator->GetCategoryInputAcks().FindByPredicate(
			[Serial](const FGameplayDebuggerCategoryInputAck& Ack) { return Ack.Serial == Serial; }) : nullptr;
	}

	/** Activates, enables the test category and selects PawnA, waiting for each to replicate back. */
	void ActivateWithTestCategoryAndPawnA()
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(State.Activation)));
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.CategoryToggle = Subsystem.SetCategoryEnabled(CategoryName, true);
				State.ActorRequestA = Subsystem.SetDebugActor(State.PawnA);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.CategoryToggle->bIsComplete && State.ActorRequestA->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(State.CategoryToggle)));
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(State.ActorRequestA)));
			})
			.UntilClient(0, [](FState& State)
			{
				return FindSettledSnapshot(GetSubsystem(State).GetCategorySnapshots({ CategoryName }), State.PawnA->GetName()) != nullptr;
			});
	}

	/** The user's remembered categories while a test writes them; restored after the test whether or not it passed. */
	TOptional<TSet<FName>> SavedRemembered;

	/** Set by a test that unregisters the test category, which BEFORE_ALL registers once for every test; re-registered after the test. */
	bool bTestCategoryUnregistered = false;

	BEFORE_ALL()
	{
		UE::GameplayDebugger::Test::RegisterTestCategory();
	}

	AFTER_ALL()
	{
		UE::GameplayDebugger::Test::UnregisterTestCategory();
	}

	AFTER_EACH()
	{
		if (SavedRemembered.IsSet())
		{
			UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
			Settings->EnabledCategories = MoveTemp(SavedRemembered.GetValue());
			Settings->SaveConfig();
			SavedRemembered.Reset();
		}
		if (bTestCategoryUnregistered)
		{
			UE::GameplayDebugger::Test::RegisterTestCategory();
			bTestCategoryUnregistered = false;
		}
	}

	BEFORE_EACH()
	{
		FNetworkComponentBuilder<FState>()
			.WithClients(1)
			.AsDedicatedServer()
			.WithGameInstanceClass(UGameInstance::StaticClass())
			.WithGameMode(AGameModeBase::StaticClass())
			.Build(Network);
		Network.SpawnAndReplicate<APawn, &FState::PawnA>()
			.SpawnAndReplicate<APawn, &FState::PawnB>()
			.SpawnAndReplicate<APawn, &FState::PawnC>()
			.UntilClient(0, [](FState& State)
			{
				// the client's debugger replicator arrives after the connection
				return UE::GameplayDebugger::Test::CaptureScriptError([&State]() { GetSubsystem(State).GetCategories(); }).IsEmpty();
			});
	}

	TEST_METHOD(DedicatedServer_HasNoLocalDebugger_Raises)
	{
		Network.ThenServer([this](FState& State)
		{
			ASSERT_THAT(IsFalse(GetSubsystem(State).IsAvailable()));
			const FString Error = UE::GameplayDebugger::Test::CaptureScriptError([&State]() { GetSubsystem(State).GetCategories(); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("no local player"))));
			const TStrongObjectPtr<UAsyncFunctionResultVoid> Result = GetSubsystem(State).SetGameplayDebuggerActive(true);
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Result, TEXT("no local player"))));
		});
	}

	TEST_METHOD(Client_Activation_PendingUntilReplicated_ThenCategoryToggle)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				// the server replicates category flags only while the tool is on
				ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SetCategoryEnabled(CategoryName, true)
					, TEXT("Activate the Gameplay Debugger first"))));
				State.Activation = Subsystem.SetGameplayDebuggerActive(true);
				ASSERT_THAT(IsTrue(State.Activation.IsValid()));
				ASSERT_THAT(IsFalse(State.Activation->bIsComplete));
				ASSERT_THAT(IsTrue(Subsystem.IsGameplayDebuggerActive()));
				ASSERT_THAT(IsFalse(Subsystem.GetState().bIsEnabled));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				ASSERT_THAT(IsTrue(State.Activation->Error.IsEmpty()));
				ASSERT_THAT(IsTrue(Subsystem.GetState().bIsEnabled));
				State.CategoryToggle = Subsystem.SetCategoryEnabled(CategoryName, true);
				ASSERT_THAT(IsFalse(State.CategoryToggle->bIsComplete));
				ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SetCategoryEnabled(CategoryName, false), TEXT("has not been confirmed"))));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.CategoryToggle->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.CategoryToggle->Error.IsEmpty()));
				const TArray<FGameplayDebuggerCategoryState> Categories = GetSubsystem(State).GetCategories();
				const FGameplayDebuggerCategoryState* TestState = FindTestCategoryState(Categories);
				ASSERT_THAT(IsNotNull(TestState));
				ASSERT_THAT(IsTrue(TestState->bEnabled));
			});
	}

	TEST_METHOD(Client_CategoryChange_FailsWhenDeactivatedBeforeConfirmed)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.CategoryToggle = Subsystem.SetCategoryEnabled(CategoryName, true);
				ASSERT_THAT(IsFalse(State.CategoryToggle->bIsComplete));
				// the deactivation is confirmed first, since the server replicates category flags only while the tool is on
				State.Activation = Subsystem.SetGameplayDebuggerActive(false);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.CategoryToggle->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(IsErrorContaining(State.CategoryToggle, TEXT("deactivated before the server confirmed"))));
			});
	}

	TEST_METHOD(Client_ActorRequest_CompletesOnEcho_SupersededByTheNext)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.ActorRequestA = Subsystem.SetDebugActor(State.PawnA);
				ASSERT_THAT(IsFalse(State.ActorRequestA->bIsComplete));
				State.ActorRequestB = Subsystem.SetDebugActor(State.PawnB);
				ASSERT_THAT(IsTrue(IsErrorContaining(State.ActorRequestA, TEXT("superseded"))));
				ASSERT_THAT(IsFalse(State.ActorRequestB->bIsComplete));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.ActorRequestB->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.ActorRequestB->Error.IsEmpty()));
				ASSERT_THAT(AreEqual(static_cast<AActor*>(State.PawnB), GetSubsystem(State).GetDebugActor()));
			});
	}

	TEST_METHOD(Client_ListenerSelectingFromASupersededResult_LandsAfterTheSupersedingCall)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.ActorRequestA = Subsystem.SetDebugActor(State.PawnA);
				// the listener re-enters the subsystem from inside A's completion
				State.Listener = TStrongObjectPtr<UGameplayDebuggerTestListener>(NewObject<UGameplayDebuggerTestListener>());
				State.Listener->Callback = [&State, Subsystem](UAsyncFunctionResult&)
				{
					State.ActorRequestC = Subsystem.SetDebugActor(State.PawnC);
				};
				State.ActorRequestA->OnCompleted.AddDynamic(State.Listener.Get(), &UGameplayDebuggerTestListener::OnCompleted);

				State.ActorRequestB = Subsystem.SetDebugActor(State.PawnB);
				ASSERT_THAT(IsTrue(IsErrorContaining(State.ActorRequestA, TEXT("superseded"))));
				// C was issued during B's call and so is the later selection: it supersedes B and is the one still pending
				ASSERT_THAT(IsTrue(State.ActorRequestC.IsValid()));
				ASSERT_THAT(IsTrue(IsErrorContaining(State.ActorRequestB, TEXT("superseded"))));
				ASSERT_THAT(IsFalse(State.ActorRequestC->bIsComplete));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.ActorRequestC->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.ActorRequestC->Error.IsEmpty()));
				ASSERT_THAT(AreEqual(static_cast<AActor*>(State.PawnC), GetSubsystem(State).GetDebugActor()));
			});
	}

	TEST_METHOD(Client_RememberedCategory_SavedOnConfirmation_NotOnFailure)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				// the saved set is the user's; the test starts from one without the category and AFTER_EACH puts the user's back
				UGameplayDebuggerRuntimeSettings* Settings = GetMutableDefault<UGameplayDebuggerRuntimeSettings>();
				SavedRemembered = Settings->EnabledCategories;
				Settings->EnabledCategories.Remove(CategoryName);
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.CategoryToggle = Subsystem.SetCategoryEnabled(CategoryName, true, /*bRemember*/ true);
				ASSERT_THAT(IsFalse(State.CategoryToggle->bIsComplete));
				ASSERT_THAT(IsFalse(Subsystem.GetRememberedCategories().Contains(CategoryName)));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.CategoryToggle->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				ASSERT_THAT(IsTrue(State.CategoryToggle->Error.IsEmpty()));
				ASSERT_THAT(IsTrue(Subsystem.GetRememberedCategories().Contains(CategoryName)));

				// a change the server never confirms leaves the remembered set alone
				State.CategoryToggle = Subsystem.SetCategoryEnabled(CategoryName, false, /*bRemember*/ true);
				State.Activation = Subsystem.SetGameplayDebuggerActive(false);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.CategoryToggle->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(IsErrorContaining(State.CategoryToggle, TEXT("deactivated before the server confirmed"))));
				ASSERT_THAT(IsTrue(GetSubsystem(State).GetRememberedCategories().Contains(CategoryName)));
			});
	}

	TEST_METHOD(ToolDispatch_SkipsTheDedicatedServer_ResolvesToTheClient)
	{
		Network.ThenClient(0, [this](FState& State)
		{
			UGameplayDebuggerSubsystem* ClientSubsystem = State.World->GetSubsystem<UGameplayDebuggerSubsystem>();
			ASSERT_THAT(IsNotNull(ClientSubsystem));
			// the editor toolset forwards every tool to the subsystem of the first game or PIE world with a local player
			ASSERT_THAT(AreEqual(ClientSubsystem, UGameplayDebuggerToolset::ResolveSubsystem()));
		});
	}

	TEST_METHOD(Client_SelectAndEnable_SnapshotSettlesOnReplicatedData)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.Activation = Subsystem.SetGameplayDebuggerActive(true);
				State.ActorRequestA = Subsystem.SetDebugActor(State.PawnA);
			})
			// a client can change categories only once the server has turned the tool on for it
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				State.CategoryToggle = GetSubsystem(State).SetCategoryEnabled(CategoryName, true);
			})
			.UntilClient(0, [](FState& State)
			{
				const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem = GetSubsystem(State);
				const TArray<FGameplayDebuggerCategoryState> Categories = Subsystem.GetCategories();
				const FGameplayDebuggerCategoryState* TestState = FindTestCategoryState(Categories);
				return TestState && TestState->bEnabled && State.CategoryToggle->bIsComplete && State.ActorRequestA->bIsComplete
					&& FindSettledSnapshot(Subsystem.GetCategorySnapshots({ CategoryName }), State.PawnA->GetName()) != nullptr;
			})
			.ThenClient(0, [this](FState& State)
			{
				const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem = GetSubsystem(State);
				ASSERT_THAT(AreEqual(static_cast<AActor*>(State.PawnA), Subsystem.GetDebugActor()));
				const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ CategoryName });
				const FGameplayDebuggerCategorySnapshot* Snapshot = FindSnapshot(Snapshots, CategoryName);
				ASSERT_THAT(IsNotNull(Snapshot));
				ASSERT_THAT(IsTrue(HasLine(*Snapshot, FString::Printf(TEXT("Collected for: %s"), *State.PawnA->GetName()))));
				ASSERT_THAT(AreEqual(1, Snapshot->Shapes.Num()));
			});
	}

	TEST_METHOD(Client_ActorChange_PendingUntilEchoedThenSettles)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.Activation = Subsystem.SetGameplayDebuggerActive(true);
				State.ActorRequestA = Subsystem.SetDebugActor(State.PawnA);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				State.CategoryToggle = GetSubsystem(State).SetCategoryEnabled(CategoryName, true);
			})
			// a snapshot of the category raises until its enable has replicated
			.UntilClient(0, [](FState& State)
			{
				return State.CategoryToggle->bIsComplete
					&& FindSettledSnapshot(GetSubsystem(State).GetCategorySnapshots({ CategoryName }), State.PawnA->GetName()) != nullptr;
			})
			.ThenClient(0, [this](FState& State)
			{
				const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.ActorRequestB = Subsystem.SetDebugActor(State.PawnB);
				ASSERT_THAT(IsFalse(State.ActorRequestB->bIsComplete));
				const TArray<FGameplayDebuggerCategorySnapshot> SameTick = Subsystem.GetCategorySnapshots({ CategoryName });
				ASSERT_THAT(AreEqual(1, SameTick.Num()));
				ASSERT_THAT(IsTrue(SameTick[0].bDataPending));
			})
			// the constant data pack only gets its sync counter refreshed, so settling also proves the header-only update arrived
			.UntilClient(0, [](FState& State)
			{
				return FindSettledSnapshot(GetSubsystem(State).GetCategorySnapshots({ CategoryName }), State.PawnB->GetName()) != nullptr;
			});
	}

	TEST_METHOD(Client_PickDebugActor_CompletesWithThePawnOnEcho_RefusalsLeaveTheSelection)
	{
		using namespace UE::GameplayDebugger::Test;
		constexpr double PickDistance = 500.;
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
				APlayerController* PC = State.World->GetFirstPlayerController();
				ASSERT_THAT(IsNotNull(PC));
				FRotator ViewRotation;
				PC->GetPlayerViewPoint(State.ClientViewLocation, ViewRotation);
				State.ClientViewDirection = ViewRotation.Vector();
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				// a pending selection refuses the pick
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.ActorRequestA = Subsystem.SetDebugActor(State.PawnA);
				ASSERT_THAT(IsFalse(State.ActorRequestA->bIsComplete));
				ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.PickDebugActor(), TEXT("not been confirmed"))));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.ActorRequestA->bIsComplete;
			})
			// the fixture's rootless pawns sit at the origin, which is also the client's view location and so counts as in view;
			// hidden pawns are skipped
			.ThenServer([](FState& State)
			{
				State.PawnA->SetActorHiddenInGame(true);
				State.PawnB->SetActorHiddenInGame(true);
				State.PawnC->SetActorHiddenInGame(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.PawnA->IsHidden() && State.PawnB->IsHidden() && State.PawnC->IsHidden();
			})
			.ThenClient(0, [this, PickDistance](FState& State)
			{
				// a client-only pawn in view is refused before anything is sent, so the server keeps PawnA
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				ASSERT_THAT(AreEqual(static_cast<AActor*>(State.PawnA), Subsystem.GetDebugActor()));
				const int16 CounterBefore = Subsystem.GetState().DebugActorSyncCounter;
				ADefaultPawn* LocalPawn = State.World->SpawnActor<ADefaultPawn>(State.ClientViewLocation + State.ClientViewDirection * PickDistance
					, FRotator::ZeroRotator);
				ASSERT_THAT(IsNotNull(LocalPawn));
				ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.PickDebugActor(), TEXT("exists only on this client"))));
				LocalPawn->Destroy();
				ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.PickDebugActor(), TEXT("No pawn in view"))));
				ASSERT_THAT(AreEqual(static_cast<AActor*>(State.PawnA), Subsystem.GetDebugActor()));
				ASSERT_THAT(AreEqual(CounterBefore, Subsystem.GetState().DebugActorSyncCounter));
			})
			// a replicated pawn spawns in front of the client's player on the server
			// each side has its own State, so the client's view is taken from its player controller here and the client finds the proxy by distance
			.ThenServer([this, PickDistance](FState& State)
			{
				APlayerController* RemotePC = UE::GameplayDebugger::Test::FindRemotePlayerController(*State.World);
				ASSERT_THAT(IsNotNull(RemotePC));
				FVector RemoteViewLocation;
				FRotator RemoteViewRotation;
				RemotePC->GetPlayerViewPoint(RemoteViewLocation, RemoteViewRotation);
				State.Target = State.World->SpawnActor<ADefaultPawn>(RemoteViewLocation + RemoteViewRotation.Vector() * PickDistance
					, FRotator::ZeroRotator);
				ASSERT_THAT(IsNotNull(State.Target));
			})
			.UntilClient(0, [PickDistance](FState& State)
			{
				for (ADefaultPawn* Pawn : TActorRange<ADefaultPawn>(State.World))
				{
					if (Pawn->GetLocalRole() == ROLE_SimulatedProxy
						&& FVector::Dist(Pawn->GetActorLocation(), State.ClientViewLocation) < PickDistance * 2.)
					{
						State.Target = Pawn;
						return true;
					}
				}
				return false;
			})
			.ThenClient(0, [this](FState& State)
			{
				State.Pick = GetSubsystem(State).PickDebugActor();
				ASSERT_THAT(IsTrue(State.Pick.IsValid()));
				ASSERT_THAT(IsFalse(State.Pick->bIsComplete));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Pick->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.Pick->Error.IsEmpty()));
				ASSERT_THAT(AreEqual(static_cast<UObject*>(State.Target), State.Pick->Value.Get()));
				ASSERT_THAT(AreEqual(static_cast<AActor*>(State.Target), GetSubsystem(State).GetDebugActor()));
			});
	}

	TEST_METHOD(Client_SendCategoryInput_ReplicatedHandlerCompletesWithTheServersData_LocalRunsInPlace)
	{
		using namespace UE::GameplayDebugger::Test;
		ActivateWithTestCategoryAndPawnA();
		Network
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.Input = Subsystem.SendCategoryInput(CategoryName, TEXT("ReplicatedHandler"));
				ASSERT_THAT(IsFalse(State.Input->bIsComplete));
				ASSERT_THAT(IsTrue(IsErrorContaining(Subsystem.SendCategoryInput(CategoryName, TEXT("ReplicatedHandler"))
					, TEXT("not been answered"))));
				// a Local handler runs here whatever is in flight
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(CategoryName, TEXT("LocalHandler")))));
				ASSERT_THAT(AreEqual(FString(TEXT("1"))
					, StateValue(Subsystem.GetCategorySnapshots({ CategoryName }), CategoryName, TEXT("LocalHandlerRuns"))));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.Input->Error.IsEmpty()));
				// the server's run is in the pack the completion waited for, and the big pack's transfer was a multi-packet one
				const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = GetSubsystem(State).GetCategorySnapshots({ CategoryName });
				ASSERT_THAT(AreEqual(1, Snapshots.Num()));
				ASSERT_THAT(IsFalse(Snapshots[0].bDataPending));
				ASSERT_THAT(AreEqual(FString(TEXT("1")), StateValue(Snapshots, CategoryName, TEXT("HandlerRuns"))));
				ASSERT_THAT(AreEqual(3, Snapshots[0].DataPacks.Num()));
				ASSERT_THAT(IsTrue(Snapshots[0].DataPacks[2].DataSize > FGameplayDebuggerDataPack::PacketSize));
			});
	}

	TEST_METHOD(Client_SendCategoryInput_CompletesWhileAMultiPacketPackChurns)
	{
		using namespace UE::GameplayDebugger::Test;
		ActivateWithTestCategoryAndPawnA();
		Network
			// from this handler's collect on, every collect re-arms the big pack, so the input completes only if the ack is sent between collects
			.ThenClient(0, [this](FState& State)
			{
				State.Input = GetSubsystem(State).SendCategoryInput(CategoryName, TEXT("ChurnBigPack"));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete;
			})
			// a second input while the pack churns; the test shows it completes, not which flush answered it
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.Input->Error.IsEmpty()));
				State.Input = GetSubsystem(State).SendCategoryInput(CategoryName, TEXT("ReplicatedHandler"));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.Input->Error.IsEmpty()));
				// the handler's effect travels in the single-packet actor pack, which the handler's own collect sends
				ASSERT_THAT(AreEqual(FString(TEXT("2"))
					, StateValue(GetSubsystem(State).GetCategorySnapshots({ CategoryName }), CategoryName, TEXT("HandlerRuns"))));
			});
	}

	TEST_METHOD(Client_SendCategoryInput_DeactivatedWhileItsAckWaitsOnATransfer_FailsAsTurnedOffAfterRun)
	{
		using namespace UE::GameplayDebugger::Test;
		ActivateWithTestCategoryAndPawnA();
		Network
			// the handler's collect re-arms the multi-packet pack, so its ack is still held when the deactivation reaches the server
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				State.Input = Subsystem.SendCategoryInput(CategoryName, TEXT("ChurnBigPack"));
				ASSERT_THAT(IsFalse(State.Input->bIsComplete));
				State.Activation = Subsystem.SetGameplayDebuggerActive(false);
				ASSERT_THAT(IsFalse(State.Activation->bIsComplete));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete && State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(IsErrorContaining(State.Input, TEXT("turned off before its effect was sent"))));
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(State.Activation)));
				ASSERT_THAT(IsFalse(GetSubsystem(State).GetState().bIsEnabled));
			});
	}

	TEST_METHOD(Client_SendCategoryInput_UnregisteredWhileItsAckWaitsOnATransfer_FailsOnTheClient_ServerAcksRemovedAfterRun)
	{
		using namespace UE::GameplayDebugger::Test;
		ActivateWithTestCategoryAndPawnA();
		Network
			// the handler's collect re-arms the multi-packet pack, so its ack is still held when the category goes away
			.ThenClient(0, [this](FState& State)
			{
				State.Input = GetSubsystem(State).SendCategoryInput(CategoryName, TEXT("ChurnBigPack"));
				ASSERT_THAT(IsFalse(State.Input->bIsComplete));
			})
			.UntilServer([](FState& State)
			{
				const AGameplayDebuggerCategoryReplicator* Replicator = FindRemoteReplicator(State);
				const int32 CategoryId = Replicator ? Replicator->FindCategoryIdByName(CategoryName) : INDEX_NONE;
				if (CategoryId == INDEX_NONE)
				{
					return false;
				}
				TArray<FGameplayDebuggerStateValue> Values;
				Replicator->GetCategory(CategoryId)->DescribeState(Values);
				const FGameplayDebuggerStateValue* ServerRuns = FindStateValue(Values, TEXT("LocalHandlerRuns"));
				return ServerRuns && ServerRuns->Value == TEXT("1");
			})
			// one registry serves every world of the process, so the client's replicator loses the category in this step too
			.ThenServer([this](FState& State)
			{
				IGameplayDebugger& GameplayDebugger = IGameplayDebugger::Get();
				GameplayDebugger.UnregisterCategory(CategoryName);
				bTestCategoryUnregistered = true;
				GameplayDebugger.NotifyCategoriesChanged();
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete;
			})
			// the client's poll runs before the server's next tick flushes the ack, so its own registry check settles the request
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(IsErrorContaining(State.Input, TEXT("is no longer registered"))));
				ASSERT_THAT(IsTrue(State.Input->Error.Contains(CategoryName.ToString())));
			})
			.UntilClient(0, [](FState& State)
			{
				const AGameplayDebuggerCategoryReplicator* Replicator = FindLocalReplicator(State);
				return Replicator && Replicator->GetCategoryInputAcks().ContainsByPredicate([](const FGameplayDebuggerCategoryInputAck& Ack)
				{
					return Ack.Result == EGameplayDebuggerInputAck::CategoryRemovedAfterRun;
				});
			});
	}

	TEST_METHOD(Replicator_InputByName_ServerAcksUnknownAndLocalHandlers)
	{
		using namespace UE::GameplayDebugger::Test;
		constexpr uint16 UnknownSerial = 701;
		constexpr uint16 LocalSerial = 702;
		ActivateWithTestCategoryAndPawnA();
		Network
			.ThenClient(0, [this](FState& State)
			{
				AGameplayDebuggerCategoryReplicator* Replicator = FindLocalReplicator(State);
				ASSERT_THAT(IsNotNull(Replicator));
				Replicator->SendCategoryInputEventByName(CategoryName, TEXT("NoSuchHandler"), UnknownSerial);
				Replicator->SendCategoryInputEventByName(CategoryName, TEXT("LocalHandler"), LocalSerial);
			})
			.UntilClient(0, [](FState& State)
			{
				return FindAck(State, UnknownSerial) && FindAck(State, LocalSerial);
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(AreEqual(static_cast<uint8>(EGameplayDebuggerInputAck::UnknownHandler)
					, static_cast<uint8>(FindAck(State, UnknownSerial)->Result)));
				ASSERT_THAT(AreEqual(static_cast<uint8>(EGameplayDebuggerInputAck::LocalHandler)
					, static_cast<uint8>(FindAck(State, LocalSerial)->Result)));
				FindLocalReplicator(State)->ConsumeCategoryInputAck(UnknownSerial);
				ASSERT_THAT(IsNull(FindAck(State, UnknownSerial)));
				ASSERT_THAT(IsNotNull(FindAck(State, LocalSerial)));
			});
	}

	TEST_METHOD(Replicator_InputByName_WhileTheServersToolIsOff_IsAckedToolDisabled)
	{
		using namespace UE::GameplayDebugger::Test;
		constexpr uint16 Serial = 703;
		ActivateWithTestCategoryAndPawnA();
		Network
			// the server turns the client's debugger off itself, so the client's own refusal does not run first
			.ThenServer([this](FState& State)
			{
				AGameplayDebuggerCategoryReplicator* Remote = nullptr;
				for (AGameplayDebuggerCategoryReplicator* Replicator : TActorRange<AGameplayDebuggerCategoryReplicator>(State.World))
				{
					if (Replicator->GetReplicationOwner() && !Replicator->GetReplicationOwner()->IsLocalController())
					{
						Remote = Replicator;
					}
				}
				ASSERT_THAT(IsNotNull(Remote));
				Remote->SetEnabled(false);
			})
			.UntilClient(0, [](FState& State)
			{
				return !GetSubsystem(State).GetState().bIsEnabled;
			})
			.ThenClient(0, [this](FState& State)
			{
				AGameplayDebuggerCategoryReplicator* Replicator = FindLocalReplicator(State);
				ASSERT_THAT(IsNotNull(Replicator));
				Replicator->SendCategoryInputEventByName(CategoryName, TEXT("ReplicatedHandler"), Serial);
			})
			.UntilClient(0, [](FState& State)
			{
				return FindAck(State, Serial) != nullptr;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(AreEqual(static_cast<uint8>(EGameplayDebuggerInputAck::ToolDisabled)
					, static_cast<uint8>(FindAck(State, Serial)->Result)));
			});
	}

	TEST_METHOD(Client_SendExtensionInput_LocalHandlerCompletesInTheCall)
	{
		using namespace UE::GameplayDebugger::Test;
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				const TArray<FGameplayDebuggerExtensionDescription> Before = Subsystem.GetExtensions();
				const FGameplayDebuggerExtensionDescription* HUDBefore = FindExtension(Before, TEXT("GameHUD"));
				ASSERT_THAT(IsNotNull(HUDBefore));
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD")))));
				const TArray<FGameplayDebuggerExtensionDescription> After = Subsystem.GetExtensions();
				const FGameplayDebuggerExtensionDescription* HUDAfter = FindExtension(After, TEXT("GameHUD"));
				ASSERT_THAT(IsNotNull(HUDAfter));
				ASSERT_THAT(AreEqual(!HUDBefore->bActive, HUDAfter->bActive));
				Subsystem.SendExtensionInput(TEXT("GameHUD"), TEXT("ToggleHUD"));
			});
	}

	TEST_METHOD(Client_SpectatorCamera_ResolvesTheDebuggerOfTheOriginalController)
	{
		using namespace UE::GameplayDebugger::Test;
		// Enhanced Input reports the debug camera's input mode switch on a PIE client that has no player input, as the Spectator key does
		TestRunner->AddExpectedErrorPlain(TEXT("Null player input"), EAutomationExpectedErrorFlags::Contains, -1);
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Activation = GetSubsystem(State).SetGameplayDebuggerActive(true);
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Activation->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(State.Activation)));
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendExtensionInput(TEXT("Spectator"), TEXT("Toggle")))));
				ON_SCOPE_EXIT
				{
					if (Cast<ADebugCameraController>(GEngine->GetFirstLocalPlayerController(State.World)))
					{
						Subsystem.SendExtensionInput(TEXT("Spectator"), TEXT("Toggle"));
					}
				};
				// the local player now drives the debug camera, which a default-player call reaches first
				ASSERT_THAT(IsNotNull(Cast<ADebugCameraController>(GEngine->GetFirstLocalPlayerController(State.World))));
				ASSERT_THAT(IsTrue(CaptureScriptError([&Subsystem]() { Subsystem.GetCategories(); }).IsEmpty()));
				ASSERT_THAT(IsTrue(Subsystem.GetState().bIsEnabled));
			});
	}

	TEST_METHOD(Client_ToggleWhilePreviousInFlight_ErrorResult)
	{
		Network.ThenClient(0, [this](FState& State)
		{
			const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem = GetSubsystem(State);
			State.Activation = Subsystem.SetGameplayDebuggerActive(true);
			const TStrongObjectPtr<UAsyncFunctionResultVoid> Second = Subsystem.SetGameplayDebuggerActive(false);
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Second, TEXT("has not been confirmed"))));
			ASSERT_THAT(IsTrue(Subsystem.IsGameplayDebuggerActive()));
		});
	}

	TEST_METHOD(Client_ClientOnlyActor_ErrorResult)
	{
		Network.ThenClient(0, [this](FState& State)
		{
			const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem = GetSubsystem(State);
			State.Activation = Subsystem.SetGameplayDebuggerActive(true);
			FActorSpawnParameters Params;
			AActor* LocalActor = State.World->SpawnActor<AActor>(Params);
			ASSERT_THAT(IsNotNull(LocalActor));
			const TStrongObjectPtr<UAsyncFunctionResultVoid> Result = Subsystem.SetDebugActor(LocalActor);
			ASSERT_THAT(IsTrue(UE::GameplayDebugger::Test::IsErrorContaining(Result, TEXT("exists only on this client"))));
			LocalActor->Destroy();
		});
	}
};

/** Listen server: the host's own debugger collects locally, so a snapshot right after a change is current. */
NETWORK_TEST_CLASS(FGameplayDebuggerSubsystemListenServerCQTest, "System.AI.GameplayDebugger.Scripting.ListenServer")
{
	struct FState : public FBasePIENetworkComponentState
	{
		APawn* PawnA = nullptr;
	};

	FPIENetworkComponent<FState> Network{ TestRunner, TestCommandBuilder, bInitializing };

	BEFORE_ALL()
	{
		UE::GameplayDebugger::Test::RegisterTestCategory();
	}

	AFTER_ALL()
	{
		UE::GameplayDebugger::Test::UnregisterTestCategory();
	}

	BEFORE_EACH()
	{
		FNetworkComponentBuilder<FState>()
			.WithClients(1)
			.AsListenServer()
			.WithGameInstanceClass(UGameInstance::StaticClass())
			.WithGameMode(AGameModeBase::StaticClass())
			.Build(Network);
		Network.SpawnAndReplicate<APawn, &FState::PawnA>();
	}

	TEST_METHOD(Host_RemotePlayer_IsNotAvailable)
	{
		Network.ThenServer([this](FState& State)
		{
			const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem(State.World->GetSubsystem<UGameplayDebuggerSubsystem>());
			APlayerController* RemotePC = UE::GameplayDebugger::Test::FindRemotePlayerController(*State.World);
			ASSERT_THAT(IsNotNull(RemotePC));
			ASSERT_THAT(IsFalse(Subsystem.IsAvailable(RemotePC)));
			const FString Error = UE::GameplayDebugger::Test::CaptureScriptError([&Subsystem, RemotePC]() { Subsystem.GetState(RemotePC); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("not a local player"))));
		});
	}

	TEST_METHOD(Host_SelectAndEnable_SnapshotIsCurrent)
	{
		using namespace UE::GameplayDebugger::Test;
		Network.ThenServer([this](FState& State)
		{
			const UE::GameplayDebugger::Test::FScriptedSubsystem Subsystem(State.World->GetSubsystem<UGameplayDebuggerSubsystem>());
			ASSERT_THAT(IsTrue(Subsystem.IsValid()));
			Subsystem.SetGameplayDebuggerActive(true);
			Subsystem.SetCategoryEnabled(CategoryName, true);
			Subsystem.SetDebugActor(State.PawnA);
			ASSERT_THAT(IsNotNull(FindSettledSnapshot(Subsystem.GetCategorySnapshots({ CategoryName }), State.PawnA->GetName())));
		});
	}
};

#endif // ENABLE_PIE_NETWORK_TEST

#endif // WITH_GAMEPLAY_DEBUGGER_MENU
