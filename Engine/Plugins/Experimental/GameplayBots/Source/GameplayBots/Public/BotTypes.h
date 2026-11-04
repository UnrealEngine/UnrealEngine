// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BotTypes.generated.h"

UENUM(BlueprintType)
enum class EBotBehaviorStatus : uint8
{
	Running,
	Succeeded,
	Failed,
	Interrupted
};

USTRUCT(BlueprintType)
struct FBotBehaviorResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Bots")
	FString BehaviorName;

	UPROPERTY(BlueprintReadOnly, Category = "Bots")
	EBotBehaviorStatus Status = EBotBehaviorStatus::Running;

	UPROPERTY(BlueprintReadOnly, Category = "Bots")
	float DurationSeconds = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Bots")
	FString Reason;
};
