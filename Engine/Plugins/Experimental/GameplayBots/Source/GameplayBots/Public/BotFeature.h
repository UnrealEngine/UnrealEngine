// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "BotFeature.generated.h"

class UBotComponent;

/**
 * A capability the game gives its bots (moving, fighting, ...), listed on the game adapter. Each bot runs its own copy.
 * Behaviors look it up with UBotComponent::GetFeature; a game without the capability leaves it out (a card game has no movement).
 */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotFeature : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	/** Null on the adapter's template. */
	UFUNCTION(BlueprintPure, Category = "Bots")
	UBotComponent* GetBot() const;

	/** Called once on the bot's own copy, before any behavior runs. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void InitializeFeature(UBotComponent* Bot);

	/** Every tick the bot can act, before its current behavior ticks. */
	virtual void TickBeforeBehavior(float DeltaSeconds) {}

	/** Every tick the bot can act, after its current behavior ticked. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void TickFeature(UBotComponent* Bot, float DeltaSeconds);

	/** A behavior ended: stop what it left running (a move, firing, ...). */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void ReleaseFeature(UBotComponent* Bot);

	/** The bot is removed or its game adapter changed. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void ShutdownFeature(UBotComponent* Bot);

	/** Appended to the bot's status line; empty for nothing to add. */
	virtual FString DescribeState() const { return FString(); }
};
