// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/VerseSocialSynergySubsystem.h"

#include "SimulationEntity.h"
#include "VerseSimulationSubsystem.h"
#include "VerseSocialSynergyLogChannels.h"
#include "Agent/VerseAgent.h"
#include "Components/PlayerSocialDataComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Verse/VerseParty.h"

void UVerseSocialSynergySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	
	Collection.InitializeDependency<UVerseSimulationSubsystem>();	
}

void UVerseSocialSynergySubsystem::PostInitialize()
{
	Super::PostInitialize();
	
	if (UVerseSimulationSubsystem* SimulationSubsystem = GetWorld()->GetSubsystem<UVerseSimulationSubsystem>())
	{
		SimulationSubsystem->OnPostAgentJoinSimulation.AddUObject(this, &ThisClass::HandleAgentJoin);
		SimulationSubsystem->OnPreAgentLeaveSimulation.AddUObject(this, &ThisClass::HandleAgentLeave);
	}
}

void UVerseSocialSynergySubsystem::Deinitialize()
{
	Super::Deinitialize();
	
	if (UVerseSimulationSubsystem* SimulationSubsystem = GetWorld()->GetSubsystem<UVerseSimulationSubsystem>())
	{
		SimulationSubsystem->OnPostAgentJoinSimulation.RemoveAll(this);
		SimulationSubsystem->OnPreAgentLeaveSimulation.RemoveAll(this);
	}
	
	PerSimulationPartyStates.Empty();
	VersePlayerAssignedLocalParties.Empty();
}

bool UVerseSocialSynergySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}
	
#if !UE_SERVER
	if (UWorld* OuterWorld = Cast<UWorld>(Outer))
	{
		// only create subsystem instance on a non-client
		if (OuterWorld->GetNetMode() == NM_Client)
		{
			return false;
		}
	}
#endif
	
	return true;
}

void UVerseSocialSynergySubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	
	if (UVerseSocialSynergySubsystem* TypedThis = CastChecked<UVerseSocialSynergySubsystem>(InThis))
	{
		for (TTuple<TWeakObjectPtr<verse::simulation_entity>, FSimulationEntityPartyState>& SimulationPartyState 
			: TypedThis->PerSimulationPartyStates)
		{
			Collector.AddReferencedObjects(SimulationPartyState.Value.LocalParties);
		}
	}
}

verse::agent_group_party* UVerseSocialSynergySubsystem::GetOrCreateLocalPartyForPlayer(APlayerController* InPlayer)
{
#if WITH_SERVER_CODE
	if (verse::agent* Agent = verse::agent::GetAgentForController(GetWorld(), InPlayer))
	{
		if (const TWeakObjectPtr<verse::agent_group_party>* FoundLocalPartyWeak = VersePlayerAssignedLocalParties.Find(Agent))
		{
			if (verse::agent_group_party* FoundLocalParty = FoundLocalPartyWeak->Get())
			{
				return FoundLocalParty;
			}
		}
		
		// party creation fallback. this is being called before we have any data about the player's party
		// so in this instance, we'll create a party for just this player's net ID
		return UpdatePlayerParty(InPlayer, {});
	}
#endif
	
	return nullptr;
}

void UVerseSocialSynergySubsystem::HandleAgentJoin(TNonNullPtr<verse::agent> InAgent)
{
#if WITH_SERVER_CODE
	APlayerController* PlayerController = Cast<APlayerController>(InAgent->GetController());
	
	if (!IsValid(PlayerController))
	{
		return;
	}
	
	HandlePlayerControllerPartyUpdate(PlayerController);
#endif
}

void UVerseSocialSynergySubsystem::HandlePlayerControllerPartyUpdate(TNotNull<APlayerController*> InPlayerController)
{
#if WITH_SERVER_CODE
	// this plugin provides an actor component for PlayerController that allows the client to sync info about their party to the server.
	// the component provides a delegate for whenever new information is passed to it from the client.
	UPlayerSocialDataComponent* SocialDataComponent = InPlayerController->FindComponentByClass<UPlayerSocialDataComponent>();
	
	if (IsValid(SocialDataComponent))
	{
		// avoid duplicate binding. this is double-checked in UPlayerSocialDataComponent::BeginPlay as the component could have been injected
		// through a GFA
		if (!SocialDataComponent->GetOnPartyChangedDelegate().IsBoundToObject(this))
		{
			SocialDataComponent->GetOnPartyChangedDelegate().AddUObject(this, &ThisClass::UpdatePlayerPartyDiscard);
		}
		
		UpdatePlayerParty(InPlayerController, SocialDataComponent->GetPartyData());
	}
	else
	{
		// update party with blank info so that we always have something valid for a player
		// this will at least create a party group consisting of the given player as its sole member
		UpdatePlayerParty(InPlayerController, {});
		
		// this is just a log as a GFA may add the component later than this code being run
		UE_LOGF(
			LogVerseSocialSynergy, 
			Log,
			"UPlayerSocialDataComponent not found on '%ls', using blank party data. This component needs to be added to your player controller class for Verse social APIs to perform correctly!",
			*GetNameSafe(InPlayerController)
			);
	}
#endif
}

void UVerseSocialSynergySubsystem::HandleAgentLeave(TNonNullPtr<verse::agent> InAgent)
{
#if WITH_SERVER_CODE
	// remove player from local party
	CleanupPlayerParty(InAgent);
	VersePlayerAssignedLocalParties.Remove(InAgent);
	
	if (APlayerController* PlayerController = Cast<APlayerController>(InAgent->GetController()))
	{
		// cleanup delegate
		UPlayerSocialDataComponent* SocialDataComponent = PlayerController->FindComponentByClass<UPlayerSocialDataComponent>();
	
		if (IsValid(SocialDataComponent))
		{
			SocialDataComponent->GetOnPartyChangedDelegate().RemoveAll(this);
		}
	}
#endif
}

verse::agent_group_party* UVerseSocialSynergySubsystem::UpdatePlayerParty(APlayerController* InPlayerController, const FPlayerPartyData& InPartyData)
{
#if WITH_SERVER_CODE
	// get agent related to incoming PC
	verse::agent* Agent = verse::agent::GetAgentForController(GetWorld(), InPlayerController);
	
	if (!IsValid(Agent))
	{
		// PC BeginPlay could happen before the agent is assigned. This will rerun in HandleAgentJoin
		return nullptr;
	}
	
	FUniqueNetIdRepl PartyLeaderNetId = InPartyData.PartyLeaderNetId;
	
	if (!PartyLeaderNetId.IsValid())
	{
		APlayerState* PlayerState = InPlayerController->PlayerState;
		
		if (!IsValid(PlayerState))
		{
			return nullptr;
		}
		
		// if the party leader is unset, assume the player we're dealing with is a party leader
		// the expected behaviour if the player is not actually in party is to be in a party of 1 (with themselves)
		PartyLeaderNetId = PlayerState->GetUniqueId();
	}
	
	verse::simulation_entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(Agent);
	
	if (!IsValid(SimulationEntity))
	{
		return nullptr;
	}
	
	// get the local party for the simulation_entity/leader combo
	verse::agent_group_party* LocalParty = FindOrCreateLocalParty(SimulationEntity, PartyLeaderNetId);
	
	if (!IsValid(LocalParty))
	{
		checkNoEntry();
		return nullptr;
	}
	
	if (!CleanupPlayerParty(Agent, LocalParty))
	{
		// player's existing party is already the one we would be assigning or failure was reported leaving their previous group
		return LocalParty;
	}
	
	if (!LocalParty->GetMemberMapRef().Contains(Agent))
	{
		TIfNoRuntimeError<TInterfaceInstance<verse::result>> AddResult =
			LocalParty->AddMemberInternal(verse::FExecutionContext::GetActiveContext(), Agent, NewObject<verse::party_member_info>(LocalParty));
		
		TOptional<bool> TransactionResult;

		if (AddResult.GetNativeCallResult() == EVerseNativeCallResult::Valid)
		{
			TransactionResult = FDecidesContext::Transact([AddResultValue = AddResult.GetValue()](FDecidesContext Context)
			{
				TIfNoRuntimeError<TOptional<FVerseValue>> AddResultSuccess = AddResultValue->GetSuccess(verse::FExecutionContext::GetActiveContext(), Context);
				return TOptional<bool>(AddResultSuccess.GetNativeCallResult() == EVerseNativeCallResult::Valid && AddResultSuccess->IsSet());
			});
		}

		if (!TransactionResult.Get(false))
		{
			// error adding member to party
			UE_LOGF(LogVerseSocialSynergy, Error, "Error adding player '%ls' to agent_group_party. Skipping...", *GetNameSafe(InPlayerController));
			return nullptr;
		}
	}
	
	VersePlayerAssignedLocalParties.Add(Agent, LocalParty);
	return LocalParty;
#else
	return nullptr;
#endif
}

void UVerseSocialSynergySubsystem::UpdatePlayerPartyDiscard(APlayerController* InPlayerController, const FPlayerPartyData& InPartyData)
{
	UpdatePlayerParty(InPlayerController, InPartyData);
}

bool UVerseSocialSynergySubsystem::CleanupPlayerParty(TNotNull<verse::agent*> InAgent, const verse::agent_group_party* InIgnoreParty)
{
#if WITH_SERVER_CODE
	if (TWeakObjectPtr<verse::agent_group_party>* FoundCurrentPartyWeak = VersePlayerAssignedLocalParties.Find(InAgent))
	{
		verse::agent_group_party* FoundParty = FoundCurrentPartyWeak->Get();
	
		if (IsValid(FoundParty))
		{
			if (InIgnoreParty == FoundParty)
			{
				// party ignored, no cleanup to perform
				return false;
			}
			
			// remove player from previous party
			TIfNoRuntimeError<TInterfaceInstance<verse::result>> RemoveResult =
				FoundParty->RemoveMemberInternal(verse::FExecutionContext::GetActiveContext(), InAgent);
			
			TOptional<bool> TransactionResult;

			if (RemoveResult.GetNativeCallResult() == EVerseNativeCallResult::Valid)
			{
				TransactionResult = FDecidesContext::Transact([RemoveResultValue = RemoveResult.GetValue()](FDecidesContext Context)
				{
					TIfNoRuntimeError<TOptional<FVerseValue>> RemoveResultSuccess = RemoveResultValue->GetSuccess(verse::FExecutionContext::GetActiveContext(), Context);
					return TOptional<bool>(RemoveResultSuccess.GetNativeCallResult() == EVerseNativeCallResult::Valid && RemoveResultSuccess->IsSet());
				});
			}

			if (!TransactionResult.Get(false))
			{
				UE_LOGF(LogVerseSocialSynergy, Warning, "Could not remove '%ls' from current agent_group_party.", *GetNameSafe(InAgent->GetController()));
				return false;
			}
			
			// if this party is now empty, we can clean it up and allow it to be GC'd
			if (FoundParty->GetMemberMapRef().Num() <= 0)
			{
				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(InAgent);
			
				if (FSimulationEntityPartyState* SimulationState = PerSimulationPartyStates.Find(SimulationEntity))
				{
					SimulationState->LocalParties.Remove(FoundParty->GetLeaderNetId());
					
					// if there are no parties being tracked, cleanup party state for simulation
					// if a player joins this simulation after the fact, then the party state will be lazy-created again
					if (SimulationState->LocalParties.Num() <= 0)
					{
						PerSimulationPartyStates.Remove(SimulationEntity);
					}
				}
			}
		}
	}
	
	VersePlayerAssignedLocalParties.Remove(InAgent);
	return true;
#else
	return false;
#endif
}

verse::agent_group_party* UVerseSocialSynergySubsystem::FindOrCreateLocalParty(TNotNull<verse::simulation_entity*> InSimulationEntity, const FUniqueNetIdRepl& InLeaderUniqueNetId)
{
	FSimulationEntityPartyState& SimulationPartyState = PerSimulationPartyStates.FindOrAdd(InSimulationEntity);
	
	if (TObjectPtr<verse::agent_group_party>* FoundParty = SimulationPartyState.LocalParties.Find(InLeaderUniqueNetId))
	{
		// already have a valid instance, return
		if (IsValid(*FoundParty))
		{
			return *FoundParty;
		}
	}
	
	// create a new instance and track it in the map
	verse::agent_group_party* NewParty = NewObject<verse::agent_group_party>(this);
	NewParty->SetLeaderNetId(InLeaderUniqueNetId);
	
	SimulationPartyState.LocalParties.Add(InLeaderUniqueNetId, NewParty);
	return NewParty;
}
