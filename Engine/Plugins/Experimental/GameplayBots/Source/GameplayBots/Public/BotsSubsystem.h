// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "BotsSubsystem.generated.h"

class AController;
class UBotComponent;
class UBotConfiguration;
class UBotContextRefreshTrigger;
class UBotGameAdapter;
class UBotRoster;
struct FWorldContext;

/** Finds every UBotConfiguration, resolves the active one per bot, and spawns, adopts and removes bots. */
UCLASS()
class GAMEPLAYBOTS_API UBotsSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBotsSubsystem* Get(const UObject* WorldContextObject);

	/** Server only. Team: a team id, -1 to let the game pick, or -2 for one new team holding all of them. */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	TArray<AController*> SpawnBots(int32 Count, int32 Team = -1);

	/** Server only. Fills the existing teams (lowest id first) up to PlayersPerTeam, then adds bot teams up to TeamCount. Never removes anyone. */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	TArray<AController*> EnsureTeams(int32 TeamCount, int32 PlayersPerTeam);

	/** Players per team, bots and humans, as the game's adapter reports them. Players without a team are left out. */
	UFUNCTION(BlueprintPure, Category = "Bots")
	TMap<int32, int32> GetTeamSizes() const;

	/** Turns an existing controller (an NPC, or a player for tests) into a bot. */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	UBotComponent* AdoptController(AController* Controller);

	/** Gives an adopted controller back to whoever drove it before. False for spawned bots (RemoveSpawnedBots) and non-bots. */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	bool ReleaseController(AController* Controller);

	UFUNCTION(BlueprintCallable, Category = "Bots")
	void RemoveSpawnedBots();

	UFUNCTION(BlueprintPure, Category = "Bots")
	TArray<UBotComponent*> GetBots() const;

	/** Every bot re-resolves its configuration and context now (after a game event the bots can't see). */
	UFUNCTION(BlueprintCallable, Category = "Bots")
	void RefreshAllContexts();

	/** Bot may be null to resolve for the world. The adapter comes from the highest-priority match that has one. */
	UBotConfiguration* ResolveConfiguration(UBotComponent* Bot, UObject*& OutContext, UBotGameAdapter*& OutAdapter) const;

	/** The adapter of the highest-priority configuration that matches this world and has one. */
	UFUNCTION(BlueprintPure, Category = "Bots")
	UBotGameAdapter* GetWorldAdapter() const;

	/** Server only, while the world begins play: configurations are loaded, bots are not restored yet (next tick). */
	FSimpleMulticastDelegate OnConfigurationsLoaded;

	/** Bot works on Target until ReleaseTarget; selectors with MaxBotsPerTarget count the claims. One target per bot. */
	void ClaimTarget(UBotComponent* Bot, AActor* Target);
	void ReleaseTarget(UBotComponent* Bot);
	int32 CountTargetClaims(const AActor* Target, const UBotComponent* IgnoredBot) const;

	FString DescribeBots() const;
	FString DescribeTeams() const;

	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

private:
	UBotRoster* GetRoster() const;
	AController* SpawnBot(UBotGameAdapter& Adapter, int32 Team, const FString& Name);
	void SaveRoster() const;
	TSet<FString> AdoptTravelledBots();
	void RestoreRoster(const TSet<FString>& SkipNames);
	void HandleSeamlessTravelStart(UWorld* TravellingWorld, const FString& MapName);
	void HandlePreLoadMap(const FWorldContext& WorldContext, const FString& MapName);

	void LoadConfigurations();
	void StartContextRefreshTriggers();
	void AddConfiguration(const UBotConfiguration* Asset);
	UBotConfiguration* DuplicateConfiguration(const UBotConfiguration& Asset);
	UBotComponent* AddBotComponent(AController* Controller);
	AController* SpawnBotController(const UBotGameAdapter& Adapter, int32 BotIndex, const FString& Name);

	/** World-local copies, sorted by priority (highest first), so their inline objects resolve this world. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBotConfiguration>> Configurations;

	UPROPERTY(Transient)
	TObjectPtr<UBotConfiguration> CommandLineConfiguration;

	UPROPERTY(Transient)
	TObjectPtr<UBotGameAdapter> DefaultAdapter;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBotContextRefreshTrigger>> ContextRefreshTriggers;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UBotComponent>> Bots;

	UPROPERTY(Transient)
	TArray<TObjectPtr<AController>> SpawnedControllers;

	TMap<TWeakObjectPtr<UBotComponent>, TWeakObjectPtr<AActor>> ClaimedTargets;

	FDelegateHandle SeamlessTravelHandle;
	FDelegateHandle PreLoadMapHandle;
	int32 NextBotIndex = 0;
	bool bCommandLineConfigurationFailed = false;
};
