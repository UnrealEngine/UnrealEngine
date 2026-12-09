// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Agent/VerseAgent.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "Player/VersePlayer.h"
#include "PossessableComponent.h"
#include "PossessorComponent.h"
#include "PresentationComponent.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"
#include "VerseContentScope.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMIfNoRuntimeError.h"
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/VVMVerseEnum.h"

#include "Engine/World.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Misc/AutomationTest.h"
#include "Tests/NetTestHelpers.h"
#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR && WITH_AUTOMATION_WORKER

namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FEntityReplication_Possession, "SceneGraph.Replication(EditorOnly).Relevancy.Possession", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FSetupEntityNetTests SetupNetTests;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;
	UE::Net::FTestWorldInstance::FContext ServerContext;
	verse::simulation_entity* ServerSimulation = nullptr;
	uint32 ClientId = 0;
	uint32 OtherClientId = 0;

	verse::entity* MakeEntity(verse::entity* Parent, bool bPossessable = false)
	{
		verse::entity* Entity = NewObject<verse::entity>(ServerContext.World);
		Entity->CreateComponentNative<verse::transform_component>();
		Entity->GetOrCreateComponentByType<verse::replication_component>()->SetNetCullDistance(1000.0);
		if (bPossessable)
		{
			Entity->CreateComponentNative<verse::possessable_component>();
		}
		Parent->AddEntitiesNative({Entity});
		UE::SceneGraphAPI::SetGlobalFTransform(Entity, FTransform(FVector(50000.0, 0.0, 0.0)));
		return Entity;
	}

	verse::possessor_component* GetPossessor(uint32 ConnectionClientId)
	{
		verse::player* Player = verse::player::GetPlayerForController(ServerContext.World, TestWorld->GetServerPlayerControllerOfClient(ConnectionClientId));
		return Player ? Player->GetOrCreateComponentByType<verse::possessor_component>() : nullptr;
	}

	void Possess(verse::entity* Entity, uint32 ConnectionClientId)
	{
		verse::FTransientContentScopeGuard ContentScopeGuard(ServerContext.World);
		verse::possessor_component* Possessor = GetPossessor(ConnectionClientId);
		if (!TestNotNull(TEXT("Client has a possessor"), Possessor))
		{
			return;
		}
		verse::possessable_component* Possessable = Entity->GetComponentByType<verse::possessable_component>();
		const TOptional<EVerseTrue> Result = FDecidesContext::Transact([Possessor, Possessable](FDecidesContext DecidesContext)
		{
			TIfNoRuntimeError<TOptional<EVerseTrue>> Possession = Possessor->BeginPossess(verse::FExecutionContext::GetActiveContext(), DecidesContext, Possessable);
			return Possession ? *Possession : TOptional<EVerseTrue>{};
		});
		TestTrue(TEXT("Possession succeeds"), Result.IsSet());
	}

	void Unpossess(verse::entity* Entity, uint32 ConnectionClientId)
	{
		verse::FTransientContentScopeGuard ContentScopeGuard(ServerContext.World);
		if (verse::possessor_component* Possessor = GetPossessor(ConnectionClientId))
		{
			Possessor->EndPossess(verse::FExecutionContext::GetActiveContext(), Entity->GetComponentByType<verse::possessable_component>());
		}
	}

	void ExpectRelevantHandle(UE::Net::FNetRefHandle Handle, uint32 ConnectionClientId, bool bExpected)
	{
		if (!TestTrue(TEXT("Relevancy assertions require a registered replication handle"), Handle.IsValid()))
		{
			return;
		}
		UObjectReplicationBridge* ClientBridge = TestWorld->Clients[ConnectionClientId].GetTestContext().IrisRepBridge;
		if (!TestNotNull(TEXT("Client replication bridge exists"), ClientBridge))
		{
			return;
		}
		const FString AssertionDescription = FString::Printf(TEXT("%s expected %s on client %u"), *Handle.ToString(),
			bExpected ? TEXT("present") : TEXT("absent"), ConnectionClientId);
		const bool bReachedExpectedState = TestWorld->TickAllUntil([ClientBridge, Handle, bExpected]()
		{
			return (ClientBridge->GetReplicatedObject(Handle) != nullptr) == bExpected;
		});
		TestTrue(AssertionDescription, bReachedExpectedState);

		if (!bExpected && bReachedExpectedState)
		{
			// Initial absence is not proof of filtering: allow a full convergence window for pending replication.
			constexpr int32 AbsenceObservationTicks = 60;
			bool bRemainedAbsent = true;
			for (int32 Tick = 0; Tick < AbsenceObservationTicks; ++Tick)
			{
				TestWorld->TickAll();
				if (ClientBridge->GetReplicatedObject(Handle) != nullptr)
				{
					bRemainedAbsent = false;
					break;
				}
			}
			TestTrue(AssertionDescription + TEXT(" and stays absent across subsequent replication ticks"), bRemainedAbsent);
		}
	}

	void ExpectRelevant(verse::entity* Entity, uint32 ConnectionClientId, bool bExpected)
	{
		ExpectRelevantHandle(ServerContext.IrisRepBridge->GetReplicatedRefHandle(Entity), ConnectionClientId, bExpected);
	}

	void ExpectNotRegistered(verse::entity* Entity)
	{
		TestFalse(FString::Printf(TEXT("%s has no server replication handle"), *Entity->GetName()),
			ServerContext.IrisRepBridge->GetReplicatedRefHandle(Entity).IsValid());
	}
END_DEFINE_SPEC(FEntityReplication_Possession)

void FEntityReplication_Possession::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.AddTempCVar(TEXT("Entity.Net.PossessionRelevancy.Enabled"), true);
		SetupNetTests.BeforeEach();
		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld);
		ClientId = TestWorld->ConnectNewClient();
		OtherClientId = TestWorld->ConnectNewClient();
		ServerContext = TestWorld->Server.GetTestContext();
		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		TestWorld->MovePlayerToLocation(ClientId, FVector::ZeroVector);
		TestWorld->MovePlayerToLocation(OtherClientId, FVector::ZeroVector);
	});

	AfterEach([this]()
	{
		TestWorld->TickAll();
		TestWorld = nullptr;
		ServerSimulation = nullptr;
		SetupNetTests.AfterEach();
	});

	It("Possession keeps the root and deep descendants relevant only to its player", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		verse::entity* Grandchild = MakeEntity(Child);
		Possess(Root, ClientId);

		ExpectRelevant(Grandchild, ClientId, true);
		ExpectRelevant(Child, ClientId, true);
		ExpectRelevant(Root, ClientId, true);
		ExpectRelevant(Root, OtherClientId, false);
		ExpectRelevant(Grandchild, OtherClientId, false);

		// Ordinary spatial relevancy still works for observers.
		TestWorld->MovePlayerToLocation(OtherClientId, FVector(50000.0, 0.0, 0.0));
		ExpectRelevant(Grandchild, OtherClientId, true);
	});

	It("An unpossessed nested possessable excludes its whole branch but not its siblings", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Nested = MakeEntity(Root, true);
		verse::entity* NestedChild = MakeEntity(Nested);
		verse::entity* Sibling = MakeEntity(Root);
		Possess(Root, ClientId);

		ExpectRelevant(Sibling, ClientId, true);
		ExpectRelevant(Root, ClientId, true);
		ExpectRelevant(Nested, ClientId, false);
		ExpectRelevant(NestedChild, ClientId, false);
	});

	It("Nested possession uses its own player and promotes only the ancestors needed for creation", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Sibling = MakeEntity(Root);
		verse::entity* Nested = MakeEntity(Root, true);
		verse::entity* NestedChild = MakeEntity(Nested);
		Possess(Root, ClientId);
		Possess(Nested, OtherClientId);

		ExpectRelevant(Sibling, ClientId, true);
		ExpectRelevant(NestedChild, OtherClientId, true);
		ExpectRelevant(Root, OtherClientId, true);
		ExpectRelevant(Nested, ClientId, false);
		ExpectRelevant(NestedChild, ClientId, false);
		ExpectRelevant(Sibling, OtherClientId, false);
	});

	It("Transfer and unpossession remove the previous player's distance exemption", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		Possess(Root, ClientId);
		ExpectRelevant(Child, ClientId, true);

		Unpossess(Root, ClientId);
		Possess(Root, OtherClientId);
		ExpectRelevant(Child, OtherClientId, true);
		ExpectRelevant(Child, ClientId, false);
		ExpectRelevant(Root, ClientId, false);

		Unpossess(Root, OtherClientId);
		ExpectRelevant(Child, OtherClientId, false);
		ExpectRelevant(Root, OtherClientId, false);
	});

	It("Ending one possession does not remove another possession on the same connection", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* OtherRoot = MakeEntity(ServerSimulation, true);
		verse::entity* OtherChild = MakeEntity(OtherRoot);
		Possess(Root, ClientId);
		Possess(OtherRoot, ClientId);
		ExpectRelevant(Root, ClientId, true);
		ExpectRelevant(OtherChild, ClientId, true);

		Unpossess(Root, ClientId);
		ExpectRelevant(Root, ClientId, false);
		ExpectRelevant(OtherRoot, ClientId, true);
		ExpectRelevant(OtherChild, ClientId, true);
	});

	It("Possession restores inclusion membership removed by Iris for an unchanged handle", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		Possess(Root, ClientId);
		ExpectRelevant(Child, ClientId, true);

		const UE::Net::FNetRefHandle ChildHandle = ServerContext.IrisRepBridge->GetReplicatedRefHandle(Child);
		// Replication teardown removes group memberships independently of the subsystem's cached handles.
		ServerContext.IrisRepSystem->RemoveFromAllGroups(ChildHandle);
		bool bRemainedRelevant = true;
		for (int32 Tick = 0; Tick < 60; ++Tick)
		{
			TestWorld->TickAll();
			if (!TestWorld->DoesReplicatedObjectExistOnClient(Child, ClientId))
			{
				bRemainedRelevant = false;
				break;
			}
		}
		TestTrue(TEXT("Unchanged handle retains its possession distance exemption after Iris removes membership"), bRemainedRelevant);
	});

	It("Adding and removing a nested possessable changes the boundary without repossession", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		verse::entity* Grandchild = MakeEntity(Child);
		Possess(Root, ClientId);
		ExpectRelevant(Grandchild, ClientId, true);

		Child->CreateComponentNative<verse::possessable_component>();
		ExpectRelevant(Grandchild, ClientId, false);
		ExpectRelevant(Child, ClientId, false);
		ExpectRelevant(Root, ClientId, true);

		TestTrue(TEXT("Nested possessable removed"), Child->RemoveComponentOfType<verse::possessable_component>());
		ExpectRelevant(Grandchild, ClientId, true);
	});

	It("Reparenting a subtree switches its inherited possessor", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* OtherRoot = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		verse::entity* Grandchild = MakeEntity(Child);
		Possess(Root, ClientId);
		Possess(OtherRoot, OtherClientId);
		ExpectRelevant(Grandchild, ClientId, true);

		OtherRoot->AddEntitiesNative({Child});
		ExpectRelevant(Grandchild, OtherClientId, true);
		ExpectRelevant(Grandchild, ClientId, false);
		ExpectRelevant(Child, ClientId, false);
		ExpectRelevant(Root, ClientId, true);
	});

	It("Descendants added after possession inherit relevancy and lose it when detached", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		Possess(Root, ClientId);
		ExpectRelevant(Root, ClientId, true);
		verse::entity* Child = MakeEntity(Root);
		ExpectRelevant(Child, ClientId, true);

		ServerSimulation->AddEntitiesNative({Child});
		ExpectRelevant(Child, ClientId, false);
		ExpectRelevant(Root, ClientId, true);
	});

	It("Possession does not bypass presentation exclusions on the root or its descendants", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		verse::entity* Grandchild = MakeEntity(Child);
		Possess(Root, ClientId);
		ExpectRelevant(Grandchild, ClientId, true);

		Child->CreateComponentNative<verse::presentation_component>();
		ExpectRelevant(Grandchild, ClientId, false);
		ExpectRelevant(Child, ClientId, false);
		ExpectRelevant(Root, ClientId, true);
		Child->RemoveComponentOfType<verse::presentation_component>();
		ExpectRelevant(Grandchild, ClientId, true);

		Root->CreateComponentNative<verse::presentation_component>();
		ExpectRelevant(Root, ClientId, false);
		ExpectRelevant(Grandchild, ClientId, false);
		Root->RemoveComponentOfType<verse::presentation_component>();
		ExpectRelevant(Grandchild, ClientId, true);
	});

	It("Possession does not enable replication on a disabled branch", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Disabled = NewObject<verse::entity>(ServerContext.World);
		Disabled->GetOrCreateComponentByType<verse::replication_component>()->SetReplicationEnabled(false);
		Root->AddEntitiesNative({Disabled});
		verse::entity* Child = MakeEntity(Disabled);
		Possess(Root, ClientId);

		ExpectRelevant(Root, ClientId, true);
		ExpectNotRegistered(Disabled);
		ExpectNotRegistered(Child);
	});

	It("An unreplicated possessed subtree does not promote its ancestors", [this]()
	{
		verse::entity* Parent = MakeEntity(ServerSimulation);
		verse::entity* Root = NewObject<verse::entity>(ServerContext.World);
		Root->GetOrCreateComponentByType<verse::replication_component>()->SetReplicationEnabled(false);
		Root->CreateComponentNative<verse::possessable_component>();
		Parent->AddEntitiesNative({Root});
		verse::entity* Child = MakeEntity(Root);
		Possess(Root, ClientId);

		TestWorld->TickAll(3);
		ExpectRelevant(Parent, ClientId, false);
		ExpectNotRegistered(Root);
		ExpectNotRegistered(Child);

		// Another possession on the same connection must not make the empty subtree contribute ancestors.
		verse::entity* ReplicatedRoot = MakeEntity(ServerSimulation, true);
		Possess(ReplicatedRoot, ClientId);
		ExpectRelevant(ReplicatedRoot, ClientId, true);
		ExpectRelevant(Parent, ClientId, false);
	});

	It("Removing the possessed entity from the scene clears its inclusion group", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		Possess(Root, ClientId);
		ExpectRelevant(Child, ClientId, true);

		const UE::Net::FNetRefHandle RootHandle = ServerContext.IrisRepBridge->GetReplicatedRefHandle(Root);
		const UE::Net::FNetRefHandle ChildHandle = ServerContext.IrisRepBridge->GetReplicatedRefHandle(Child);
		Root->RemoveFromParent();
		ExpectRelevantHandle(ChildHandle, ClientId, false);
		ExpectRelevantHandle(RootHandle, ClientId, false);
	});

	It("Removing an actively possessed component removes its subtree's distance exemption", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		Possess(Root, ClientId);
		ExpectRelevant(Child, ClientId, true);

		TestTrue(TEXT("Possessed component removed"), Root->RemoveComponentOfType<verse::possessable_component>());
		ExpectRelevant(Child, ClientId, false);
		ExpectRelevant(Root, ClientId, false);
	});

	It("Possession also bypasses distance culling with the fallback spatial filter", [this]()
	{
		SetupNetTests.AddTempCVar(TEXT("Entity.Net.UseParentRelevancyGridFilter"), false);
		verse::entity* Parent = MakeEntity(ServerSimulation);
		verse::entity* Root = MakeEntity(Parent, true);
		verse::entity* Child = MakeEntity(Root);
		Possess(Root, ClientId);

		ExpectRelevant(Child, ClientId, true);
		ExpectRelevant(Parent, ClientId, true);
		ExpectRelevant(Child, OtherClientId, false);
	});

	It("Disabling possession relevancy preserves ordinary replication", [this]()
	{
		UE::Net::FScopedCVarOverrideInt DisablePossessionRelevancy(TEXT("Entity.Net.PossessionRelevancy.Enabled"), 0);
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		Possess(Root, ClientId);
		TestWorld->TickAll(3);
		ExpectRelevant(Root, ClientId, false);
		ExpectRelevant(Child, ClientId, false);

		TestWorld->MovePlayerToLocation(ClientId, FVector(50000.0, 0.0, 0.0));
		ExpectRelevant(Child, ClientId, true);
	});

	It("Toggling possession relevancy clears existing overrides and rebuilds from current possessions", [this]()
	{
		verse::entity* Parent = MakeEntity(ServerSimulation);
		verse::entity* Root = MakeEntity(Parent, true);
		verse::entity* Child = MakeEntity(Root);
		verse::entity* AddedWhileDisabled = nullptr;
		Possess(Root, ClientId);
		ExpectRelevant(Child, ClientId, true);
		ExpectRelevant(Parent, ClientId, true);

		{
			UE::Net::FScopedCVarOverrideInt DisablePossessionRelevancy(TEXT("Entity.Net.PossessionRelevancy.Enabled"), 0);
			ExpectRelevant(Child, ClientId, false);
			ExpectRelevant(Root, ClientId, false);
			ExpectRelevant(Parent, ClientId, false);

			Child->CreateComponentNative<verse::possessable_component>();
			AddedWhileDisabled = MakeEntity(ServerSimulation, true);
			Possess(AddedWhileDisabled, ClientId);
			TestWorld->TickAll(3);
			ExpectRelevant(AddedWhileDisabled, ClientId, false);
		}

		ExpectRelevant(Root, ClientId, true);
		ExpectRelevant(Parent, ClientId, true);
		ExpectRelevant(AddedWhileDisabled, ClientId, true);
		ExpectRelevant(Child, ClientId, false);
		ExpectRelevant(AddedWhileDisabled, OtherClientId, false);
	});

	It("Non-player possession does not force network relevancy", [this]()
	{
		verse::entity* Root = MakeEntity(ServerSimulation, true);
		verse::entity* Child = MakeEntity(Root);
		verse::FTransientContentScopeGuard ContentScopeGuard(ServerContext.World);
		verse::agent* Agent = NewObject<verse::agent>(ServerContext.World);
		verse::possessor_component* Possessor = Agent->GetOrCreateComponentByType<verse::possessor_component>();
		verse::possessable_component* Possessable = Root->GetComponentByType<verse::possessable_component>();
		const TOptional<EVerseTrue> Result = FDecidesContext::Transact([Possessor, Possessable](FDecidesContext DecidesContext)
		{
			TIfNoRuntimeError<TOptional<EVerseTrue>> Possession = Possessor->BeginPossess(verse::FExecutionContext::GetActiveContext(), DecidesContext, Possessable);
			return Possession ? *Possession : TOptional<EVerseTrue>{};
		});
		TestTrue(TEXT("Non-player possession succeeds"), Result.IsSet());
		TestWorld->TickAll();
		ExpectRelevant(Root, ClientId, false);
		ExpectRelevant(Child, ClientId, false);
		Possessor->EndPossess(verse::FExecutionContext::GetActiveContext(), Possessable);
	});
}

} // namespace FEntityTest

#endif // WITH_EDITOR && WITH_AUTOMATION_WORKER
