// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Agent/VerseAgent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Subsystems/WorldSubsystem.h"
#include "VerseSocialSynergySubsystem.generated.h"

class AGameModeBase;
class APlayerController;
struct FPlayerPartyData;

namespace verse
{
	class agent_group_party;
	class simulation_entity;
}

/**
 * Subsystem that manages Verse interop for social features (eg. parties).
 * This subsystem is only created on servers/standalone.
 */
UCLASS(MinimalAPI)
class UVerseSocialSynergySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()
	
	struct FSimulationEntityPartyState
	{
		/* Map containing Verse representation for party groups connected to this experience, keyed by the party leader. */
		TMap<FUniqueNetIdRepl, TObjectPtr<verse::agent_group_party>> LocalParties;	
	};
	
public:

	/* USubsystem interface. */
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void PostInitialize() override;
	virtual void Deinitialize() override;
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	
	static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	
	/* 
	 * Gets the instance of the party the player is in.
	 * If a party is not created, create a placeholder party for just this player.
	 * 
	 * This looks up an entry of created parties in an internal map, falling back to party creation.
	 * This function can still fail (return nullptr) if called on an invalid player or an invalid context (eg. on the client).
	 */ 
	verse::agent_group_party* GetOrCreateLocalPartyForPlayer(APlayerController* InPlayer);
	
private:
	
	friend class UPlayerSocialDataComponent;

	/* Delegate callbacks. */
	void HandleAgentJoin(TNonNullPtr<verse::agent> InAgent);
	void HandlePlayerControllerPartyUpdate(TNotNull<APlayerController*> InPlayerController);
	void HandleAgentLeave(TNonNullPtr<verse::agent> InAgent);

	/* Called to update party formation for a player when it changes. Returns the player's assigned party after update. */
	verse::agent_group_party* UpdatePlayerParty(APlayerController* InPlayerController, const FPlayerPartyData& InPartyData);
	
	/* Calls UpdatePlayerParty, discarding the return result. Used for OnPartyChangedDelegate. */
	void UpdatePlayerPartyDiscard(APlayerController* InPlayerController, const FPlayerPartyData& InPartyData);
	
	/* 
	 * Cleans up the current assigned party for the given player controller.
	 * If `InIgnoreParty` is set, and the current player party matches, then the cleanup is skipped.
	 * 
	 * @returns true if a player is not already assigned a party or was successfully removed from their assigned party.
	 */
	bool CleanupPlayerParty(TNotNull<verse::agent*> InAgent, const verse::agent_group_party* InIgnoreParty = nullptr);
	
	/* Finds an existing group to represent a local party, creating an instance if it doesn't exist. */
	verse::agent_group_party* FindOrCreateLocalParty(TNotNull<verse::simulation_entity*> InSimulationEntity, const FUniqueNetIdRepl& InLeaderUniqueNetId);
	
	/* Party states per-simulation entity. */
	TMap<TWeakObjectPtr<verse::simulation_entity>, FSimulationEntityPartyState> PerSimulationPartyStates;
	
	/* Map between a player agent and the active party instance. */
	TMap<TWeakObjectPtr<verse::agent>, TWeakObjectPtr<verse::agent_group_party>> VersePlayerAssignedLocalParties;
	
};
