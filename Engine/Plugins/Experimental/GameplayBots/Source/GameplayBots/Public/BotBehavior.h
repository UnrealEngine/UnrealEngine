// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "BotTypes.h"
#include "Templates/SubclassOf.h"
#include "BotBehavior.generated.h"

class UBotComponent;
class UBotCondition;
class UBotFeature;
class UBotService;

/** One thing a bot can do. Templates live in a UBotConfiguration; each bot runs its own duplicate. */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotBehavior : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	/** Highest startable priority runs; a strictly higher one interrupts the running behavior. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior")
	float Priority = 10.f;

	/** 0 = no limit. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior", meta = (ClampMin = "0"))
	float TimeoutSeconds = 30.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Behavior", meta = (ClampMin = "0"))
	float CooldownSeconds = 0.f;

	/** All must pass to start; the behavior is interrupted as soon as one fails. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Behavior")
	TArray<TObjectPtr<UBotCondition>> Conditions;

	/** Run alongside the behavior while it runs. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Behavior")
	TArray<TObjectPtr<UBotService>> Services;

	/** The behavior never starts on a bot whose game adapter lacks one; configurations warn when saved. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Behavior", meta = (AllowAbstract = "true"))
	TArray<TSubclassOf<UBotFeature>> RequiredFeatures;

	bool AreConditionsMet(UBotComponent* Bot) const;
	bool HasRequiredFeatures(const UBotComponent* Bot) const;
	void StartServices(UBotComponent* Bot);
	void TickServices(UBotComponent* Bot, float DeltaSeconds);
	void StopServices(UBotComponent* Bot);

	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	bool CanStart(UBotComponent* Bot);

	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void StartBehavior(UBotComponent* Bot);

	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	EBotBehaviorStatus TickBehavior(UBotComponent* Bot, float DeltaSeconds);

	/** Always called once per start, whatever the outcome, so cleanup here is guaranteed. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void EndBehavior(UBotComponent* Bot, EBotBehaviorStatus Status);

	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots")
	FString GetDisplayName() const;
};
