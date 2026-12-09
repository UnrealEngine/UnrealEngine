// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSimulationSubsystem.h"
#include "Agent/VerseAgent.h"
#include "Engine/Level.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameState.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "Player/VersePlayer.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "ISolarisModule.h"
#include "IVersePredictsModule.h"
#include "UObject/ObjectPtr.h"
#include "VerseVM/VVMPersistence.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseSimulationSubsystem)

DEFINE_LOG_CATEGORY(LogVerseSimulationSubsystem);

TAutoConsoleVariable<bool> CVarInsertAgentsIntoSimulation(TEXT("verse.SceneGraph.InsertAgentsIntoSimulation"),
	true, TEXT("Insert agents into the scene graph below the simulation entity."), ECVF_Default);

bool CVar_BlockAgentIfNoNetId = true;
FAutoConsoleVariableRef CVarBlockAgentIfNoNetId(TEXT("verse.SceneGraph.BlockAgentIfNoNetId"), CVar_BlockAgentIfNoNetId, TEXT(""));

bool CVar_BlockAgentIfNotAuthority = true;
FAutoConsoleVariableRef CVarBlockAgentIfNotAuthority(TEXT("verse.SceneGraph.BlockAgentIfNotAuthority"), CVar_BlockAgentIfNotAuthority, TEXT(""));

bool CVar_AttemptToFindExistingAgents = true;
FAutoConsoleVariableRef CVarAttemptToFindExistingAgents(TEXT("verse.SceneGraph.AttemptToFindExistingAgents"), CVar_AttemptToFindExistingAgents, TEXT(""));

bool CVar_CheckNetIdMapOnLogout = true;
FAutoConsoleVariableRef CVarCheckNetIdMapOnLogout(TEXT("verse.SceneGraph.CheckNetIdMapOnLogout"), CVar_CheckNetIdMapOnLogout, TEXT(""));

bool CVar_ReplicateAgents = true;
FAutoConsoleVariableRef CVarReplicateAgents(TEXT("verse.SceneGraph.ReplicateAgents"), CVar_ReplicateAgents, TEXT(""));

bool CVar_FixupReplicateAgentController = true;
FAutoConsoleVariableRef CVarFixupReplicateAgentController(TEXT("verse.SceneGraph.FixupReplicateAgentController"), CVar_FixupReplicateAgentController, TEXT(""));

bool CVar_EnableAIAgentReplication = true;
FAutoConsoleVariableRef CVarEnableAIAgentReplication(TEXT("verse.SceneGraph.EnableAIAgentReplication"), CVar_EnableAIAgentReplication, TEXT(""));

namespace
{
	void FixupAgentController(verse::agent* Agent, AController* Controller, const FUniqueNetIdRepl ControllerNetId)
	{
		// @note: There are replication race conditions with agent::OnWorldOrNetIdChanged causing it's controller to 
		// not be set on the client. Applying a fixup here if we have found an agent without a controller 
		// and either have a controller or a net id

		if (!CVar_FixupReplicateAgentController)
		{
			return;
		}

		if (!Agent || Agent->GetController() != nullptr)
		{
			return;
		}

		// @note: This is only an issue w/ the Controller, do not have to fixup the net id on the agent
		// since that is setup as variable replication on the agent directly so authoritative by the server.

		if (Controller)
		{
			Agent->SetController(Controller);
		}
		else if (ControllerNetId.IsValid() && ensure(Agent->GetNetId() == ControllerNetId))
		{
			UWorld* LocalWorld = Agent->GetWorld();
			if (LocalWorld && LocalWorld->GetNetMode() == NM_Client)
			{
				if (AGameStateBase* GameState = LocalWorld->GetGameState())
				{
					if (APlayerState* PlayerState = GameState->GetPlayerStateFromUniqueNetId(ControllerNetId))
					{
						Agent->SetController(PlayerState->GetOwningController());
					}
				}
			}
		}
	}
}


UVerseSimulationSubsystem* UVerseSimulationSubsystem::GetFromWorld(const UWorld* World)
{
	UVerseSimulationSubsystem* Subsystem = nullptr;

	if (World)
	{
		Subsystem = UWorld::GetSubsystem<UVerseSimulationSubsystem>(World);
	}

	if (!Subsystem && World)
	{
		if (World->PersistentLevel && World->PersistentLevel->OwningWorld)
		{
			Subsystem = UWorld::GetSubsystem<UVerseSimulationSubsystem>(World->PersistentLevel->OwningWorld);
		}
	}

	return Subsystem;
}

void UVerseSimulationSubsystem::AddAgentToSimulationEntity(TNonNullPtr<verse::agent> Agent)
{
	if (!CVarInsertAgentsIntoSimulation.GetValueOnAnyThread() || GetWorld()->IsNetMode(NM_Client))
	{
		return;
	}

	verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(GetWorld());
	if (SimulationEntity && SimulationEntity != Agent->GetParentNative())
	{
		ensure(SimulationEntity->AddEntitiesNative({ Agent }));
		OnPostAgentJoinSimulation.Broadcast(Agent);
	}
}

void UVerseSimulationSubsystem::RemoveAgentFromSimulationEntity(TNonNullPtr<verse::agent> Agent)
{
	UWorld* World = GetWorld();
	if (!World || World->IsNetMode(NM_Client) || World->bIsTearingDown)
	{
		return;
	}

	const verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (SimulationEntity && SimulationEntity == Agent->GetParentNative())
	{
		OnPreAgentLeaveSimulation.Broadcast(Agent);
		ensure(Agent->RemoveFromParentNative());
	}
}

void UVerseSimulationSubsystem::ForEachActivePlayer(TFunctionRef<void(verse::player*)> Callback) const
{
	// Entries are not removed from TrackedAgents on logout.  Need to skip invalid or inactive players.
	for (const auto& Pair : TrackedAgents)
	{
		if (!Pair.Key.IsValid())
		{
			continue;
		}
		if (verse::player* Player = Cast<verse::player>(Pair.Value))
		{
			if (Player->IsActive())
			{
				Callback(Player);
			}
		}
	}
}

bool UVerseSimulationSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UVerseSimulationSubsystem::PostInitialize()
{
	Super::PostInitialize();
	
	OnGameModePostLoginEventHandle = FGameModeEvents::OnGameModePostLoginEvent().AddUObject(
		this,
		&UVerseSimulationSubsystem::OnGameModePostLoginEvent);
	OnGameModeLogoutEventHandle = FGameModeEvents::OnGameModeLogoutEvent().AddUObject(
		this,
		&UVerseSimulationSubsystem::OnGameModeLogoutEvent);
}

void UVerseSimulationSubsystem::PreDeinitialize()
{
	FGameModeEvents::OnGameModePostLoginEvent().Remove(OnGameModePostLoginEventHandle);
	FGameModeEvents::OnGameModeLogoutEvent().Remove(OnGameModeLogoutEventHandle);
	
	Super::PreDeinitialize();
}

void UVerseSimulationSubsystem::AssignAgentToUser(TNonNullPtr<verse::agent> Agent, const FUniqueNetIdRepl& UniqueId)
{
	if (!ensure(UniqueId.IsValid()))
	{
		return;
	}

	verse::user* User = nullptr;
	if (TObjectPtr<UObject>* ExistingUser = TrackedUsers.Find(UniqueId))
	{
		User = CastChecked<verse::user>(ExistingUser->Get());
	}
	else
	{
		User = NewObject<verse::user>(this);
		User->Initialize(UniqueId);
		TrackedUsers.Emplace(UniqueId, User);
	}

	Agent->SetUser(User, UniqueId);
}

verse::agent* UVerseSimulationSubsystem::CreateAgent(const TSubclassOf<UBaseEntity> AgentClass, AController* Controller, FName BaseName)
{
	// Agents with a controller are named after it. Without a controller, BaseName may be shared (NPCs from one template), so make it unique.
	const FName AgentName = Controller ? Controller->GetFName()
		: (BaseName.IsNone() ? NAME_None : MakeUniqueObjectName(this, AgentClass, BaseName));
	const bool bIsPlayer = AgentClass->IsChildOf<verse::player>();
	verse::agent* NewAgent = Cast<verse::agent>(NewObject<UBaseEntity>(this, AgentClass, AgentName));
	NewAgent->MarkAsEngineManaged();

	if (CVar_ReplicateAgents)
	{
		const UWorld* World = GetWorld();
		const UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;

		// Entities can't replicate without Iris
		if (NetDriver && NetDriver->IsUsingIrisReplication())
		{
			verse::replication_component* ReplicationComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(NewAgent);

			// AI agents should not be replicated by default
			if (!CVar_EnableAIAgentReplication && !bIsPlayer)
			{
				ReplicationComponent->SetReplicationEnabled(false);
			}
		}
	}

	NewAgent->SetController(Controller);
	return NewAgent;
}

verse::agent* UVerseSimulationSubsystem::CreateAgentWithoutController(FName BaseName)
{
	const UWorld* World = GetWorld();
	if (!World || World->IsNetMode(NM_Client))
	{
		return nullptr;
	}

	return CreateAgent(verse::agent::StaticClass(), nullptr, BaseName);
}

bool UVerseSimulationSubsystem::BindNonPlayerAgentToController(verse::agent& Agent, AController* Controller)
{
	const UWorld* World = GetWorld();
	if (!Controller || !World || World->IsNetMode(NM_Client))
	{
		return false;
	}

	// Players are matched to their agent by unique net id, which this would bypass.
	if (Cast<APlayerController>(Controller) || Agent.IsA<verse::player>())
	{
		return false;
	}

	if (const TObjectPtr<UBaseEntity>* TrackedAgent = TrackedAgents.Find(Controller))
	{
		return *TrackedAgent == &Agent;
	}

	const AController* CurrentController = Agent.GetController();
	if (CurrentController && CurrentController != Controller)
	{
		return false;
	}

	UE_LOGF(LogVerseSimulationSubsystem, Log, "BindNonPlayerAgentToController: Binding agent %ls to controller %ls", *GetNameSafe(&Agent), *GetNameSafe(Controller));

	Agent.SetController(Controller);
	TrackedAgents.Emplace(Controller, &Agent);
	return true;
}

// Compatibility Note: Currently all agents are in the Root Simulation, but this wont hold in the future when there might be one agent per simulation.
verse::agent* UVerseSimulationSubsystem::TryFindAgentInRootSimulation(const FUniqueNetIdRepl& InNetId, const AController* InController) const
{
	UWorld* World = GetWorld();

	if (!World)
	{
		return nullptr;
	}

	TArray<TNonNullPtr<verse::entity>> Children;
	ASimulationEntity::GetRootSimulationEntity(World)->GetEntities(Children);
	for (TNonNullPtr<verse::entity> Child : Children)
	{
		if (verse::agent* Agent = Cast<verse::agent>(Child.Get()))
		{
			if ((InController != nullptr && Agent->GetController() == InController) ||
				(InNetId.IsValid() && Agent->GetNetId() == InNetId))
			{
				return Agent;
			}
		}
	}

	return nullptr;
}

verse::agent* UVerseSimulationSubsystem::GetOrCreateAgentFromController(AController* Controller)
{
	if (Controller)
	{
		UWorld* World = GetWorld();

		// Only return an agent if it's in the graph (clients never create; server uses the original cache+create path below).
		if (CVar_ReplicateAgents && World && World->IsNetMode(NM_Client))
		{
			const FUniqueNetIdRepl ControllerNetId = (Controller->PlayerState) ? Controller->PlayerState->GetUniqueId() : FUniqueNetIdRepl();
			if (verse::agent* FoundAgent = TryFindAgentInRootSimulation(ControllerNetId, Controller))
			{
				
				FixupAgentController(FoundAgent, Controller, ControllerNetId);
				return FoundAgent;
			}

			UE_LOGF(LogVerseSimulationSubsystem, Verbose, "GetOrCreateAgentFromController: Unable to find an agent on the client for controller %ls", *GetNameSafe(Controller));
			return nullptr;
		}

		if (CVar_BlockAgentIfNoNetId)
		{
			if (Cast<APlayerController>(Controller) != nullptr && (!Controller->PlayerState || !Controller->PlayerState->GetUniqueId().IsValid()))
			{
				// Can't get an verse::player before their unique net id is valid
				UE_LOGF(LogVerseSimulationSubsystem, Verbose, "GetOrCreateAgentFromController: Can't get an verse::player before their unique net id is valid. %ls", *GetNameSafe(Controller));
				return nullptr;
			}
		}

		const FUniqueNetIdRepl UniqueId = Controller->PlayerState ? Controller->PlayerState->GetUniqueId() : FUniqueNetIdRepl();

		// Returning players might have a different controller but the same UniqueId, so hit the id cache first.
		if (CVar_AttemptToFindExistingAgents)
		{
			if (TObjectPtr<UBaseEntity>* AgentById = TrackedAgentsByID.Find(UniqueId))
			{
				UE_LOGF(LogVerseSimulationSubsystem, VeryVerbose, "GetOrCreateAgentFromController: Found Existing agent %ls with id %ls", *GetNameSafe(Controller), *UniqueId.ToString());
				verse::agent* Agent = CastChecked<verse::agent>(*AgentById);
				ensure(UniqueId.IsValid()); // We cached an agent by an invalid ID in the lookup
				Agent->SetController(Controller); // Update the controller cache.
				return Agent;
			}
		}

		if (TObjectPtr<UBaseEntity>* AgentByController = TrackedAgents.Find(Controller))
		{
			UE_CLOGF(Cast<APlayerController>(Controller), LogVerseSimulationSubsystem, Log, "GetOrCreateAgentFromController: Found agent %ls with no id.", *GetNameSafe(Controller));
			return CastChecked<verse::agent>(*AgentByController);
		}
		else
		{
			if (CVar_BlockAgentIfNotAuthority && !Controller->HasAuthority())
			{
				return nullptr;
			}

			TSubclassOf<verse::agent> AgentClass = verse::agent::StaticClass();
			if (Cast<APlayerController>(Controller) != nullptr)
			{
				AgentClass = verse::player::StaticClass();
			}

			UE_LOGF(LogVerseSimulationSubsystem, Log, "GetOrCreateAgentFromController: Creating new agent %ls of class %ls", *GetNameSafe(Controller), *GetNameSafe(AgentClass));

			verse::agent* NewAgent = CreateAgent(AgentClass, Controller);
			if (!NewAgent)
			{
				return nullptr;
			}

			TrackedAgents.Emplace(Controller, NewAgent);

			if (UniqueId.IsValid())
			{
				AssignAgentToUser(NewAgent, UniqueId);
				TrackedAgentsByID.Emplace(UniqueId, NewAgent);
			}

			return NewAgent;
		}
	}
	return nullptr;
}

verse::agent* UVerseSimulationSubsystem::GetAgentFromController(AController* Controller) const
{
	if (!Controller)
	{
		return nullptr;
	}
	
	if (const TObjectPtr<UBaseEntity>* AgentByController = TrackedAgents.Find(Controller))
	{
		return CastChecked<verse::agent>(*AgentByController);
	}

	const FUniqueNetIdRepl UniqueId = Controller->PlayerState ? Controller->PlayerState->GetUniqueId() : FUniqueNetIdRepl();

	// A client only finds the agents replicated into the root simulation. FixupAgentController is skipped: it only repairs the
	// controller that the found agent caches, and GetOrCreateAgentFromController still does it.
	const UWorld* World = GetWorld();
	if (CVar_ReplicateAgents && World && World->IsNetMode(NM_Client))
	{
		return TryFindAgentInRootSimulation(UniqueId, Controller);
	}

	if (CVar_BlockAgentIfNoNetId && Cast<APlayerController>(Controller) != nullptr && !UniqueId.IsValid())
	{
		return nullptr;
	}

	if (CVar_AttemptToFindExistingAgents)
	{
		if (const TObjectPtr<UBaseEntity>* AgentById = TrackedAgentsByID.Find(UniqueId))
		{
			return CastChecked<verse::agent>(*AgentById);
		}
	}

	return nullptr;
}

verse::agent* UVerseSimulationSubsystem::GetOrCreateAgentFromUniqueNetId(const FUniqueNetIdRepl& UniqueId)
{
	if (!UniqueId.IsValid())
	{
		return nullptr;
	}

	UWorld* World = GetWorld();

	// Only return an agent if it's in the graph (clients never create; server uses the original cache+create path below).
	if (CVar_ReplicateAgents && World && World->IsNetMode(NM_Client))
	{
		if (verse::agent* FoundAgent = TryFindAgentInRootSimulation(UniqueId, nullptr))
		{
			FixupAgentController(FoundAgent, nullptr, UniqueId);
			return FoundAgent;
		}

		UE_LOGF(LogVerseSimulationSubsystem, Verbose, "GetOrCreateAgentFromUniqueNetId: Unable to find an agent by id %ls.", *UniqueId.ToString());
		return nullptr;
	}

	if (TObjectPtr<UBaseEntity>* FindAgentResult = TrackedAgentsByID.Find(UniqueId))
	{
		UE_LOGF(LogVerseSimulationSubsystem, Verbose, "GetOrCreateAgentFromUniqueNetId: Found agent by id %ls.", *UniqueId.ToString());
		return CastChecked<verse::agent>(FindAgentResult->Get());
	}

	TSubclassOf<verse::agent> AgentClass = verse::agent::StaticClass();
	AController* AgentController = nullptr;

	if (const AGameStateBase* GameState = GetWorld()->GetGameState(); ensure(GameState))
	{
		if (const APlayerState* PlayerState = GameState->GetPlayerStateFromUniqueNetId(UniqueId))
		{
			AgentController = PlayerState->GetOwningController();

			if (!PlayerState->IsABot())
			{
				AgentClass = verse::player::StaticClass();
			}

			// On the client, only local players have a controller. On the server, every active player and bot has one.
			// A bot's controller can already own an agent: a possessed entity binds its agent to the controller before
			// the bot PlayerState gets its id, and a second agent keyed by that id would split the bot in two.
			// An agent kept across rounds can come back here with the new id of its next controller. agent::SetUser
			// never replaces a user, so the agent keeps its first user and both ids resolve to it.
			if (AgentController)
			{
				if (verse::agent* Agent = GetOrCreateAgentFromController(AgentController))
				{
					UE_LOGF(LogVerseSimulationSubsystem, Log, "GetOrCreateAgentFromUniqueNetId: Found agent by controller %ls, assigned it ID %ls", *GetNameSafe(AgentController), *UniqueId.ToString());
					AssignAgentToUser(Agent, UniqueId);
					TrackedAgentsByID.Emplace(UniqueId, Agent);
					return Agent;
				}
			}
		}
	}

	// We have an agent that has a unique ID but is not a local player.
	// Is either: a bot or remote-player.
	UE_LOGF(LogVerseSimulationSubsystem, Log, "GetOrCreateAgentFromUniqueNetId: Creating new agent %ls of class %ls with unique id %ls", *GetNameSafe(AgentController), *GetNameSafe(AgentClass), *UniqueId.ToString());
	verse::agent* NewAgent = CreateAgent(AgentClass, AgentController);
	if (!NewAgent)
	{
		return nullptr;
	}
	AssignAgentToUser(NewAgent, UniqueId);
	TrackedAgentsByID.Emplace(UniqueId, NewAgent);

	return NewAgent;
}

void UVerseSimulationSubsystem::OnGameModePostLoginEvent(AGameModeBase* GameMode, APlayerController* PlayerController)
{
	if (!GameMode)
	{
		return;
	}
	if (GameMode->GetWorld() != GetWorld())
	{
		return;
	}
	verse::agent* Agent = GetOrCreateAgentFromController(PlayerController);
	if (!Agent)
	{
		return;
	}
	if (Agent && Agent->GetController() && Agent->GetController() != PlayerController)
	{
		return;
	}
	verse::player* Player = Cast<verse::player>(Agent);
	if (!Player)
	{
		return;
	}
	Player->SetActive(true);

	TSharedRef<Verse::IVersePersistence> Persistence = ISolarisModule::Get().GetPersistence();
	Persistence->OnPlayerJoined().Broadcast(Player);

	if (!GetWorld()->IsNetMode(NM_Client))
	{
		VersePredicts().ServerOnPlayerJoined(PlayerController);
	}

	AddAgentToSimulationEntity(Player);
}

void UVerseSimulationSubsystem::OnGameModeLogoutEvent(AGameModeBase* GameMode, AController* Controller)
{
	if (!GameMode)
	{
		return;
	}
	if (GameMode->GetWorld() != GetWorld())
	{
		return;
	}
	TObjectPtr<UBaseEntity>* Agent = TrackedAgents.Find(Controller);

	if (CVar_CheckNetIdMapOnLogout)
	{
		if (!Agent && Controller && Controller->PlayerState && Controller->PlayerState->GetUniqueId().IsValid())
		{
			Agent = TrackedAgentsByID.Find(Controller->PlayerState->GetUniqueId());
		}
	}

	if (!Agent)
	{
		return;
	}
	verse::player* Player = Cast<verse::player>(*Agent);
	if (!Player)
	{
		return;
	}

	TSharedRef<Verse::IVersePersistence> Persistence = ISolarisModule::Get().GetPersistence();
	Persistence->OnPlayerLeft().Broadcast(Player);
	Player->SetActive(false);

	// NOTE: Normally, we would want to remove the player from the TrackedAgents and TrackedAgentsByID caches here, but
	//       we must serve the same agent object to returning players with the same unique ID. Additionally, we might need to
	//       display some information about an agent after they have left the session.
	RemoveAgentFromSimulationEntity(Player);
}
