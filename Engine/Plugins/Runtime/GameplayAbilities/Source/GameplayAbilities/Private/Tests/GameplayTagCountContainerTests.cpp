// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "GameplayEffectTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameplayTagCountContainerTests, "System.AbilitySystem.GameplayTagCountContainer", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

#include "NativeGameplayTags.h"

namespace UE::AbilitySystem::Private::GameplayTagCountContainerTests
{
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotGenericTag, "Tests.GenericTag");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotGenericTagDotOne, "Tests.GenericTag.One");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotGenericTagDotTwo, "Tests.GenericTag.Two");
}

bool FGameplayTagCountContainerTests::RunTest(const FString& Parameters)
{
	using namespace UE::AbilitySystem::Private::GameplayTagCountContainerTests;

	// Create the container and add the first tag
	FGameplayTagCountContainer TagCountContainer;
	TagCountContainer.SetTagCount(TestsDotGenericTagDotOne, 1);

	// Test for the first tag after adding
	FGameplayTagContainer ContainerOne{ TestsDotGenericTagDotOne };
	TestTrue(TEXT("HasAllMatchingGameplayTags after Adding"), TagCountContainer.HasAllMatchingGameplayTags(ContainerOne));
	TestTrue(TEXT("HasAnyMatchingGameplayTags after Adding"), TagCountContainer.HasAnyMatchingGameplayTags(ContainerOne));
	TestTrue(TEXT("HasMatchingGameplayTag after Adding"), TagCountContainer.HasMatchingGameplayTag(TestsDotGenericTagDotOne));
	TestTrue(TEXT("GetTagCount of One == 1"), TagCountContainer.GetTagCount(TestsDotGenericTagDotOne) == 1);
	TestTrue(TEXT("GetTagCount of Parent == 1"), TagCountContainer.GetTagCount(TestsDotGenericTag) == 1);

	// False for the second tag before adding
	FGameplayTagContainer ContainerTwo{ TestsDotGenericTagDotTwo };
	TestFalse(TEXT("HasAllMatchingGameplayTags before Adding"), TagCountContainer.HasAllMatchingGameplayTags(ContainerTwo));
	TestFalse(TEXT("HasAnyMatchingGameplayTags before Adding"), TagCountContainer.HasAnyMatchingGameplayTags(ContainerTwo));
	TestFalse(TEXT("HasMatchingGameplayTag before Adding"), TagCountContainer.HasMatchingGameplayTag(TestsDotGenericTagDotTwo));

	// True for the second tag after adding
	TagCountContainer.SetTagCount(TestsDotGenericTagDotTwo, 2);
	TestTrue(TEXT("GetTagCount of One == 1"), TagCountContainer.GetTagCount(TestsDotGenericTagDotOne) == 1);
	TestTrue(TEXT("GetTagCount of Two == 2"), TagCountContainer.GetTagCount(TestsDotGenericTagDotTwo) == 2);
	TestTrue(TEXT("GetTagCount of Parent == 3"), TagCountContainer.GetTagCount(TestsDotGenericTag) == 3);

	// Remove one
	TagCountContainer.UpdateTagCount(TestsDotGenericTagDotOne, -1, EGameplayTagReplicationState::None);
	TestFalse(TEXT("HasAllMatchingGameplayTags after Removing"), TagCountContainer.HasAllMatchingGameplayTags(ContainerOne));
	TestFalse(TEXT("HasAnyMatchingGameplayTags after Removing"), TagCountContainer.HasAnyMatchingGameplayTags(ContainerOne));
	TestTrue(TEXT("GetTagCount of One == 0"), TagCountContainer.GetTagCount(TestsDotGenericTagDotOne) == 0);
	TestTrue(TEXT("GetTagCount of Two == 2"), TagCountContainer.GetTagCount(TestsDotGenericTagDotTwo) == 2);
	TestTrue(TEXT("GetTagCount of Parent == 2"), TagCountContainer.GetTagCount(TestsDotGenericTag) == 2);

	// Explicit Tags
	TestTrue(TEXT("GetExplicitTagCount of Parent == 0"), TagCountContainer.GetExplicitTagCount(TestsDotGenericTag) == 0);
	TestTrue(TEXT("GetExplicitTagCount of One == 0"), TagCountContainer.GetExplicitTagCount(TestsDotGenericTagDotOne) == 0);
	TestTrue(TEXT("GetExplicitTagCount of Two == 2"), TagCountContainer.GetExplicitTagCount(TestsDotGenericTagDotTwo) == 2);

	// Test the Explicit Tag Container
	FGameplayTagContainer ExplicitTags = TagCountContainer.GetExplicitGameplayTags();
	TestFalse(TEXT("GetExplicitGameplayTags Contains Parent == False"), ExplicitTags.HasTagExact(TestsDotGenericTag));
	TestFalse(TEXT("GetExplicitGameplayTags Contains One == False"), ExplicitTags.HasTagExact(TestsDotGenericTagDotOne));
	TestTrue(TEXT("GetExplicitGameplayTags Contains Two == True"), ExplicitTags.HasTagExact(TestsDotGenericTagDotTwo));

	return true;
}

#if WITH_EDITOR

/**
 * These tests stand up a networked world, which boots the whole project: game features, online services, frontend
 * and input all log errors about services no test world provides. Automation fails a test on any error, so the
 * result would be decided by project bring-up noise rather than by tag replication. Judge by assertions only.
 */
class FTagCountContainerNetworkedTestBase : public FAutomationTestBase
{
public:
	using FAutomationTestBase::FAutomationTestBase;

	virtual bool SuppressLogs() override
	{
		return true;
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameplayTagCountContainerReplicationTests, FTagCountContainerNetworkedTestBase, "System.AbilitySystem.GameplayTagCountContainerReplication", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameplayTagCountContainerReplicationStateTests, FTagCountContainerNetworkedTestBase, "System.AbilitySystem.GameplayTagCountContainerReplicationStates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FGameplayTagCountContainerReplicationRemovalTests, FTagCountContainerNetworkedTestBase, "System.AbilitySystem.GameplayTagCountContainerReplicationRemovals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#include "AbilitySystemComponent.h"
#include "AbilitySystemTestPawn.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameMapsSettings.h"
#include "Misc/Optional.h"
#include "Net/Core/Connection/NetEnums.h"
#include "Tests/NetTestHelpers.h"

namespace UE::AbilitySystem::Private::GameplayTagCountContainerTests
{
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotRepStateDotSimulatedTagOnly, "Tests.RepState.SimulatedTagOnly");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotRepStateDotTagOnly, "Tests.RepState.TagOnly");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotRepStateDotCountToOwner, "Tests.RepState.CountToOwner");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotRepStateDotTagAndCountToAll, "Tests.RepState.TagAndCountToAll");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotRepStateDotNone, "Tests.RepState.None");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotRemovalDotFromServer, "Tests.Removal.FromServer");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(TestsDotRemovalDotAddedOnClient, "Tests.Removal.AddedOnClient");

	/**
	 * The container is meant to behave the same whichever replication system carries it, so every case runs once
	 * per system. Generic is what ships today; Iris is what the cvar and the replication fragment enable.
	 */
	static constexpr EReplicationSystem ReplicationSystemsUnderTest[] = { EReplicationSystem::Generic, EReplicationSystem::Iris };

	static const TCHAR* GetReplicationSystemLabel(EReplicationSystem ReplicationSystem)
	{
		return ReplicationSystem == EReplicationSystem::Iris ? TEXT("Iris") : TEXT("Generic");
	}

	/** Split so that a tag that never replicated is distinguishable from a tag that replicated without notifying. */
	struct FReplicatedTagOutcome
	{
		bool bPawnReachedClient = false;
		int32 ClientTagCount = 0;
		int32 ClientDelegateFireCount = 0;
	};

	static FReplicatedTagOutcome ReplicateTagChangeToClient(EReplicationSystem ReplicationSystem)
	{
		FReplicatedTagOutcome Outcome;

		// The serializer early-returns unless this is on, so an Iris run would otherwise replicate nothing at all.
		TOptional<UE::Net::FScopedCVarOverrideInt> TagCountContainerWithIris;
		if (ReplicationSystem == EReplicationSystem::Iris)
		{
			TagCountContainerWithIris.Emplace(TEXT("AbilitySystem.Fix.ReplicateTagCountContainerWithIris"), 1);
		}

		// Project subsystems declare ClassWithin on the project's own GameInstance and then hard-cast to it, so the
		// harness default of UGameInstance ensures on every such subsystem and dies on the first CastChecked.
		UE::Net::FTestWorldEngineParams EngineParams(ReplicationSystem);
		EngineParams.GameInstanceClass = GetDefault<UGameMapsSettings>()->GameInstanceClass.TryLoadClass<UGameInstance>();

		UE::Net::FTestWorlds TestWorlds{ EngineParams };
		if (!TestWorlds.CreateAndConnectClient())
		{
			return Outcome;
		}

		AAbilitySystemTestPawn* ServerPawn = TestWorlds.Server.GetWorld()->SpawnActor<AAbilitySystemTestPawn>();
		if (ServerPawn == nullptr)
		{
			return Outcome;
		}

		// Poll on the client world's actor count rather than DoesReplicatedObjectExistOnClient: that wraps
		// FindReplicatedObjectOnClient, which ensures while the object has not arrived, so polling with it reports
		// a handled ensure on every tick before it lands.
		Outcome.bPawnReachedClient = TestWorlds.TickUntil([&TestWorlds]()
			{
				return UE::Net::NumActors<AAbilitySystemTestPawn>(TestWorlds.GetClientContext(0).World) > 0;
			});
		if (!Outcome.bPawnReachedClient)
		{
			return Outcome;
		}

		AAbilitySystemTestPawn* ClientPawn = TestWorlds.FindReplicatedObjectOnClient(ServerPawn);
		UAbilitySystemComponent* ServerAbilitySystem = ServerPawn->GetAbilitySystemComponent();
		UAbilitySystemComponent* ClientAbilitySystem = ClientPawn != nullptr ? ClientPawn->GetAbilitySystemComponent() : nullptr;
		if (ServerAbilitySystem == nullptr || ClientAbilitySystem == nullptr)
		{
			return Outcome;
		}

		// Registered before the server-side change, which is the delegate UE-381939 reports losing.
		int32 DelegateFireCount = 0;
		ClientAbilitySystem->RegisterGameplayTagEvent(TestsDotGenericTagDotOne).AddLambda(
			[&DelegateFireCount](const FGameplayTag ChangedTag, int32 NewCount)
			{
				++DelegateFireCount;
			});

		// Goes through the tag count container only; AddReplicatedLooseGameplayTag would also write
		// MinimalReplicationTags, whose own fragment applies correctly and would mask the failure.
		ServerAbilitySystem->SetLooseGameplayTagCount(TestsDotGenericTagDotOne, 1, EGameplayTagReplicationState::TagAndCountToAll);

		TestWorlds.TickUntil([ClientAbilitySystem]()
			{
				return ClientAbilitySystem->GetGameplayTagCount(TestsDotGenericTagDotOne) > 0;
			});

		Outcome.ClientTagCount = ClientAbilitySystem->GetGameplayTagCount(TestsDotGenericTagDotOne);
		Outcome.ClientDelegateFireCount = DelegateFireCount;

		return Outcome;
	}

	/** One row of the per-tag outcome table: what each connection should see for a given replication state. */
	struct FTagReplicationStateExpectation
	{
		FGameplayTag Tag;
		EGameplayTagReplicationState ReplicationState;
		int32 ExpectedOwnerCount = 0;
		int32 ExpectedSimulatedCount = 0;
	};

	/**
	 * Which side of the owner split a run observes.
	 *
	 * Deliberately one client per run rather than an owning and a simulated client in one world: a second client's
	 * map load drives FFortLoadingScreenManager into AddViewportWidgetContent against a world that is being cleaned
	 * up, which asserts. Sequential single-client worlds are the pattern the delegate test already proves works, and
	 * all the outcome table needs is for bNetOwner to differ, which ownership alone decides.
	 */
	enum class ETagObserverRole : uint8
	{
		Owner,
		Simulated,
	};

	static const TCHAR* GetObserverRoleLabel(ETagObserverRole Role)
	{
		return Role == ETagObserverRole::Owner ? TEXT("owning") : TEXT("simulated");
	}

	static int32 GetExpectedCount(const FTagReplicationStateExpectation& Expectation, ETagObserverRole Role)
	{
		return Role == ETagObserverRole::Owner ? Expectation.ExpectedOwnerCount : Expectation.ExpectedSimulatedCount;
	}

	/**
	 * Authority for these values is the legacy FGameplayTagCountContainer::NetDeltaSerialize, which gates count
	 * packing on ReplicationState >= (bNetOwner ? CountToOwner : TagAndCountToAll). The server count is deliberately
	 * not 1 so that "the real count" and "clamped to 1" are distinguishable.
	 */
	static constexpr int32 ServerTagCount = 3;

	static TArray<FTagReplicationStateExpectation> MakeTagReplicationStateExpectations()
	{
		return {
			{ TestsDotRepStateDotNone,             EGameplayTagReplicationState::None,             0,               0 },
			{ TestsDotRepStateDotSimulatedTagOnly, EGameplayTagReplicationState::SimulatedTagOnly, 0,               1 },
			{ TestsDotRepStateDotTagOnly,          EGameplayTagReplicationState::TagOnly,          1,               1 },
			{ TestsDotRepStateDotCountToOwner,     EGameplayTagReplicationState::CountToOwner,     ServerTagCount,  1 },
			{ TestsDotRepStateDotTagAndCountToAll, EGameplayTagReplicationState::TagAndCountToAll, ServerTagCount,  ServerTagCount },
		};
	}

	/**
	 * Replicates every row of the table to one client, owning or simulated. Returns an empty array if the world could
	 * not be set up, so the caller reports a harness failure rather than a table of zeroes.
	 */
	static TArray<int32> ObserveTagCountsForRole(EReplicationSystem ReplicationSystem, ETagObserverRole Role, const TArray<FTagReplicationStateExpectation>& Expectations)
	{
		TOptional<UE::Net::FScopedCVarOverrideInt> TagCountContainerWithIris;
		if (ReplicationSystem == EReplicationSystem::Iris)
		{
			TagCountContainerWithIris.Emplace(TEXT("AbilitySystem.Fix.ReplicateTagCountContainerWithIris"), 1);
		}

		UE::Net::FTestWorldEngineParams EngineParams(ReplicationSystem);
		EngineParams.GameInstanceClass = GetDefault<UGameMapsSettings>()->GameInstanceClass.TryLoadClass<UGameInstance>();

		UE::Net::FTestWorlds TestWorlds{ EngineParams };
		if (!TestWorlds.CreateAndConnectClient())
		{
			return {};
		}

		AAbilitySystemTestPawn* ServerPawn = TestWorlds.Server.GetWorld()->SpawnActor<AAbilitySystemTestPawn>();
		if (ServerPawn == nullptr)
		{
			return {};
		}

		// GetNetConnection walks the Owner chain, so handing the pawn to the client's controller makes that client the
		// net owner. Leaving it unowned leaves the same client a simulated proxy.
		if (Role == ETagObserverRole::Owner)
		{
			ServerPawn->SetOwner(TestWorlds.GetServerPlayerControllerOfClient(0));
		}

		UAbilitySystemComponent* ServerAbilitySystem = ServerPawn->GetAbilitySystemComponent();
		if (ServerAbilitySystem == nullptr)
		{
			return {};
		}

		for (const FTagReplicationStateExpectation& Expectation : Expectations)
		{
			ServerAbilitySystem->SetLooseGameplayTagCount(Expectation.Tag, ServerTagCount, Expectation.ReplicationState);
		}

		// Actor count rather than DoesReplicatedObjectExistOnClient, which ensures on every poll before arrival.
		const bool bPawnReached = TestWorlds.TickUntil([&TestWorlds]()
			{
				return UE::Net::NumActors<AAbilitySystemTestPawn>(TestWorlds.GetClientContext(0).World) > 0;
			});
		if (!bPawnReached)
		{
			return {};
		}

		const AAbilitySystemTestPawn* ClientPawn = TestWorlds.FindReplicatedObjectOnClient(ServerPawn, 0);
		const UAbilitySystemComponent* ClientAbilitySystem = ClientPawn != nullptr ? ClientPawn->GetAbilitySystemComponent() : nullptr;
		if (ClientAbilitySystem == nullptr)
		{
			return {};
		}

		// TagAndCountToAll reaches every connection, so it settles last and stands in for the rest of the table.
		TestWorlds.TickUntil([ClientAbilitySystem]()
			{
				return ClientAbilitySystem->GetGameplayTagCount(TestsDotRepStateDotTagAndCountToAll) >= ServerTagCount;
			});

		TArray<int32> Counts;
		Counts.Reserve(Expectations.Num());
		for (const FTagReplicationStateExpectation& Expectation : Expectations)
		{
			Counts.Add(ClientAbilitySystem->GetGameplayTagCount(Expectation.Tag));
		}

		return Counts;
	}

	/** What a client saw after the server removed one tag while the client held another of its own. */
	struct FRemovalOutcome
	{
		bool bServerTagArrived = false;
		int32 ServerTagCountAfterRemoval = 0;
		int32 ClientAddedTagCount = 0;
	};

	/**
	 * A replicated removal has to land, and a tag the client added itself has to survive it. Iris sends whole state
	 * rather than an explicit removals list, so a fragment that reads "absent from the payload" as "removed" clears
	 * locally added and predicted tags too. That is what UE-381939's follow-up regression was.
	 */
	static FRemovalOutcome ObserveRemovalAgainstClientAddedTag(EReplicationSystem ReplicationSystem)
	{
		FRemovalOutcome Outcome;

		TOptional<UE::Net::FScopedCVarOverrideInt> TagCountContainerWithIris;
		if (ReplicationSystem == EReplicationSystem::Iris)
		{
			TagCountContainerWithIris.Emplace(TEXT("AbilitySystem.Fix.ReplicateTagCountContainerWithIris"), 1);
		}

		UE::Net::FTestWorldEngineParams EngineParams(ReplicationSystem);
		EngineParams.GameInstanceClass = GetDefault<UGameMapsSettings>()->GameInstanceClass.TryLoadClass<UGameInstance>();

		UE::Net::FTestWorlds TestWorlds{ EngineParams };
		if (!TestWorlds.CreateAndConnectClient())
		{
			return Outcome;
		}

		AAbilitySystemTestPawn* ServerPawn = TestWorlds.Server.GetWorld()->SpawnActor<AAbilitySystemTestPawn>();
		UAbilitySystemComponent* ServerAbilitySystem = ServerPawn != nullptr ? ServerPawn->GetAbilitySystemComponent() : nullptr;
		if (ServerAbilitySystem == nullptr)
		{
			return Outcome;
		}

		ServerAbilitySystem->SetLooseGameplayTagCount(TestsDotRemovalDotFromServer, 1, EGameplayTagReplicationState::TagAndCountToAll);

		const bool bPawnReached = TestWorlds.TickUntil([&TestWorlds]()
			{
				return UE::Net::NumActors<AAbilitySystemTestPawn>(TestWorlds.GetClientContext(0).World) > 0;
			});
		if (!bPawnReached)
		{
			return Outcome;
		}

		AAbilitySystemTestPawn* ClientPawn = TestWorlds.FindReplicatedObjectOnClient(ServerPawn, 0);
		UAbilitySystemComponent* ClientAbilitySystem = ClientPawn != nullptr ? ClientPawn->GetAbilitySystemComponent() : nullptr;
		if (ClientAbilitySystem == nullptr)
		{
			return Outcome;
		}

		Outcome.bServerTagArrived = TestWorlds.TickUntil([ClientAbilitySystem]()
			{
				return ClientAbilitySystem->GetGameplayTagCount(TestsDotRemovalDotFromServer) > 0;
			});
		if (!Outcome.bServerTagArrived)
		{
			return Outcome;
		}

		// Stands in for a predicted application: added on the client only, so it appears in no payload.
		ClientAbilitySystem->SetLooseGameplayTagCount(TestsDotRemovalDotAddedOnClient, 1, EGameplayTagReplicationState::TagAndCountToAll);

		ServerAbilitySystem->SetLooseGameplayTagCount(TestsDotRemovalDotFromServer, 0, EGameplayTagReplicationState::TagAndCountToAll);

		TestWorlds.TickUntil([ClientAbilitySystem]()
			{
				return ClientAbilitySystem->GetGameplayTagCount(TestsDotRemovalDotFromServer) == 0;
			});

		Outcome.ServerTagCountAfterRemoval = ClientAbilitySystem->GetGameplayTagCount(TestsDotRemovalDotFromServer);
		Outcome.ClientAddedTagCount = ClientAbilitySystem->GetGameplayTagCount(TestsDotRemovalDotAddedOnClient);

		return Outcome;
	}
}

bool FGameplayTagCountContainerReplicationTests::RunTest(const FString& Parameters)
{
	using namespace UE::AbilitySystem::Private::GameplayTagCountContainerTests;


	for (const EReplicationSystem ReplicationSystem : ReplicationSystemsUnderTest)
	{
		const TCHAR* SystemLabel = GetReplicationSystemLabel(ReplicationSystem);
		const FReplicatedTagOutcome Outcome = ReplicateTagChangeToClient(ReplicationSystem);

		TestTrue(FString::Printf(TEXT("[%s] Server pawn replicated to the client"), SystemLabel), Outcome.bPawnReachedClient);
		TestEqual(FString::Printf(TEXT("[%s] Client tag count after the server set it to 1"), SystemLabel), Outcome.ClientTagCount, 1);
		TestTrue(FString::Printf(TEXT("[%s] Client tag event delegate fired"), SystemLabel), Outcome.ClientDelegateFireCount > 0);
	}

	return true;
}

bool FGameplayTagCountContainerReplicationStateTests::RunTest(const FString& Parameters)
{
	using namespace UE::AbilitySystem::Private::GameplayTagCountContainerTests;


	const TArray<FTagReplicationStateExpectation> Expectations = MakeTagReplicationStateExpectations();

	static constexpr ETagObserverRole ObserverRoles[] = { ETagObserverRole::Owner, ETagObserverRole::Simulated };

	for (const EReplicationSystem ReplicationSystem : ReplicationSystemsUnderTest)
	{
		const TCHAR* SystemLabel = GetReplicationSystemLabel(ReplicationSystem);

		for (const ETagObserverRole Role : ObserverRoles)
		{
			const TCHAR* RoleLabel = GetObserverRoleLabel(Role);
			const TArray<int32> Counts = ObserveTagCountsForRole(ReplicationSystem, Role, Expectations);

			if (!TestEqual(FString::Printf(TEXT("[%s] Observed one count per replication state on the %s connection"), SystemLabel, RoleLabel), Counts.Num(), Expectations.Num()))
			{
				continue;
			}

			for (int32 Index = 0; Index < Expectations.Num(); ++Index)
			{
				const FTagReplicationStateExpectation& Expectation = Expectations[Index];
				const FString StateName = UEnum::GetValueAsString(Expectation.ReplicationState);

				TestEqual(FString::Printf(TEXT("[%s] %s count on the %s connection"), SystemLabel, *StateName, RoleLabel), Counts[Index], GetExpectedCount(Expectation, Role));
			}
		}
	}

	return true;
}

bool FGameplayTagCountContainerReplicationRemovalTests::RunTest(const FString& Parameters)
{
	using namespace UE::AbilitySystem::Private::GameplayTagCountContainerTests;

	for (const EReplicationSystem ReplicationSystem : ReplicationSystemsUnderTest)
	{
		const TCHAR* SystemLabel = GetReplicationSystemLabel(ReplicationSystem);
		const FRemovalOutcome Outcome = ObserveRemovalAgainstClientAddedTag(ReplicationSystem);

		TestTrue(FString::Printf(TEXT("[%s] Server tag reached the client before it was removed"), SystemLabel), Outcome.bServerTagArrived);
		TestEqual(FString::Printf(TEXT("[%s] Server removal cleared the tag on the client"), SystemLabel), Outcome.ServerTagCountAfterRemoval, 0);
		TestEqual(FString::Printf(TEXT("[%s] Tag added on the client survived the server's removal"), SystemLabel), Outcome.ClientAddedTagCount, 1);
	}

	return true;
}

#endif // WITH_EDITOR
