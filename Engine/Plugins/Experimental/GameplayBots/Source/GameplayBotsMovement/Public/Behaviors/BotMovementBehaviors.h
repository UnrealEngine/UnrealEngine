// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotBehavior.h"
#include "BotMovementBehaviors.generated.h"

class AActor;
class UBotTargetSelector;

/** Paths to the selected actor (navmesh); succeeds within AcceptanceRadius. Needs the movement feature. */
UCLASS(meta = (DisplayName = "Move To"))
class GAMEPLAYBOTSMOVEMENT_API UBotBehavior_MoveTo : public UBotBehavior
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Move To")
	TObjectPtr<UBotTargetSelector> Target;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Move To", meta = (ClampMin = "0"))
	float AcceptanceRadius = 150.f;

	UBotBehavior_MoveTo();

	virtual bool CanStart_Implementation(UBotComponent* Bot) override;
	virtual void StartBehavior_Implementation(UBotComponent* Bot) override;
	virtual EBotBehaviorStatus TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds) override;
	virtual void EndBehavior_Implementation(UBotComponent* Bot, EBotBehaviorStatus Status) override;
	virtual FString GetDisplayName_Implementation() const override;

private:
	/** The selector's goal location, or the goal actor's live location when they are the same (a moving target). */
	FVector GetGoalLocation() const;
	bool MoveToGoal(UBotComponent* Bot) const;

	UPROPERTY(Transient)
	TObjectPtr<AActor> Goal;

	FVector SelectedGoalLocation = FVector::ZeroVector;
	bool bFollowGoalActor = true;
};

/** Stays near the selected actor (escort a teammate, follow a leader) while the selector keeps it valid. */
UCLASS(meta = (DisplayName = "Follow"))
class GAMEPLAYBOTSMOVEMENT_API UBotBehavior_Follow : public UBotBehavior
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Follow")
	TObjectPtr<UBotTargetSelector> Target;

	/** Closes in when farther than this. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Follow", meta = (ClampMin = "50"))
	float FollowDistance = 400.f;

	UBotBehavior_Follow();

	virtual bool CanStart_Implementation(UBotComponent* Bot) override;
	virtual void StartBehavior_Implementation(UBotComponent* Bot) override;
	virtual EBotBehaviorStatus TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds) override;
	virtual void EndBehavior_Implementation(UBotComponent* Bot, EBotBehaviorStatus Status) override;
	virtual FString GetDisplayName_Implementation() const override;

private:
	UPROPERTY(Transient)
	TObjectPtr<AActor> Leader;
};

/** Walks to a random reachable navmesh point around the pawn. */
UCLASS(meta = (DisplayName = "Wander"))
class GAMEPLAYBOTSMOVEMENT_API UBotBehavior_Wander : public UBotBehavior
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wander", meta = (ClampMin = "100"))
	float Radius = 2000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Wander", meta = (ClampMin = "0"))
	float AcceptanceRadius = 150.f;

	UBotBehavior_Wander();

	virtual bool CanStart_Implementation(UBotComponent* Bot) override;
	virtual void StartBehavior_Implementation(UBotComponent* Bot) override;
	virtual EBotBehaviorStatus TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds) override;

private:
	FVector Destination = FVector::ZeroVector;
	bool bHasDestination = false;
};
