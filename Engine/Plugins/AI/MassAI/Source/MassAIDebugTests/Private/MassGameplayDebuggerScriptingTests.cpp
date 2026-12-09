// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// required first for WITH_MASSGAMEPLAY_DEBUG
#include "MassCommonTypes.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU && WITH_MASSGAMEPLAY_DEBUG

#include "CQTest.h"
#include "Components/MapTestSpawner.h"
#include "Components/PIENetworkComponent.h"

#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "GameplayDebuggerCategoryReplicator.h"
#include "GameplayDebuggerPlayerManager.h"
#include "GameplayDebuggerScriptingTestProxy.h"
#include "GameplayDebuggerTypes.h"
#include "Mass/Debugger.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "Scripting/GameplayDebuggerScriptingTypes.h"
#include "Scripting/GameplayDebuggerSubsystem.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_AUTOMATION_TESTS

namespace UE::MassAIDebug::Test
{
	const FName MassCategory = TEXT("Mass");

	using UE::GameplayDebugger::Test::FScriptedSubsystem;
	using UE::GameplayDebugger::Test::HandlerNames;
	using UE::GameplayDebugger::Test::IsCompleteWithoutError;
	using UE::GameplayDebugger::Test::StateValue;

	/** The sixteen Mass handlers, in binding order. */
	TArray<FName> ExpectedHandlerNames()
	{
		return { TEXT("Archetypes"), TEXT("Shapes"), TEXT("AgentFragments"), TEXT("PickEntity"), TEXT("EntityDetails"), TEXT("NearEntityOverview")
			, TEXT("NearEntityAvoidance"), TEXT("NearEntityPath"), TEXT("EntityLookAt"), TEXT("CycleDescriptionVerbosity")
			, TEXT("DebugLocalEntityManager"), TEXT("SearchRangeUp"), TEXT("SearchRangeDown"), TEXT("TogglePickedActorAsViewer"), TEXT("DrawViewers")
			, TEXT("ClearActorViewers") };
	}

	const FGameplayDebuggerCategoryState* FindMassCategory(const TArray<FGameplayDebuggerCategoryState>& States)
	{
		return States.FindByPredicate([](const FGameplayDebuggerCategoryState& State) { return State.Name == MassCategory; });
	}

	bool HasLineEndingWith(const TArray<FGameplayDebuggerCategorySnapshot>& Snapshots, const TCHAR* Suffix)
	{
		const FGameplayDebuggerCategorySnapshot* Snapshot = Snapshots.FindByPredicate(
			[](const FGameplayDebuggerCategorySnapshot& Candidate) { return Candidate.Category == MassCategory; });
		return Snapshot && Snapshot->Lines.ContainsByPredicate([Suffix](const FString& Line) { return Line.EndsWith(Suffix); });
	}
} // namespace UE::MassAIDebug::Test

/** The Mass category from script on authority: handler names, state values, and inputs by name. */
TEST_CLASS(FMassGameplayDebuggerScriptingStandaloneCQTest, "System.AI.GameplayDebugger.Scripting.Mass.Standalone")
{
	TUniquePtr<FMapTestSpawner> Spawner;
	UE::MassAIDebug::Test::FScriptedSubsystem Subsystem;

	BEFORE_EACH()
	{
		Spawner = FMapTestSpawner::CreateFromTempLevel(TestCommandBuilder);
		ASSERT_THAT(IsNotNull(Spawner));
		Spawner->AddWaitUntilLoadedCommand(TestRunner);
		TestCommandBuilder.Do([this]()
		{
			Subsystem = UE::MassAIDebug::Test::FScriptedSubsystem(Spawner->GetWorld().GetSubsystem<UGameplayDebuggerSubsystem>());
			ASSERT_THAT(IsTrue(Subsystem.IsValid()));
		});
	}

	TEST_METHOD(Mass_ListsTheSixteenHandlerNames)
	{
		using namespace UE::MassAIDebug::Test;
		TestCommandBuilder.Do([this]()
		{
			const TArray<FGameplayDebuggerCategoryState> Categories = Subsystem.GetCategories();
			const FGameplayDebuggerCategoryState* Mass = FindMassCategory(Categories);
			ASSERT_THAT(IsNotNull(Mass));
			ASSERT_THAT(AreEqual(ExpectedHandlerNames(), HandlerNames(Mass->InputHandlers)));
		});
	}

	TEST_METHOD(Mass_StateFollowsTheInputs_LegendReadsThePack)
	{
		using namespace UE::MassAIDebug::Test;
		TestCommandBuilder.Do([this]()
		{
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetGameplayDebuggerActive(true))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SetCategoryEnabled(MassCategory, true))));

			TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ MassCategory });
			for (const TCHAR* Name : { TEXT("Archetypes"), TEXT("Shapes"), TEXT("AgentFragments"), TEXT("EntityDetails"), TEXT("NearEntityOverview")
				, TEXT("NearEntityAvoidance"), TEXT("NearEntityPath"), TEXT("EntityLookAt"), TEXT("DrawViewers") })
			{
				const FString Value = StateValue(Snapshots, MassCategory, Name);
				ASSERT_THAT(IsTrue(Value == TEXT("true") || Value == TEXT("false"), Name));
			}
			ASSERT_THAT(AreEqual(FString(TEXT("false")), StateValue(Snapshots, MassCategory, TEXT("Archetypes"))));
			ASSERT_THAT(AreEqual(FString(TEXT("Minimal")), StateValue(Snapshots, MassCategory, TEXT("DescriptionVerbosity"))));
			ASSERT_THAT(AreEqual(FString(TEXT("25000")), StateValue(Snapshots, MassCategory, TEXT("SearchRange"))));
			ASSERT_THAT(IsTrue(StateValue(Snapshots, MassCategory, TEXT("CachedEntity")).IsEmpty()));
			ASSERT_THAT(AreEqual(FString(TEXT("false")), StateValue(Snapshots, MassCategory, TEXT("DebugLocalEntityManager"))));
			ASSERT_THAT(IsTrue(HasLineEndingWith(Snapshots, TEXT("Show Archetypes"))));

			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("Archetypes")))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("SearchRangeUp")))));
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("CycleDescriptionVerbosity")))));
			Snapshots = Subsystem.GetCategorySnapshots({ MassCategory });
			ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, MassCategory, TEXT("Archetypes"))));
			ASSERT_THAT(AreEqual(FString(TEXT("50000")), StateValue(Snapshots, MassCategory, TEXT("SearchRange"))));
			ASSERT_THAT(AreEqual(FString(TEXT("Full")), StateValue(Snapshots, MassCategory, TEXT("DescriptionVerbosity"))));
			ASSERT_THAT(IsTrue(HasLineEndingWith(Snapshots, TEXT("Hide Archetypes"))));

			// the Local/Remote switch has no remote side here: accepted and without effect, as the category's key is
			ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("DebugLocalEntityManager")))));
			ASSERT_THAT(AreEqual(FString(TEXT("false"))
				, StateValue(Subsystem.GetCategorySnapshots({ MassCategory }), MassCategory, TEXT("DebugLocalEntityManager"))));
		});
	}
};

#if ENABLE_PIE_NETWORK_TEST

/**
 * The Mass category from a client.
 * A Replicated input completes with the authority's state, and a Local one acts here.
 */
NETWORK_TEST_CLASS(FMassGameplayDebuggerScriptingClientCQTest, "System.AI.GameplayDebugger.Scripting.Mass.Client")
{
	struct FState : public FBasePIENetworkComponentState
	{
		TStrongObjectPtr<UAsyncFunctionResultVoid> Activation;
		TStrongObjectPtr<UAsyncFunctionResultVoid> CategoryToggle;
		TStrongObjectPtr<UAsyncFunctionResultVoid> Input;
		FName ServerDebugActorName;
		int16 ServerDebugActorCounter = 0;
	};

	FPIENetworkComponent<FState> Network{ TestRunner, TestCommandBuilder, bInitializing };

	static UE::MassAIDebug::Test::FScriptedSubsystem GetSubsystem(FState& State)
	{
		UGameplayDebuggerSubsystem* Subsystem = State.World ? State.World->GetSubsystem<UGameplayDebuggerSubsystem>() : nullptr;
		check(Subsystem);
		return UE::MassAIDebug::Test::FScriptedSubsystem(Subsystem);
	}

	/** The world's only replicator: on the server the single client's, on the client its own. */
	static const AGameplayDebuggerCategoryReplicator* FindReplicator(FState& State)
	{
		TActorIterator<AGameplayDebuggerCategoryReplicator> It(State.World);
		return It ? *It : nullptr;
	}

	/** Activates the debugger on client 0 and enables the Mass category, until the authority's first pack is applied. */
	void ActivateMassCategoryOnClient()
	{
		using namespace UE::MassAIDebug::Test;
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
				State.CategoryToggle = GetSubsystem(State).SetCategoryEnabled(MassCategory, true);
			})
			.UntilClient(0, [](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ MassCategory });
				return State.CategoryToggle->bIsComplete && !Snapshots.IsEmpty() && !Snapshots[0].bDataPending
					&& StateValue(Snapshots, MassCategory, TEXT("Archetypes")) == TEXT("false");
			});
	}

	BEFORE_EACH()
	{
		FNetworkComponentBuilder<FState>()
			.WithClients(1)
			.AsDedicatedServer()
			.WithGameInstanceClass(UGameInstance::StaticClass())
			.WithGameMode(AGameModeBase::StaticClass())
			.Build(Network);
		Network.UntilClient(0, [](FState& State)
		{
			// the client's debugger replicator arrives after the connection
			return UE::MassAIDebug::Test::FindMassCategory(GetSubsystem(State).GetCategories()) != nullptr;
		});
	}

	TEST_METHOD(Client_ReplicatedInputFlipsTheAuthoritysToggle_LocalInputActsHere)
	{
		using namespace UE::MassAIDebug::Test;
		ActivateMassCategoryOnClient();
		Network
			.ThenClient(0, [this](FState& State)
			{
				State.Input = GetSubsystem(State).SendCategoryInput(MassCategory, TEXT("Archetypes"));
				ASSERT_THAT(IsTrue(State.Input.IsValid()));
				ASSERT_THAT(IsFalse(State.Input->bIsComplete));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);
				ASSERT_THAT(IsTrue(State.Input->Error.IsEmpty()));
				// the authority's toggle came back in the pack, and the legend reads the same pack
				TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ MassCategory });
				ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, MassCategory, TEXT("Archetypes"))));
				ASSERT_THAT(IsTrue(HasLineEndingWith(Snapshots, TEXT("Hide Archetypes"))));
				ASSERT_THAT(AreEqual(FString(TEXT("false")), StateValue(Snapshots, MassCategory, TEXT("DebugLocalEntityManager"))));

				// the Local handler runs here and flips this client's own flag
				// the state then shows this client's toggles
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("DebugLocalEntityManager")))));
				Snapshots = Subsystem.GetCategorySnapshots({ MassCategory });
				ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, MassCategory, TEXT("DebugLocalEntityManager"))));
				ASSERT_THAT(AreEqual(FString(TEXT("false")), StateValue(Snapshots, MassCategory, TEXT("Archetypes"))));

				// back to Remote, where the authority's retained pack is read again before it changes
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("DebugLocalEntityManager")))));
				Snapshots = Subsystem.GetCategorySnapshots({ MassCategory });
				ASSERT_THAT(AreEqual(FString(TEXT("false")), StateValue(Snapshots, MassCategory, TEXT("DebugLocalEntityManager"))));
				ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, MassCategory, TEXT("Archetypes"))));
				ASSERT_THAT(IsTrue(HasLineEndingWith(Snapshots, TEXT("Hide Archetypes"))));
				State.Input = Subsystem.SendCategoryInput(MassCategory, TEXT("Shapes"));
				ASSERT_THAT(IsFalse(State.Input->bIsComplete));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete;
			})
			.ThenClient(0, [this](FState& State)
			{
				ASSERT_THAT(IsTrue(State.Input->Error.IsEmpty()));
				const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = GetSubsystem(State).GetCategorySnapshots({ MassCategory });
				ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, MassCategory, TEXT("Shapes"))));
				ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, MassCategory, TEXT("Archetypes"))));
			});
	}

	/**
	 * A client-local pick selects an entity of the client's entity manager.
	 * As any pick, it replaces the debug actor, on the server too.
	 */
	TEST_METHOD(Client_LocalPickThenSnapshot_SelectsHereAndReplacesTheServersDebugActor)
	{
		using namespace UE::MassAIDebug::Test;
		ActivateMassCategoryOnClient();
		Network
			.ThenServer([this](FState& State)
			{
				const AGameplayDebuggerCategoryReplicator* Replicator = FindReplicator(State);
				ASSERT_THAT(IsNotNull(Replicator));
				State.ServerDebugActorName = Replicator->GetDebugActorName();
				State.ServerDebugActorCounter = Replicator->GetDebugActorCounter();
				// the activation selected the client's pawn
				// the actorless pick clears it on the server, which this test pins
				ASSERT_THAT(IsTrue(State.ServerDebugActorName != NAME_None));
			})
			.ThenClient(0, [this](FState& State)
			{
				const FScriptedSubsystem Subsystem = GetSubsystem(State);

				// the collect reads the view point as the category does, so an entity just ahead of it is the pick's best match
				const AGameplayDebuggerCategoryReplicator* Replicator = FindReplicator(State);
				ASSERT_THAT(IsNotNull(Replicator));
				FVector ViewLocation = FVector::ZeroVector;
				FVector ViewDirection = FVector::ForwardVector;
				if (!Replicator->GetViewPoint(ViewLocation, ViewDirection))
				{
					const APlayerController* OwnerPC = Replicator->GetReplicationOwner();
					ASSERT_THAT(IsNotNull(OwnerPC));
					AGameplayDebuggerPlayerManager::GetViewPoint(*OwnerPC, ViewLocation, ViewDirection);
				}
				UMassEntitySubsystem* EntitySubsystem = State.World->GetSubsystem<UMassEntitySubsystem>();
				ASSERT_THAT(IsNotNull(EntitySubsystem));
				FMassEntityManager& EntityManager = EntitySubsystem->GetMutableEntityManager();
				const UScriptStruct* TransformFragmentType = FTransformFragment::StaticStruct();
				const FMassArchetypeHandle Archetype = EntityManager.CreateArchetype(MakeArrayView(&TransformFragmentType, 1));
				const FMassEntityHandle Entity = EntityManager.CreateEntity(Archetype);
				ASSERT_THAT(IsTrue(EntityManager.IsEntityValid(Entity)));
				EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity).SetTransform(FTransform(ViewLocation + ViewDirection * 100.));

				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("DebugLocalEntityManager")))));
				// the handler is Local in this mode, so the pick is flagged here and runs in the collect GetCategorySnapshots makes
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("PickEntity")))));

				// the pick chooses from a set debug entity range instead, and selecting sets that process-wide range: cleared here, then restored
				int32 DebugEntityBegin = INDEX_NONE;
				int32 DebugEntityEnd = INDEX_NONE;
				UE::Mass::Debug::GetDebugEntitiesRange(DebugEntityBegin, DebugEntityEnd);
				UE::Mass::Debug::SetDebugEntityRange(INDEX_NONE, INDEX_NONE);
				const TArray<FGameplayDebuggerCategorySnapshot> Snapshots = Subsystem.GetCategorySnapshots({ MassCategory });
				UE::Mass::Debug::SetDebugEntityRange(DebugEntityBegin, DebugEntityEnd);

				ASSERT_THAT(AreEqual(1, Snapshots.Num()));
				ASSERT_THAT(IsTrue(Snapshots[0].bDrawnOnHud));
				ASSERT_THAT(AreEqual(FString(TEXT("true")), StateValue(Snapshots, MassCategory, TEXT("DebugLocalEntityManager"))));
				// the collect packs its state after the pick, so the first snapshot already names the picked entity
				ASSERT_THAT(AreEqual(Entity.DebugGetDescription(), StateValue(Snapshots, MassCategory, TEXT("CachedEntity"))));

				// back to Remote, then a Replicated round trip, in which any server RPC the collect sent is handled before it completes
				ASSERT_THAT(IsTrue(IsCompleteWithoutError(Subsystem.SendCategoryInput(MassCategory, TEXT("DebugLocalEntityManager")))));
				State.Input = Subsystem.SendCategoryInput(MassCategory, TEXT("Shapes"));
				ASSERT_THAT(IsFalse(State.Input->bIsComplete));
			})
			.UntilClient(0, [](FState& State)
			{
				return State.Input->bIsComplete;
			})
			.ThenServer([this](FState& State)
			{
				const AGameplayDebuggerCategoryReplicator* Replicator = FindReplicator(State);
				ASSERT_THAT(IsNotNull(Replicator));
				ASSERT_THAT(AreEqual(NAME_None, Replicator->GetDebugActorName()));
				ASSERT_THAT(IsTrue(Replicator->GetDebugActorCounter() != State.ServerDebugActorCounter));
			});
	}
};

#endif // ENABLE_PIE_NETWORK_TEST

#endif // WITH_AUTOMATION_TESTS

#endif // WITH_GAMEPLAY_DEBUGGER_MENU && WITH_MASSGAMEPLAY_DEBUG
