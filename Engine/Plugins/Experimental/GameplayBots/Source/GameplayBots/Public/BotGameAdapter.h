// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "Templates/SubclassOf.h"
#include "BotGameAdapter.generated.h"

class AController;
class APawn;
class APlayerState;
class UBotContextRefreshTrigger;
class UBotFeature;

/** The game's side of the contract: how bots join and leave, and the features (movement, combat, ...) the game gives them. */
UCLASS(Blueprintable)
class GAMEPLAYBOTS_API UBotGameAdapter : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	/** RequestedTeam values for JoinTeam besides a team id (>= 0). */
	static constexpr int32 AutoTeam = INDEX_NONE;
	static constexpr int32 NewTeam = -2;

	/** The game's own bot controller: it takes part in the game's flows (death, respawn) the way the player controller does. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawning")
	TSubclassOf<AController> BotControllerClass;

	/** Bots act only while they have a living pawn. Off for games played without one (cards, strategy). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Spawning")
	bool bBotsNeedPawn = true;

	/**
	 * Seconds between a bot's checks of its context (game mode, arena); 0 = only on ContextRefreshTriggers and RefreshContext calls.
	 * Console GameplayBots.ContextRefreshInterval overrides it. Configuration changes interrupt the running behavior; context changes don't.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Context", meta = (ClampMin = "0"))
	float ContextRefreshIntervalSeconds = 1.f;

	/** Game events after which every bot re-checks its context at once (read from the world adapter). */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Context")
	TArray<TObjectPtr<UBotContextRefreshTrigger>> ContextRefreshTriggers;

	/** What bots can do in this game; each bot runs its own copy. Only what the game has: a card game lists no movement. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Features")
	TArray<TObjectPtr<UBotFeature>> Features;

	UBotGameAdapter();

	/** Features every game gets with no setup (the Movement and Combat modules register theirs): the default adapter lists one of each. */
	static void RegisterDefaultFeatureClass(TSubclassOf<UBotFeature> FeatureClass);
	static const TArray<TSubclassOf<UBotFeature>>& GetDefaultFeatureClasses();

	/** The adapter's own template of that feature class (shared settings such as world navigation); bots run copies. */
	UFUNCTION(BlueprintPure, Category = "Bots", meta = (DeterminesOutputType = "FeatureClass"))
	UBotFeature* GetFeatureTemplate(TSubclassOf<UBotFeature> FeatureClass) const;

	template <typename FeatureType>
	FeatureType* FindFeatureTemplate() const
	{
		return Cast<FeatureType>(GetFeatureTemplate(FeatureType::StaticClass()));
	}

	/** Called after the controller and its player state exist, before the bot joins a team and its pawn spawns. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void ConfigureBot(AController* Bot, int32 BotIndex);

	/**
	 * Puts the bot on a team the way the game puts a joining player on one, and returns the team it is on (-1 for none).
	 * RequestedTeam: a team id, -1 to let the game pick, or -2 for a new team.
	 * Default: IGenericTeamAgentInterface on the controller, when it has one.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Teams")
	int32 JoinTeam(AController* Bot, int32 RequestedTeam);

	/** Any player's team, bot or human (-1 for none). Default: IGenericTeamAgentInterface on the owning controller. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots|Teams")
	int32 GetTeam(APlayerState* Player) const;

	/** Called before a bot is removed, so it can leave the way a player who logs out does. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void LeaveGame(AController* Bot);

	/** First pawn of a bot joining the game or arriving in a new map. Respawns after death are the game's. Default: the game mode's RestartPlayer. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void SpawnPawnForBot(AController* Bot, int32 BotIndex);

	/** A bot whose pawn is not alive runs no behaviors. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots")
	bool IsAlive(APawn* Pawn) const;

	/**
	 * Gives the bot an item the game knows by name (a weapon, ...), for tools and tests; false when the game can't.
	 * Default: the game has no items to give.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Items")
	bool GiveItem(AController* Bot, FName Item);

	/** The names GiveItem accepts. Default: none. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots|Items")
	TArray<FName> GetItemNames() const;
};
