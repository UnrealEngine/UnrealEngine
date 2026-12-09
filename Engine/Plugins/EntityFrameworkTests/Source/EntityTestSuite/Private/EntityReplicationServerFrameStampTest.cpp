// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Entity.h"
#include "EntityTestUtils.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "SpatialMath/Transform.h"
#include "TransformEntityComponent.h"

#include "Algo/Count.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Misc/AutomationTest.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Net/ReplicatedMovementHandler.h"
#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

/** Gives server transform writes a fixed frame, and records the stamped transforms a client hands it, claiming them only while bClaims is set. */
class FServerFrameStampTestHandler final : public IReplicatedMovementHandler
{
public:
	/** One transform a client handed over, with the channel it arrived on. */
	struct FReceivedMovement
	{
		const UObject* Replicated = nullptr;
		int32 ServerFrame = INDEX_NONE;
		EChannel Channel = EChannel::Replication;
	};

	virtual int32 GetCurrentReplicatedServerFrame() const override
	{
		return CurrentFrame;
	}

	virtual bool TryConsumeReplicatedMovement(EChannel Channel, UObject* Replicated, int32 ServerFrame, const FVector& Location, const FQuat& Rotation,
		const FVector* Scale, const FVector* LinearVelocity, const FVector* AngularVelocity, const bool* bSleeping, const bool* bSimulatingPhysics) override
	{
		Received.Add({ Replicated, ServerFrame, Channel });
		return bClaims;
	}

	virtual bool GetRenderTransform(const UObject* Replicated, FTransform& OutWorld) const override
	{
		if (Replicated == nullptr || Replicated != DrawnElsewhere)
		{
			return false;
		}
		OutWorld = DrawnAt;
		return true;
	}

	int32 CountReceived(const UObject* Replicated, int32 ServerFrame) const
	{
		return Algo::CountIf(Received, [Replicated, ServerFrame](const FReceivedMovement& Entry) { return Entry.Replicated == Replicated && Entry.ServerFrame == ServerFrame; });
	}

	int32 CountReceived(const UObject* Replicated) const
	{
		return Algo::CountIf(Received, [Replicated](const FReceivedMovement& Entry) { return Entry.Replicated == Replicated; });
	}

	int32 CurrentFrame = INDEX_NONE;
	bool bClaims = false;
	TArray<FReceivedMovement> Received;
	/** The object the handler draws elsewhere than where it is simulated, and where. */
	const UObject* DrawnElsewhere = nullptr;
	FTransform DrawnAt = FTransform::Identity;
};

/** Sets a bool cvar above the priority CadenceSceneGraph mirrors cadence.Enable at, and unsets it on destruction. */
class FScopedServerFrameStampCVar
{
public:
	explicit FScopedServerFrameStampCVar(const TCHAR* Name)
		: CVar(IConsoleManager::Get().FindConsoleVariable(Name))
	{
	}

	~FScopedServerFrameStampCVar()
	{
		if (CVar != nullptr && bSet)
		{
			CVar->Unset(ECVF_SetByConsole);
		}
	}

	bool IsValid() const
	{
		return CVar != nullptr;
	}

	void Set(bool bValue)
	{
		if (CVar != nullptr)
		{
			CVar->Set(bValue, ECVF_SetByConsole);
			bSet = true;
		}
	}

private:
	IConsoleVariable* CVar = nullptr;
	bool bSet = false;
};

BEGIN_DEFINE_SPEC(FEntityReplication_ServerFrameStamp, "SceneGraph.Replication(EditorOnly).ServerFrameStamp", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	struct FTestEntity
	{
		verse::entity* Entity = nullptr;
		verse::transform_component* TransformComponent = nullptr;
	};

	struct FStampState
	{
		bool bResolved = false;
		bool bReplicatesStamp = false;
		int32 ServerFrame = INDEX_NONE;
	};

	static constexpr int32 TestFrame = 42;
	static constexpr int32 OtherTestFrame = 43;

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::simulation_entity* ServerSimulation = nullptr;

	FServerFrameStampTestHandler ServerHandler;
	FServerFrameStampTestHandler ClientHandler;
	IReplicatedMovementHandler* DisplacedServerHandler = nullptr;
	IReplicatedMovementHandler* DisplacedClientHandler = nullptr;

	TUniquePtr<FScopedServerFrameStampCVar> AllowCVar;
	TUniquePtr<FScopedServerFrameStampCVar> StampCVar;

	static IReplicatedMovementHandler* InstallHandler(UWorld* World, IReplicatedMovementHandler& Handler)
	{
		IReplicatedMovementHandler* Displaced = World->GetReplicatedMovementHandler();
		if (Displaced != nullptr)
		{
			World->ClearReplicatedMovementHandler(Displaced);
		}
		World->SetReplicatedMovementHandler(&Handler);
		return Displaced;
	}

	static void UninstallHandler(UWorld* World, IReplicatedMovementHandler& Handler, IReplicatedMovementHandler* Displaced)
	{
		if (World == nullptr)
		{
			return;
		}
		World->ClearReplicatedMovementHandler(&Handler);
		if (Displaced != nullptr)
		{
			World->SetReplicatedMovementHandler(Displaced);
		}
	}

	FTestEntity CreateServerEntity(const FTransform& InitialLocalTransform = FTransform::Identity)
	{
		FTestEntity Result;
		Result.Entity = NewObject<verse::entity>(ServerContext.World);
		Result.Entity->CreateComponentNative<verse::replication_component>()->SetAlwaysRelevant(true);
		Result.TransformComponent = Result.Entity->GetOrCreateComponentByType<verse::transform_component>();
		Result.TransformComponent->SetLocalFTransform(InitialLocalTransform);

		ServerSimulation->AddEntitiesNative({ Result.Entity });

		return Result;
	}

	/** A replicated child of Parent with its own transform. */
	FTestEntity CreateServerChild(const FTestEntity& Parent, const FTransform& InitialLocalTransform)
	{
		FTestEntity Result;
		Result.Entity = NewObject<verse::entity>(ServerContext.World);
		Result.Entity->CreateComponentNative<verse::replication_component>()->SetAlwaysRelevant(true);
		Result.TransformComponent = Result.Entity->GetOrCreateComponentByType<verse::transform_component>();
		Result.TransformComponent->SetLocalFTransform(InitialLocalTransform);

		Parent.Entity->AddEntitiesNative({ Result.Entity });

		return Result;
	}

	FTestEntity FindClientEntity(const FTestEntity& ServerEntity) const
	{
		FTestEntity Result;
		Result.Entity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity.Entity, ClientId);
		if (Result.Entity)
		{
			Result.TransformComponent = Result.Entity->GetComponentByType<verse::transform_component>();
		}
		return Result;
	}

	static FStampState ReadStampState(UWorld* World, const verse::entity* Entity)
	{
		FStampState State;
		const UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(World);
		const UEngineReplicationBridge* Bridge = UE::Net::FReplicationSystemUtil::GetEngineReplicationBridge(World);
		const UE::Net::FNetRefHandle Handle = (Bridge != nullptr && Entity != nullptr) ? Bridge->GetReplicatedRefHandle(Entity) : UE::Net::FNetRefHandle::GetInvalid();
		if (ReplicationSystem != nullptr && Handle.IsValid())
		{
			State.bResolved = true;
			State.bReplicatesStamp = ReplicationSystem->IsReplicatingServerFrameStamp(Handle);
			State.ServerFrame = ReplicationSystem->GetServerFrameStamp(Handle);
		}
		return State;
	}

	FStampState ReadServer(const FTestEntity& ServerEntity) const
	{
		return ReadStampState(ServerContext.World, ServerEntity.Entity);
	}

	FStampState ReadClient(const FTestEntity& ClientEntity) const
	{
		return ReadStampState(ClientContext.World, ClientEntity.Entity);
	}

	static bool IsAt(const FTestEntity& Entity, const FTransform& Transform)
	{
		return Entity.TransformComponent != nullptr && Entity.TransformComponent->GetLocalFTransform().Equals(Transform);
	}

END_DEFINE_SPEC(FEntityReplication_ServerFrameStamp)

void FEntityReplication_ServerFrameStamp::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ClientId = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);

		ServerHandler = FServerFrameStampTestHandler();
		ClientHandler = FServerFrameStampTestHandler();
		DisplacedServerHandler = InstallHandler(ServerContext.World, ServerHandler);
		DisplacedClientHandler = InstallHandler(ClientContext.World, ClientHandler);

		// Set after the worlds exist: their init mirrors cadence.Enable onto the stamp cvar.
		AllowCVar = MakeUnique<FScopedServerFrameStampCVar>(TEXT("SceneGraph.Transform.AllowServerFrameStamp"));
		StampCVar = MakeUnique<FScopedServerFrameStampCVar>(TEXT("SceneGraph.Transform.StampReplicatedServerFrame"));
		AllowCVar->Set(true);
		StampCVar->Set(false);
	});

	AfterEach([this]()
	{
		AllowCVar.Reset();
		StampCVar.Reset();

		UninstallHandler(ServerContext.World, ServerHandler, DisplacedServerHandler);
		UninstallHandler(ClientContext.World, ClientHandler, DisplacedClientHandler);
		DisplacedServerHandler = nullptr;
		DisplacedClientHandler = nullptr;

		TestWorld = nullptr;
		ServerSimulation = nullptr;

		SetupNetTests.AfterEach();
	});

	It("Has both cvars", [this]()
	{
		ENTITY_TEST_TRUE(TEXT("SceneGraph.Transform.AllowServerFrameStamp exists"), AllowCVar->IsValid());
		ENTITY_TEST_TRUE(TEXT("SceneGraph.Transform.StampReplicatedServerFrame exists"), StampCVar->IsValid());
	});

	It("Stamps an entity that started replicating while stamping was off, once stamping turns on", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;

		FTestEntity ServerEntity = CreateServerEntity();
		TestWorld->TickAll();

		FTestEntity ClientEntity = FindClientEntity(ServerEntity);
		ENTITY_TEST_NOT_NULL(TEXT("Client transform component exists"), ClientEntity.TransformComponent);

		const FStampState ServerState = ReadServer(ServerEntity);
		const FStampState ClientState = ReadClient(ClientEntity);
		ENTITY_TEST_TRUE(TEXT("Server and client resolve the entity's handle"), ServerState.bResolved && ClientState.bResolved);
		ENTITY_TEST_TRUE(TEXT("Server: the entity can carry a stamp while stamping is off"), ServerState.bReplicatesStamp);
		ENTITY_TEST_TRUE(TEXT("Client: the entity can carry a stamp while stamping is off"), ClientState.bReplicatesStamp);

		const FTransform UnstampedTransform(FVector(100.0, 0.0, 0.0));
		ServerEntity.TransformComponent->SetLocalFTransform(UnstampedTransform);
		ENTITY_TEST_EQUAL(TEXT("Server: a write while stamping is off sets no stamp"), ReadServer(ServerEntity).ServerFrame, INDEX_NONE);

		TestWorld->TickAll();
		ENTITY_TEST_TRUE(TEXT("Client applies the unstamped transform"), IsAt(ClientEntity, UnstampedTransform));

		StampCVar->Set(true);

		const FTransform StampedTransform(FVector(200.0, 0.0, 0.0));
		ServerEntity.TransformComponent->SetLocalFTransform(StampedTransform);
		ENTITY_TEST_EQUAL(TEXT("Server: a write after stamping turns on sets the handler frame"), ReadServer(ServerEntity).ServerFrame, TestFrame);

		TestWorld->TickAll();
		ENTITY_TEST_LARGER_THAN(TEXT("Client: the handler receives the stamped transform with the server frame"), ClientHandler.CountReceived(ClientEntity.TransformComponent, TestFrame), 0);
		ENTITY_TEST_TRUE(TEXT("Client applies the stamped transform the handler did not claim"), IsAt(ClientEntity, StampedTransform));
	});

	It("Clears the stamp on the first write after stamping turns off", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;
		StampCVar->Set(true);

		FTestEntity ServerEntity = CreateServerEntity();
		TestWorld->TickAll();

		FTestEntity ClientEntity = FindClientEntity(ServerEntity);
		ENTITY_TEST_NOT_NULL(TEXT("Client transform component exists"), ClientEntity.TransformComponent);

		ServerEntity.TransformComponent->SetLocalFTransform(FTransform(FVector(100.0, 0.0, 0.0)));
		ENTITY_TEST_EQUAL(TEXT("Server: a write while stamping is on sets the handler frame"), ReadServer(ServerEntity).ServerFrame, TestFrame);
		TestWorld->TickAll();

		StampCVar->Set(false);

		const FTransform UnstampedTransform(FVector(200.0, 0.0, 0.0));
		ServerEntity.TransformComponent->SetLocalFTransform(UnstampedTransform);
		ENTITY_TEST_EQUAL(TEXT("Server: the first write after stamping turns off clears the stamp"), ReadServer(ServerEntity).ServerFrame, INDEX_NONE);

		// The client gate opens again before the unstamped write arrives, so a stale frame on the wire would reach the handler.
		StampCVar->Set(true);
		const int32 ReceivedBefore = ClientHandler.CountReceived(ClientEntity.TransformComponent);
		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Client applies the unstamped transform"), IsAt(ClientEntity, UnstampedTransform));
		ENTITY_TEST_EQUAL(TEXT("Client: the unstamped transform does not reach the handler"), ClientHandler.CountReceived(ClientEntity.TransformComponent), ReceivedBefore);
	});

	It("Restamps with the current frame when stamping turns back on", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;
		StampCVar->Set(true);

		FTestEntity ServerEntity = CreateServerEntity();
		TestWorld->TickAll();

		ServerEntity.TransformComponent->SetLocalFTransform(FTransform(FVector(100.0, 0.0, 0.0)));
		StampCVar->Set(false);
		ServerEntity.TransformComponent->SetLocalFTransform(FTransform(FVector(200.0, 0.0, 0.0)));
		ENTITY_TEST_EQUAL(TEXT("Server: stamping off cleared the stamp"), ReadServer(ServerEntity).ServerFrame, INDEX_NONE);

		StampCVar->Set(true);
		ServerHandler.CurrentFrame = OtherTestFrame;
		ServerEntity.TransformComponent->SetLocalFTransform(FTransform(FVector(300.0, 0.0, 0.0)));
		ENTITY_TEST_EQUAL(TEXT("Server: a write after stamping turns back on sets the new frame"), ReadServer(ServerEntity).ServerFrame, OtherTestFrame);

		TestWorld->TickAll();
		FTestEntity ClientEntity = FindClientEntity(ServerEntity);
		ENTITY_TEST_LARGER_THAN(TEXT("Client: the handler receives the new frame"), ClientHandler.CountReceived(ClientEntity.TransformComponent, OtherTestFrame), 0);
	});

	It("Stamps an entity whose transform was written before it started replicating", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;
		StampCVar->Set(true);

		FTestEntity ServerEntity = CreateServerEntity(FTransform(FVector(100.0, 0.0, 0.0)));
		TestWorld->TickAll();
		ENTITY_TEST_EQUAL(TEXT("Server: starting replication stamps the earlier write"), ReadServer(ServerEntity).ServerFrame, TestFrame);
	});

	It("Stamps a local transform written without the setter once ApplyWrittenLocalTransform applies it", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;
		StampCVar->Set(true);

		FTestEntity ServerEntity = CreateServerEntity();
		TestWorld->TickAll();

		FTestEntity ClientEntity = FindClientEntity(ServerEntity);
		ENTITY_TEST_NOT_NULL(TEXT("Client transform component exists"), ClientEntity.TransformComponent);

		// Live edit writes the property directly, as this does, so the frame stamp has to come from applying it
		ServerHandler.CurrentFrame = OtherTestFrame;
		const FTransform Written(FQuat(FVector::UpVector, UE_HALF_PI), FVector(100.0, 200.0, 300.0), FVector(2.0, 2.0, 2.0));
		FEntityTestHelpers::WriteLocalTransformProperty(*this, ServerEntity.TransformComponent, Written);
		ServerEntity.TransformComponent->ApplyWrittenLocalTransform();
		ENTITY_TEST_EQUAL(TEXT("Server: applying the write sets the handler frame"), ReadServer(ServerEntity).ServerFrame, OtherTestFrame);
		ENTITY_TEST_TRUE(TEXT("Server: the global transform follows the write"), ServerEntity.TransformComponent->GetGlobalFTransform().Equals(Written));

		TestWorld->TickAll();
		ENTITY_TEST_LARGER_THAN(TEXT("Client: the handler receives the write with the server frame"), ClientHandler.CountReceived(ClientEntity.TransformComponent, OtherTestFrame), 0);
		ENTITY_TEST_TRUE(TEXT("Client receives the write"), IsAt(ClientEntity, Written));
		// The local transform holds what Iris wrote even when nothing applied it, so the global transform is the check
		ENTITY_TEST_TRUE(TEXT("Client applies the write"), ClientEntity.TransformComponent->GetGlobalFTransform().Equals(Written));
	});

	It("Sets no stamp while the handler has no frame", [this]()
	{
		StampCVar->Set(true);

		FTestEntity ServerEntity = CreateServerEntity();
		TestWorld->TickAll();

		ServerEntity.TransformComponent->SetLocalFTransform(FTransform(FVector(100.0, 0.0, 0.0)));
		ENTITY_TEST_EQUAL(TEXT("Server: a write without a handler frame sets no stamp"), ReadServer(ServerEntity).ServerFrame, INDEX_NONE);
	});

	It("Carries no stamp when AllowServerFrameStamp is off, even with stamping on", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;
		AllowCVar->Set(false);
		StampCVar->Set(true);

		FTestEntity ServerEntity = CreateServerEntity();
		TestWorld->TickAll();

		FTestEntity ClientEntity = FindClientEntity(ServerEntity);
		ENTITY_TEST_NOT_NULL(TEXT("Client transform component exists"), ClientEntity.TransformComponent);
		ENTITY_TEST_FALSE(TEXT("Server: the entity cannot carry a stamp"), ReadServer(ServerEntity).bReplicatesStamp);
		ENTITY_TEST_FALSE(TEXT("Client: the entity cannot carry a stamp"), ReadClient(ClientEntity).bReplicatesStamp);

		const FTransform MovedTransform(FVector(100.0, 0.0, 0.0));
		ServerEntity.TransformComponent->SetLocalFTransform(MovedTransform);
		ENTITY_TEST_EQUAL(TEXT("Server: a write sets no stamp"), ReadServer(ServerEntity).ServerFrame, INDEX_NONE);

		TestWorld->TickAll();
		ENTITY_TEST_TRUE(TEXT("Client applies the transform"), IsAt(ClientEntity, MovedTransform));
		ENTITY_TEST_EQUAL(TEXT("Client: the transform does not reach the handler"), ClientHandler.CountReceived(ClientEntity.TransformComponent), 0);
	});

	It("Keeps the eligibility an entity started replicating with when AllowServerFrameStamp changes", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;

		FTestEntity EligibleEntity = CreateServerEntity();
		TestWorld->TickAll();

		AllowCVar->Set(false);
		FTestEntity IneligibleEntity = CreateServerEntity();
		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Server: the entity that started replicating while allowed can carry a stamp"), ReadServer(EligibleEntity).bReplicatesStamp);
		ENTITY_TEST_FALSE(TEXT("Server: the entity that started replicating while not allowed cannot carry a stamp"), ReadServer(IneligibleEntity).bReplicatesStamp);

		AllowCVar->Set(true);
		StampCVar->Set(true);
		EligibleEntity.TransformComponent->SetLocalFTransform(FTransform(FVector(100.0, 0.0, 0.0)));
		IneligibleEntity.TransformComponent->SetLocalFTransform(FTransform(FVector(100.0, 0.0, 0.0)));

		ENTITY_TEST_EQUAL(TEXT("Server: the eligible entity is stamped"), ReadServer(EligibleEntity).ServerFrame, TestFrame);
		ENTITY_TEST_FALSE(TEXT("Server: allowing the stamp later does not make the ineligible entity carry one"), ReadServer(IneligibleEntity).bReplicatesStamp);
		ENTITY_TEST_EQUAL(TEXT("Server: the ineligible entity is not stamped"), ReadServer(IneligibleEntity).ServerFrame, INDEX_NONE);

		TestWorld->TickAll();
		FTestEntity ClientEligible = FindClientEntity(EligibleEntity);
		FTestEntity ClientIneligible = FindClientEntity(IneligibleEntity);
		ENTITY_TEST_LARGER_THAN(TEXT("Client: the handler receives the eligible entity's frame"), ClientHandler.CountReceived(ClientEligible.TransformComponent, TestFrame), 0);
		ENTITY_TEST_EQUAL(TEXT("Client: the ineligible entity's transform does not reach the handler"), ClientHandler.CountReceived(ClientIneligible.TransformComponent), 0);
	});

	It("Keeps its local transform when the handler claims an Iris update under a moved parent", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;
		StampCVar->Set(true);

		FTestEntity ServerParent = CreateServerEntity();
		const FTransform ChildStart(FQuat::Identity, FVector(100.0, 0.0, 0.0), FVector(2.0, 2.0, 2.0));
		FTestEntity ServerChild = CreateServerChild(ServerParent, ChildStart);
		TestWorld->TickAll();

		FTestEntity ClientParent = FindClientEntity(ServerParent);
		FTestEntity ClientChild = FindClientEntity(ServerChild);
		ENTITY_TEST_NOT_NULL(TEXT("Client parent transform component exists"), ClientParent.TransformComponent);
		ENTITY_TEST_NOT_NULL(TEXT("Client child transform component exists"), ClientChild.TransformComponent);

		// Read ahead of the parent's move: a getter re-evaluates a pending parent change, which the net receive never does.
		const FTransform ChildLocal = ClientChild.TransformComponent->GetLocalFTransform();
		ENTITY_TEST_TRUE(TEXT("Client: the child starts at its replicated local transform"), ChildLocal.Equals(ChildStart));

		// The server writes the child under a frame of its own, so the handler's record tells this update from the first one.
		ServerHandler.CurrentFrame = OtherTestFrame;
		ServerChild.TransformComponent->SetLocalFTransform(FTransform(FQuat::Identity, FVector(200.0, 0.0, 0.0), FVector(3.0, 3.0, 3.0)));

		// The parent moves, and the child's global transform waits for the next transform pass, which runs after the net receive.
		const FTransform ParentMove(FVector(0.0, 500.0, 0.0));
		ClientParent.TransformComponent->SetLocalFTransform(ParentMove);

		// Iris writes the update over the child's local transform before the handler is asked, so a claim puts back the one it replaced.
		ClientHandler.bClaims = true;
		TestWorld->TickAll();
		ClientHandler.bClaims = false;
		ENTITY_TEST_LARGER_THAN(TEXT("Client: the handler received the Iris update"), ClientHandler.CountReceived(ClientChild.TransformComponent, OtherTestFrame), 0);

		const FTransform ClaimedLocal = ClientChild.TransformComponent->GetLocalFTransform();
		TestTrue(FString::Printf(TEXT("Client: the claimed update leaves the child at the local transform it had, scale included (expected %s, actual %s)"), *ChildLocal.ToString(), *ClaimedLocal.ToString()), ClaimedLocal.Equals(ChildLocal));
	});

	It("Keeps the local transform when the handler claims a payload copy under a moved parent", [this]()
	{
		ServerHandler.CurrentFrame = TestFrame;
		StampCVar->Set(true);

		FTestEntity ServerParent = CreateServerEntity();
		FTestEntity ServerChild = CreateServerChild(ServerParent, FTransform(FVector(100.0, 0.0, 0.0)));
		TestWorld->TickAll();

		FTestEntity ClientParent = FindClientEntity(ServerParent);
		FTestEntity ClientChild = FindClientEntity(ServerChild);
		ENTITY_TEST_NOT_NULL(TEXT("Client parent transform component exists"), ClientParent.TransformComponent);
		ENTITY_TEST_NOT_NULL(TEXT("Client child transform component exists"), ClientChild.TransformComponent);

		// Read ahead of the parent's move:
		// a getter re-evaluates a pending parent change, which the payload's listener never does.
		const FTransform ChildLocal = ClientChild.TransformComponent->GetLocalFTransform();
		ENTITY_TEST_TRUE(TEXT("Client: the child starts at its replicated local transform"), ChildLocal.Equals(FTransform(FVector(100.0, 0.0, 0.0))));
		// Another value than the child holds, so a copy applied despite the claim would show.
		const FVTransform PayloadCopy = VerseSpatialMath::CreateFromFTransform(FTransform(FVector(300.0, 0.0, 0.0)));

		// The parent moves, and the child's global transform waits for the next transform pass.
		const FTransform ParentMove(FVector(0.0, 500.0, 0.0));
		ClientParent.TransformComponent->SetLocalFTransform(ParentMove);

		// The payload hands its copy over by value, so a claim leaves nothing to restore.
		// Its frame is one no Iris delivery carried, so the handler's count under it is this copy alone.
		ENTITY_TEST_EQUAL(TEXT("Client: nothing reached the handler under the copy's frame before it"),
			ClientHandler.CountReceived(ClientChild.TransformComponent, OtherTestFrame), 0);
		ClientHandler.bClaims = true;
		ClientChild.TransformComponent->ReceiveReplicatedLocalTransform(OtherTestFrame, PayloadCopy);
		ClientHandler.bClaims = false;
		ENTITY_TEST_EQUAL(TEXT("Client: the handler received the payload copy"), ClientHandler.CountReceived(ClientChild.TransformComponent, OtherTestFrame), 1);
		ENTITY_TEST_TRUE(TEXT("Client: the claimed copy leaves the child's local transform alone"), IsAt(ClientChild, ChildLocal));

		TestWorld->TickAll();
		ENTITY_TEST_TRUE(TEXT("Client: the child follows its parent"), ClientChild.TransformComponent->GetGlobalFTransform().Equals(ChildLocal * ParentMove));
	});

	It("Reads where an entity is drawn from the handler", [this]()
	{
		FTestEntity Parent = CreateServerEntity(FTransform(FVector(100.0, 0.0, 0.0)));
		// No transform of its own: it is where its parent is, and drawn where its parent is drawn.
		verse::entity* Child = NewObject<verse::entity>(ServerContext.World);
		Parent.Entity->AddEntitiesNative({ Child });
		const FTransform Simulated = Parent.TransformComponent->GetGlobalFTransform();
		const FTransform DrawnAt(FQuat(FVector::UpVector, UE_HALF_PI), FVector(100.0, 250.0, 0.0));

		ENTITY_TEST_TRUE(TEXT("An entity the handler draws where it is simulated reads its global transform"), UE::SceneGraphAPI::GetRenderGlobalFTransform(Parent.Entity).Equals(Simulated));

		ServerHandler.DrawnElsewhere = Parent.TransformComponent;
		ServerHandler.DrawnAt = DrawnAt;
		ENTITY_TEST_TRUE(TEXT("An entity the handler draws elsewhere reads where that is"), UE::SceneGraphAPI::GetRenderGlobalFTransform(Parent.Entity).Equals(DrawnAt));
		ENTITY_TEST_TRUE(TEXT("An entity without a transform is drawn where its parent is"), UE::SceneGraphAPI::GetRenderGlobalFTransform(Child).Equals(DrawnAt));
	});
}

}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
