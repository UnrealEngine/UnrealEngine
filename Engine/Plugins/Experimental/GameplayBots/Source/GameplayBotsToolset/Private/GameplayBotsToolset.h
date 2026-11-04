// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "GameplayBotsToolset.generated.h"

USTRUCT(BlueprintType)
struct FGameplayBotsTeam
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	int32 Team = INDEX_NONE;

	/** Bots and humans. */
	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	int32 Players = 0;

	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	int32 Bots = 0;
};

USTRUCT(BlueprintType)
struct FGameplayBotsSummary
{
	GENERATED_BODY()

	/** The server world the call ran in. */
	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	FString World;

	/** Bots this call added (0 for queries). */
	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	int32 SpawnedBots = 0;

	/** Every team after the call, as the game's bot adapter reports it. */
	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	TArray<FGameplayBotsTeam> Teams;

	/** One line per bot: index, location, configuration, context, current behavior or manual drive, movement and aim. */
	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	TArray<FString> Bots;

	/** Navigation data, runtime navmesh builds and whether the navmesh is locked. */
	UPROPERTY(BlueprintReadWrite, Category = "GameplayBotsToolset")
	FString Navigation;
};

/**
 * Adds, removes, inspects and drives GameplayBots in the game running in the editor (PIE), on its server. Editor only: not loaded under -game.
 * Bots join teams through the game's own bot adapter, so they count as players in lobbies and matches.
 * Bots are addressed by their index, the number after "Bot" in GetStatus. Any drive command switches the bot to manual drive:
 * it stops its own behaviors until SetManualDrive(Bot, false).
 * Bots pick behaviors by priority unless the configuration's DecisionPolicy says otherwise: that is where a game plugs in a smarter
 * decision maker, a language model included (see the plugin README, "Let a model pick behaviors").
 */
UCLASS(BlueprintType, MinimalAPI)
class UGameplayBotsToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Adds bots until there are TeamCount teams with PlayersPerTeam players each: first fills existing teams (lowest id first),
	 * then adds teams made only of bots. Humans count toward their team. Never removes players or teams.
	 * @param TeamCount Teams wanted in total.
	 * @param PlayersPerTeam Players wanted on each of those teams.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary EnsureTeams(int32 TeamCount, int32 PlayersPerTeam);

	/**
	 * Adds bots that follow the game's active bot configuration.
	 * @param Count Bots to add.
	 * @param Team A team id, -1 to let the game pick for each bot, or -2 for one new team holding all of them.
	 * @param bManualDrive True: the bots stand still and wait for drive commands instead of playing.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary SpawnBots(int32 Count, int32 Team = -1, bool bManualDrive = false);

	/**
	 * Removes every bot added by GameplayBots, and forgets them for the next map.
	 * @return The teams after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary RemoveBots();

	/**
	 * Lists the teams, bots and navigation state without changing anything.
	 * @return The current teams, bots and navigation.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary GetStatus();

	/**
	 * Switches a bot between manual drive (stands still, waits for drive commands) and playing on its own.
	 * @param Bot The bot's index.
	 * @param bManual True for manual drive; false stops what the commands left running and lets the bot play again.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary SetManualDrive(int32 Bot, bool bManual);

	/**
	 * Walks the bot to a location along the navmesh, recovering on its own when stuck. Poll GetStatus: move=arrived, or moveFailed.
	 * @param Bot The bot's index.
	 * @param Location World location to reach.
	 * @param AcceptanceRadius How close counts as arrived, in cm.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary MoveBotTo(int32 Bot, FVector Location, float AcceptanceRadius = 100.f);

	/**
	 * Pushes the bot's movement input in a direction for some time, like holding a stick. No navmesh needed.
	 * @param Bot The bot's index.
	 * @param Direction World direction; only X and Y count. Zero stops.
	 * @param Seconds How long to hold the input.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary SetBotMoveInput(int32 Bot, FVector Direction, float Seconds);

	/**
	 * Makes the bot jump the game's way.
	 * @param Bot The bot's index.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary BotJump(int32 Bot);

	/**
	 * Aims the bot at a world location until told otherwise.
	 * @param Bot The bot's index.
	 * @param Location World location to aim at.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary AimBotAt(int32 Bot, FVector Location);

	/**
	 * Starts or stops the bot's firing, with the game's own weapons.
	 * @param Bot The bot's index.
	 * @param bFire True to start firing, false to stop.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary SetBotFiring(int32 Bot, bool bFire);

	/**
	 * Presses the bot's trigger a number of times (semi-automatic weapons fire once per press), then stops.
	 * @param Bot The bot's index.
	 * @param Shots Trigger presses.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary FireBotShots(int32 Bot, int32 Shots);

	/**
	 * Gives the bot an item by the game's name for it (a weapon, ...). Doesn't change manual drive.
	 * Games that don't support it say so; an unknown name lists the ones the game accepts.
	 * @param Bot The bot's index.
	 * @param Item The item's name in the game.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary GiveBotItem(int32 Bot, FName Item);

	/**
	 * Stops the bot's movement, aim and firing; it stays in manual drive.
	 * @param Bot The bot's index.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary StopBot(int32 Bot);

	/**
	 * Turns a human player's controller into a bot, in manual drive, for tests. Only the server's own players move well today
	 * (standalone or the listen server host); remote clients' pawns are not driven yet.
	 * @param PlayerIndex Which human player, counting from 0 in join order.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary AdoptPlayer(int32 PlayerIndex = 0);

	/**
	 * Gives an adopted player back to its human. Spawned bots are removed with RemoveBots instead.
	 * @param Bot The bot's index.
	 * @return The teams and bots after the call.
	 */
	UFUNCTION(meta = (AICallable), Category = "GameplayBotsToolset")
	static FGameplayBotsSummary ReleasePlayer(int32 Bot);
};
