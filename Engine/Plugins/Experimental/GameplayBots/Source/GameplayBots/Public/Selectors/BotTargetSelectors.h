// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotTargetSelector.h"
#include "Templates/SubclassOf.h"
#include "BotTargetSelectors.generated.h"

/** Nearest actor of a class; subclasses can skip actors through IsCandidate (a used pickup, a closed door...). */
UCLASS(Blueprintable, meta = (DisplayName = "Nearest Actor Of Class"))
class GAMEPLAYBOTS_API UBotTargetSelector_NearestActorOfClass : public UBotTargetSelector
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Selector")
	TSubclassOf<AActor> ActorClass;

	/** 0 = any distance. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Selector", meta = (ClampMin = "0"))
	float MaxDistance = 0.f;

	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots")
	bool IsCandidate(UBotComponent* Bot, AActor* Candidate) const;

	virtual AActor* SelectTarget_Implementation(UBotComponent* Bot) const override;
	virtual bool IsTargetValid_Implementation(UBotComponent* Bot, AActor* Target) const override;
};

/** The active context object (e.g. the arena), when it is an actor. */
UCLASS(meta = (DisplayName = "Context Actor"))
class GAMEPLAYBOTS_API UBotTargetSelector_Context : public UBotTargetSelector
{
	GENERATED_BODY()

public:
	virtual AActor* SelectTarget_Implementation(UBotComponent* Bot) const override;
};
