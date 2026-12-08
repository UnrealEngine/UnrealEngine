// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySimulation.Simulation.gen.h"
#include "EntityTestUtils.h"
#include "Player/VersePlayer.h"
#include "SimulationEntity.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Templates/UniquePtr.h"
#include "Tests/EnsureScope.h"
#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR && WITH_AUTOMATION_WORKER

namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FPlayerIsLocal, "SceneGraph.Player(EditorOnly).IsLocal", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FSetupEntityNetTests SetupNetTests;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;
	TArray<int32> ClientIds;
	TUniquePtr<FEnsureScopeNoBreak> SubObjectListEnsure;

	static bool IsLocal(verse::player* Player)
	{
		return verse::Simulation::operator_U_2eIsLocal_U(Player).IsSet();
	}

	verse::player* GetServerPlayer(int32 ClientId)
	{
		return verse::player::GetPlayerForController(TestWorld->Server.GetWorld(), TestWorld->GetServerPlayerControllerOfClient(ClientId));
	}

	/** The copy of a server player that replication created on a client, found by its replication handle. */
	verse::player* GetClientCopy(verse::player* ServerPlayer, int32 ClientId)
	{
		const UObjectReplicationBridge* ServerBridge = TestWorld->Server.GetTestContext().IrisRepBridge;
		UObjectReplicationBridge* ClientBridge = TestWorld->Clients[ClientId].GetTestContext().IrisRepBridge;
		if (ServerBridge == nullptr || ClientBridge == nullptr)
		{
			return nullptr;
		}
		const UE::Net::FNetRefHandle Handle = ServerBridge->GetReplicatedRefHandle(ServerPlayer);
		return Handle.IsValid() ? Cast<verse::player>(ClientBridge->GetReplicatedObject(Handle)) : nullptr;
	}

	/** Whether both clients connected, so ClientIds holds two valid client indices. */
	bool HasClients()
	{
		return TestTrue(TEXT("Both clients connect"), ClientIds.Num() == 2 && !ClientIds.Contains(INDEX_NONE));
	}

	/**
	 * Ticks until every client holds a copy of every player with its replicated net id, and the player state of its own
	 * controller has arrived. The copy's controller link is not waited for: IsLocal answers from the net id without it.
	 */
	bool WaitForPlayersOnClients()
	{
		return TestWorld->TickAllUntil([this]()
		{
			for (const int32 ServerSideOf : ClientIds)
			{
				verse::player* ServerPlayer = GetServerPlayer(ServerSideOf);
				if (ServerPlayer == nullptr)
				{
					return false;
				}
				for (const int32 ClientId : ClientIds)
				{
					verse::player* ClientCopy = GetClientCopy(ServerPlayer, ClientId);
					if (ClientCopy == nullptr || !ClientCopy->GetNetId().IsValid())
					{
						return false;
					}
				}
			}
			for (const int32 ClientId : ClientIds)
			{
				const APlayerController* LocalController = TestWorld->Clients[ClientId].GetWorld()->GetFirstPlayerController();
				if (LocalController == nullptr || LocalController->PlayerState == nullptr)
				{
					return false;
				}
			}
			return true;
		});
	}

	/** Checks on every client that IsLocal succeeds for its own player's copy and fails for the others. */
	void ExpectOwnPlayerIsLocal(const TCHAR* When)
	{
		for (const int32 ClientId : ClientIds)
		{
			TestEqual(TEXT("The client world is a client"), TestWorld->Clients[ClientId].GetWorld()->GetNetMode(), NM_Client);
			for (const int32 OwnerId : ClientIds)
			{
				verse::player* ClientCopy = GetClientCopy(GetServerPlayer(OwnerId), ClientId);
				if (!TestNotNull(FString::Printf(TEXT("Client %d has the player of client %d"), ClientId, OwnerId), ClientCopy))
				{
					continue;
				}
				if (OwnerId == ClientId)
				{
					TestTrue(FString::Printf(TEXT("%s, IsLocal succeeds on client %d for its own player"), When, ClientId), IsLocal(ClientCopy));
				}
				else
				{
					TestFalse(FString::Printf(TEXT("%s, IsLocal fails on client %d for the player of client %d"), When, ClientId, OwnerId), IsLocal(ClientCopy));
				}
			}
		}
	}
END_DEFINE_SPEC(FPlayerIsLocal)

void FPlayerIsLocal::Define()
{
	BeforeEach([this]()
	{
		// The harness clients' local players have neither a CommonUI viewport client nor an input component, which these plugins log as errors.
		AddExpectedMessagePlain(TEXT("CommonGameViewportClient"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
		AddExpectedMessagePlain(TEXT("Null player input"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.AddTempCVar(TEXT("net.SubObjects.DefaultUseSubObjectReplicationList"), 1);
		// Actor defaults read that setting at startup, so where the config does not set it Iris fails this ensure for the first actor it replicates.
		SubObjectListEnsure = MakeUnique<FEnsureScopeNoBreak>([](const FEnsureHandlerArgs& Args)
		{
			return Args.Message != nullptr && FCString::Strstr(Args.Message, TEXT("does not replicate subobjects using the registered SubObjectsLists")) != nullptr;
		});
		SetupNetTests.BeforeEach();
		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld);
		ClientIds = { TestWorld->ConnectNewClient(), TestWorld->ConnectNewClient() };
		TestWorld->TickAll();
	});

	AfterEach([this]()
	{
		TestWorld->TickAll();
		TestWorld = nullptr;
		ClientIds.Reset();
		SetupNetTests.AfterEach();
		SubObjectListEnsure.Reset();
	});

	It("Fails for every player on a dedicated server", [this]()
	{
		if (!HasClients())
		{
			return;
		}
		TestEqual(TEXT("The server is dedicated"), TestWorld->Server.GetWorld()->GetNetMode(), NM_DedicatedServer);
		for (const int32 ClientId : ClientIds)
		{
			verse::player* ServerPlayer = GetServerPlayer(ClientId);
			if (TestNotNull(FString::Printf(TEXT("The server has the player of client %d"), ClientId), ServerPlayer))
			{
				TestFalse(FString::Printf(TEXT("IsLocal fails on the server for the player of client %d"), ClientId), IsLocal(ServerPlayer));
			}
		}
	});

	It("Succeeds on a client for its own player and fails for every other player", [this]()
	{
		if (!HasClients() || !TestTrue(TEXT("Every client receives every player"), WaitForPlayersOnClients()))
		{
			return;
		}
		ExpectOwnPlayerIsLocal(TEXT("Once every player has arrived"));
	});

	It("Answers from the net id on a client before its player is linked to its controller", [this]()
	{
		if (!HasClients() || !TestTrue(TEXT("Every client receives every player"), WaitForPlayersOnClients()))
		{
			return;
		}
		// A copy whose net id replicated before the player state of that id has no controller link, and nothing makes one
		// until the simulation subsystem's fixup runs. Each copy is put in that state.
		for (const int32 ClientId : ClientIds)
		{
			for (const int32 OwnerId : ClientIds)
			{
				if (verse::player* ClientCopy = GetClientCopy(GetServerPlayer(OwnerId), ClientId))
				{
					ClientCopy->SetController(nullptr);
					TestNull(FString::Printf(TEXT("The copy of the player of client %d on client %d has no controller link"), OwnerId, ClientId), ClientCopy->GetPlayerController());
				}
			}
		}
		ExpectOwnPlayerIsLocal(TEXT("With no controller link"));
	});
}

} // namespace FEntityTest

#endif // WITH_EDITOR && WITH_AUTOMATION_WORKER
