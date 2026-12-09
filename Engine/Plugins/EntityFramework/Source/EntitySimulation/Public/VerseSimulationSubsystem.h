// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Agent/VerseAgent.h"
#include "Subsystems/WorldSubsystem.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Templates/Function.h"
#include "UObject/ObjectPtr.h"

#include "VerseSimulationSubsystem.generated.h"

#define UE_API ENTITYSIMULATION_API

class AController;
class AGameModeBase;
class APlayerController;
class UPlayerHandle;
class UVerseAgent;
namespace verse
{
	class agent;
	class player;
}

DECLARE_LOG_CATEGORY_EXTERN(LogVerseSimulationSubsystem, Log, All);

DECLARE_MULTICAST_DELEGATE_OneParam(FOnAgentSimulationStateChangeSignature, TNonNullPtr<verse::agent> /* Agent */);

// The Verse Simulation Subsystem provides a centralized respository for persistent verse::player and verse::agent objects
// There should be at most, a single object allocated for each unique player or controller present in the game. 
// System is created for transient world types like EWorldType::Game, EWorldType::PIE - therefore torn down  
// and recreated when these worlds are destroyed (e.g. server starting new game)
UCLASS(MinimalAPI)
class UVerseSimulationSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static UE_API UVerseSimulationSubsystem* GetFromWorld(const UWorld* World);

	UE_API verse::agent* GetOrCreateAgentFromController(AController* Controller);

	/**
	 * Returns the agent already created for Controller, or nullptr. Never creates an agent, so it does not keep one alive for a
	 * transient controller. Finds the agents GetOrCreateAgentFromController finds, but does not refresh the controller the agent caches.
	 */
	UE_API verse::agent* GetAgentFromController(AController* Controller) const;

	UE_API verse::agent* GetOrCreateAgentFromUniqueNetId(const FUniqueNetIdRepl& UniqueId);

	/**
	 * Server only. Creates an AI agent before its controller exists, so it can possess entities right away.
	 * Call BindNonPlayerAgentToController once the controller is spawned, or GetOrCreateAgentFromController creates a second agent for it.
	 * @param BaseName Optional. The agent object name is made unique from it (BaseName_N). If None, the name is generated from the class.
	 */
	[[nodiscard]] UE_API verse::agent* CreateAgentWithoutController(FName BaseName = NAME_None);

	/**
	 * Server only. Makes GetOrCreateAgentFromController return Agent for Controller.
	 * Not for players: fails if Controller is a player controller or Agent is a player.
	 * Also fails if Controller already has another agent, or if Agent still has another live controller.
	 */
	UE_API bool BindNonPlayerAgentToController(verse::agent& Agent, AController* Controller);

	UE_API void AddAgentToSimulationEntity(TNonNullPtr<verse::agent> Agent);
	UE_API void RemoveAgentFromSimulationEntity(TNonNullPtr<verse::agent> Agent);

	UE_API void ForEachActivePlayer(TFunctionRef<void(verse::player*)> Callback) const;

	//~UWorldSubsystem interface
	UE_API virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	virtual void PostInitialize() override;
	virtual void PreDeinitialize() override;
	//~End of UWorldSubsystem interface

	/** Called on Server right after an Agent is placed into a simulation entity. */
	FOnAgentSimulationStateChangeSignature OnPostAgentJoinSimulation;

	/** Called on Server right before an Agent is removed from a simulation entity. */
	FOnAgentSimulationStateChangeSignature OnPreAgentLeaveSimulation;

private:
	UE_API void OnGameModePostLoginEvent(AGameModeBase*, APlayerController*);
	UE_API void OnGameModeLogoutEvent(AGameModeBase*, AController*);

	UE_API void AssignAgentToUser(TNonNullPtr<verse::agent> Agent, const FUniqueNetIdRepl& UniqueId);

	UE_API verse::agent* CreateAgent(const TSubclassOf<UBaseEntity> AgentClass, AController* Controller, FName BaseName = NAME_None);
	UE_API verse::agent* TryFindAgentInRootSimulation(const FUniqueNetIdRepl& InNetId, const AController* InController) const;

	// Note: We use UBaseEntity here because it is the first UE base class
	// of agent that we can keep a UOBjectPtr to, keeping the agents alive.

	UPROPERTY(Transient)
	TMap<TWeakObjectPtr<AController>, TObjectPtr<UBaseEntity>> TrackedAgents;

	UPROPERTY(Transient)
	TMap<FUniqueNetIdRepl, TObjectPtr<UBaseEntity>> TrackedAgentsByID;

	// Store all the users we've encountered so far. We are simulating user being stored in DSTM, so we can never release these objects.
	UPROPERTY(Transient)
	TMap<FUniqueNetIdRepl, TObjectPtr<UObject>> TrackedUsers;

	FDelegateHandle OnGameModePostLoginEventHandle;
	FDelegateHandle OnGameModeLogoutEventHandle;
};

#undef UE_API
