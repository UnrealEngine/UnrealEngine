// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotInstancedObject.h"
#include "Templates/SubclassOf.h"
#include "BotService.generated.h"

class UBotComponent;
class UBotFeature;

/** Runs alongside the behavior it is listed on, from its start to its end (shoot while running to the flag, call out a target, ...). */
UCLASS(Abstract, Blueprintable)
class GAMEPLAYBOTS_API UBotService : public UBotInstancedObject
{
	GENERATED_BODY()

public:
	/** 0 = every tick. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Service", meta = (ClampMin = "0"))
	float IntervalSeconds = 0.f;

	/** Configurations whose behaviors list this service without these features warn when saved. */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Service", meta = (AllowAbstract = "true"))
	TArray<TSubclassOf<UBotFeature>> RequiredFeatures;

	void Start(UBotComponent* Bot);
	void Tick(UBotComponent* Bot, float DeltaSeconds);
	void Stop(UBotComponent* Bot);

	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void StartService(UBotComponent* Bot);

	/** DeltaSeconds is the time since the service last ticked. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void TickService(UBotComponent* Bot, float DeltaSeconds);

	/** Always called once per start, so cleanup here is guaranteed. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots")
	void StopService(UBotComponent* Bot);

private:
	float SecondsSinceTick = 0.f;
	bool bTickedOnce = false;
};
