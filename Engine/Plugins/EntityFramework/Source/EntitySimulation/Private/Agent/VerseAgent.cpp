// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Agent/VerseAgent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/OnlineReplStructs.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/Controller.h"
#include "Net/UnrealNetwork.h"
#include "Player/VersePlayer.h"
#include "SimulationEntity.h"
#include "VerseEvent.h"
#include "VerseSimulationSubsystem.h"
#include "VerseVM/VVMRuntimeError.h"

#include "Simulation.agent.gen.ipp"
#include "Simulation.localizable_agent.gen.ipp"
#include "Simulation.unique_net_id_internal.gen.h"
#include "Simulation.unique_net_id_internal.gen.ipp"
#include "Simulation.user.gen.ipp"

#define LOCTEXT_NAMESPACE "Agent"

DEFINE_LOG_CATEGORY(LogAgent);

static bool bAgentIsRestrictedEntity{ true };
static FAutoConsoleVariableRef CVarAgentIsRestrictedEntity{ TEXT("Entity.AgentIsRestrictedEntity"), bAgentIsRestrictedEntity, TEXT("True if engine-managed agents are considered restricted entities."), ECVF_Default };

namespace verse
{
AGENT_IMPL()
LOCALIZABLE_AGENT_IMPL()
USER_IMPL()

agent* agent::GetAgentForController(const UWorld* World, AController* InController)
{
	UVerseSimulationSubsystem* VerseSimulationSubsystem = UVerseSimulationSubsystem::GetFromWorld(World);

	return VerseSimulationSubsystem ? Cast<agent>(VerseSimulationSubsystem->GetOrCreateAgentFromController(InController)) : nullptr;
}

agent* agent::GetAgentForNetId(const UWorld* World, const FUniqueNetIdRepl& UniqueId)
{
	UVerseSimulationSubsystem* VerseSimulationSubsystem = UVerseSimulationSubsystem::GetFromWorld(World);

	return VerseSimulationSubsystem ? Cast<agent>(VerseSimulationSubsystem->GetOrCreateAgentFromUniqueNetId(UniqueId)) : nullptr;
}

AController* agent::GetController() const
{
	return Controller.Get();
}

void agent::SetController(AController* InController)
{
	Controller = InController;
}

void user::Initialize(const FUniqueNetIdRepl& NewUniqueId)
{
	ensureMsgf(NewUniqueId.IsValid(), TEXT("User has been assigned an invalid id. Invalid."));
	ensureMsgf(!UniqueNetId.IsValid() || (UniqueNetId == NewUniqueId), TEXT("A user has had its ID reassigned. Invalid."));
	UniqueNetId = NewUniqueId;
}

const FUniqueNetIdRepl& agent::GetNetId() const
{
	// Server: User is set in AssignAgentToUser; prefer it as the authoritative source.
	if (User->IsSet())
	{
		return User->GetValue()->GetNetId();
	}

	// Client: User is not yet populated locally. Fall back to the replicated
	// UniqueNetId field so callers can identify the agent immediately after replication.
	return ReplicatedUniqueNetId;
}

void agent::SetUser(TNonNullPtr<verse::user> InUser, const FUniqueNetIdRepl& InUniqueNetId)
{
	if (!User->IsSet())
	{
		User.Init(TOptional<TNonNullPtr<verse::user>>{ InUser }, this);
	}

	ReplicatedUniqueNetId.Init(InUniqueNetId, this);
}

const FUniqueNetIdRepl& user::GetNetId() const
{
	return UniqueNetId;
}

void agent::OnRep_ReplicatedUniqueNetId()
{
	OnWorldOrNetIdChanged();
}

void agent::OnWorldOrNetIdChanged()
{
	if (!GetController() && GetWorld() && GetWorld()->GetNetMode()==NM_Client && ReplicatedUniqueNetId.Get().IsValid())
	{
		if (AGameStateBase* GameState = GetWorld()->GetGameState())
		{
			if (APlayerState* PlayerState = GameState->GetPlayerStateFromUniqueNetId(ReplicatedUniqueNetId))
			{
				SetController(PlayerState->GetOwningController());
			}
		}
	}
}

void agent::MarkAsEngineManaged()
{
	bIsEngineManaged = true;
}

void agent::RemoveFromParent()
{
	// If we're restricted and on the server, we cannot be removed from our parent except with RemoveFromParentNative.
	// We do this to allow Replication mechanisms to freely add/remove entities, but prevent user code from doing so.
	// TODO: Try to determine eligibility via entity state not implied calling context.
	if (IsRestrictedEntity())
	{
		if (verse::CVarRestrictedEntityMoveIsRuntimeError.GetValueOnAnyThread())
		{
			RAISE_VERSE_RUNTIME_ERROR(Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, "agent subclasses cannot be removed from their parent from user verse code.");
		}
		else
		{
			UE_LOGF(LogAgent, Warning, "agent subclasses cannot be removed from their parent from user verse code.");
		}

		return;
	}

	Super::RemoveFromParent();
}

void agent::AddEntities(TArray<TNonNullPtr<entity>> const& NewChildEntities)
{
	if (IsRestrictedEntity())
	{
		UE_LOGF(LogAgent, Warning, "agent subclasses cannot add entities to itself from user verse code.");
		return;
	}

	Super::AddEntities(NewChildEntities);
}

void agent::AddEntities(TArray<TNonNullPtr<verse::entity>> const& NewChildEntities, Einternal_access_specifier Specifier)
{
	if (IsRestrictedEntity())
	{
		UE_LOGF(LogAgent, Warning, "agent subclasses cannot add entities to itself from user verse code.");
		return;
	}

	Super::AddEntities(NewChildEntities, Specifier);
}

void agent::AddComponents(TArray<TNonNullPtr<component>> const& NewComponents)
{
	// Allow the operation through on clients so replication can rebuild the graph.
	if (IsRestrictedEntity())
	{
		UE_LOGF(LogAgent, Warning, "Cannot add components to an agent from user verse code.");
		return;
	}

	Super::AddComponents(NewComponents);
}

void agent::AddComponents(TArray<TNonNullPtr<verse::component>> const& NewComponents, Einternal_access_specifier Specifier)
{
	if (IsRestrictedEntity())
	{
		UE_LOGF(LogAgent, Warning, "Cannot add components to an agent from user verse code.");
		return;
	}

	Super::AddComponents(NewComponents, Specifier);
}

void agent::RemoveComponents(TArray<TNonNullPtr<component>> const& ComponentsToRemove)
{
	// Allow the operation through on clients so replication can rebuild the graph.
	if (IsRestrictedEntity())
	{
		UE_LOGF(LogAgent, Warning, "Cannot remove components from an agent from user verse code.");
		return;
	}

	Super::RemoveComponents(ComponentsToRemove);
}

bool agent::IsValidParent(TNonNullPtr<verse::entity> Entity) const
{
	// If we're not restricted or are on the client, allow it.
	if (!IsRestrictedEntity())
	{
		return true;
	}

	// If we're not in a scene yet and are being placed under a sim entity, allow it.
	return !IsInScene() && Entity->IsA<verse::simulation_entity>();
}

bool agent::IsRestrictedEntity() const
{
	// Players can also be created natively outside the simulation subsystem.
	if (!bIsEngineManaged && !IsA<player>())
	{
		return false;
	}

	// Allow the operation through on clients so replication can rebuild the graph.
	return bAgentIsRestrictedEntity && GetWorld() && !GetWorld()->IsNetMode(NM_Client);
}

void agent::AddedToScene(TNotNull<UWorld*> InWorld)
{
	Super::AddedToScene(InWorld);

	OnWorldOrNetIdChanged();
}

}

#undef LOCTEXT_NAMESPACE
