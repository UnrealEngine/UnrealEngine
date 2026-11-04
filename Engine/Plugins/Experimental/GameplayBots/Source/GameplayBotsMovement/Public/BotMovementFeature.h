// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotFeature.h"
#include "BotMovementFeature.generated.h"

class AAIController;
class AController;
class APawn;
class UBotComponent;
class UBotNavigationUpdateTrigger;
class UPathFollowingComponent;
struct FAIRequestID;
struct FPathFollowingResult;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnBotMoveBlocked, UBotComponent*, Bot, FVector, BlockedLocation, int32, Attempt);

enum class EBotMoveRecovery : uint8
{
	None,
	UnstuckMove,
	WaitToRepath,
	/** In the air (a jump pad, a fall): steer at the goal, path once landed. */
	Airborne,
	/** Off the navmesh: straight to the nearest navmesh point, then path. */
	ReturnToNavmesh,
	/** No full path: along the partial path to the reachable point closest to the goal. */
	ApproachEdge,
	/** No full path: straight at the goal, off the ledge; paths again once landed. */
	StepOff
};

/**
 * Moves the bot's pawn on the navmesh, for AI and player controllers alike (a player controller moves the pawn it controls locally:
 * standalone, or the listen server's own player). Owns the movement channel: it stops whenever a behavior ends.
 * A stuck move recovers on its own: the game's UnblockPath or unstuck moves, then a new path; after MaxRepathAttempts the behavior fails.
 * The world adapter's copy also sets up runtime navigation (bGenerateNavigationAtRuntime, NavigationUpdateTriggers).
 */
UCLASS(Blueprintable, meta = (DisplayName = "Movement"))
class GAMEPLAYBOTSMOVEMENT_API UBotMovementFeature : public UBotFeature
{
	GENERATED_BODY()

public:
	/**
	 * Path following drives the pawn through acceleration, like player input, instead of setting its velocity.
	 * Animation that keys off acceleration then plays on every machine.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	bool bMoveWithAcceleration = true;

	/** A bot that moved less than StuckDistance in this time is stuck and starts getting unstuck. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "0.2"))
	float StuckSeconds = 2.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "1"))
	float StuckDistance = 30.f;

	/** Paths tried again to the same goal before the bot gives up and its behavior fails. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "0"))
	int32 MaxRepathAttempts = 3;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement", meta = (ClampMin = "0"))
	float RepathDelaySeconds = 1.f;

	/**
	 * Off the navmesh, or without a path to the goal, walk straight at the goal instead of failing the move.
	 * Also the base of the planned lightweight mode for games without a navmesh: straight walks with raycast steering around obstacles.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	bool bMoveStraightWithoutNavmesh = false;

	/**
	 * Without a full path (a platform the navmesh has no way down from), walk to the reachable point closest to the goal and step off
	 * toward it, then path again after landing. Off: the move fails at once.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	bool bStepOffLedgesWithoutPath = true;

	/** Jump and step back or sideways before trying again, when the game's UnblockPath did not handle it. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	bool bTryUnstuckMoves = true;

	/** Builds a navmesh when the world has none (read from the world adapter when the world begins play). Console: GameplayBots.Nav.Runtime. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Runtime Navigation")
	bool bGenerateNavigationAtRuntime = false;

	/** When the locked runtime navmesh takes in pending changes (read from the world adapter). Defaults to Levels Changed. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "Runtime Navigation")
	TArray<TObjectPtr<UBotNavigationUpdateTrigger>> NavigationUpdateTriggers;

	/** Attempt is above MaxRepathAttempts when the bot gives up. */
	UPROPERTY(BlueprintAssignable, Category = "Bots")
	FOnBotMoveBlocked OnMoveBlocked;

	UBotMovementFeature();

	/** The bot's movement feature; null when its game has none. */
	static UBotMovementFeature* Get(const UBotComponent* Bot);

	UFUNCTION(BlueprintCallable, Category = "Bots|Movement")
	bool MoveToActor(AActor* Goal, float AcceptanceRadius = 100.f);

	UFUNCTION(BlueprintCallable, Category = "Bots|Movement")
	bool MoveToLocation(const FVector& Goal, float AcceptanceRadius = 100.f);

	/** Walks along WorldDirection (flattened) for Seconds, like holding a stick, without the navmesh; cancels a move to a goal. */
	UFUNCTION(BlueprintCallable, Category = "Bots|Movement")
	void SetMoveInput(const FVector& WorldDirection, float Seconds);

	UFUNCTION(BlueprintCallable, Category = "Bots|Movement")
	void StopMovement();

	/** Why the last move to a goal failed; empty once a new move starts. */
	UFUNCTION(BlueprintPure, Category = "Bots|Movement")
	const FString& GetLastMoveFailure() const { return LastMoveFailure; }

	/** Path following finished the current move goal successfully; its own arrival test, which allows for agent and goal size. */
	UFUNCTION(BlueprintPure, Category = "Bots|Movement")
	bool HasReachedMoveGoal() const { return bReachedMoveGoal; }

	/** Also true while the bot recovers from being stuck. */
	UFUNCTION(BlueprintPure, Category = "Bots|Movement")
	bool IsMoving() const;

	/** A full navmesh path exists from the pawn to Goal. True without navigation data (bots then move in straight lines). */
	UFUNCTION(BlueprintPure, Category = "Bots|Movement")
	bool IsReachable(const FVector& Goal) const;

	/** Measured from the feet, and only on the same level: standing under a goal on a platform is not arriving. */
	static bool HasArrived(const APawn* Pawn, const FVector& Goal, float Radius);

	static bool HasNavigationData(const UWorld* World);

	/** The navigation-relevant geometry of every visible level, without movable components. */
	static FBox CalculateNavigationGeometryBounds(const UWorld* World);

	/**
	 * The bot is stuck on its way to Goal, near BlockedLocation. Clear the way the game's own way (press the door's button, ...)
	 * and return true with the seconds to wait before the bot paths again; false lets the bot try its generic unstuck moves.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Movement")
	bool UnblockPath(AController* Bot, const FVector& Goal, const FVector& BlockedLocation, float& OutWaitSeconds);

	/** Default: ACharacter::Jump. */
	UFUNCTION(BlueprintNativeEvent, Category = "Bots|Movement")
	void Jump(APawn* Pawn);

	/** Area the runtime navmesh covers (read from the world adapter). Default: CalculateNavigationGeometryBounds. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Bots|Navigation")
	FBox GetNavigationBounds() const;

	virtual void InitializeFeature_Implementation(UBotComponent* Bot) override;
	virtual void TickBeforeBehavior(float DeltaSeconds) override;
	virtual void ReleaseFeature_Implementation(UBotComponent* Bot) override;
	virtual void ShutdownFeature_Implementation(UBotComponent* Bot) override;
	virtual FString DescribeState() const override;

private:
	APawn* GetPawn() const;
	AController* GetController() const;
	AAIController* GetAIController() const;
	int32 GetBotIndex() const;
	double GetNow() const;
	void FailBehavior(const TCHAR* Reason);
	void ConfigurePawnMovement();
	bool RequestPathMove(AController& Controller, bool bUsePathfinding);
	bool RequestAIMove(AAIController& AIController, bool bUsePathfinding);
	bool RequestPlayerPathMove(AController& Controller, AActor* GoalActor, const FVector& GoalLocation, float AcceptanceRadius);
	bool StartStepOff();
	void BeginStepOff(double Now);
	void TickStepOff(double Now);
	bool IsOnNavmesh() const;
	bool IsFalling() const;
	bool StartReturnToNavmesh();
	void TickSteering();
	void TickAirborne();
	void TickReturnToNavmesh(double Now);
	void RequestMoveOrFail(const TCHAR* Reason);
	void WarnMovingInStraightLine(const TCHAR* Reason);
	bool SetMoveGoal(AActor* GoalActor, const FVector& GoalLocation, float AcceptanceRadius);
	bool RequestMove();
	FVector GetMoveGoalLocation() const;
	void ClearMoveGoal();
	void ObservePathFollowing();
	void ApplyStuckDetection();
	void HandleMoveFinished(FAIRequestID RequestID, const FPathFollowingResult& Result);
	void TickMoveRecovery(double Now);
	void StartMoveRecovery(double Now);
	void BeginUnstuckMove(double Now);
	void TickMoveInput(double Now);

	TWeakObjectPtr<APawn> MovementConfiguredPawn;
	TWeakObjectPtr<UPathFollowingComponent> ObservedPathFollowing;
	TWeakObjectPtr<AActor> MoveGoalActor;
	FString LastMoveFailure;
	FVector MoveInputDirection = FVector::ZeroVector;
	FVector ReturnToNavmeshLocation = FVector::ZeroVector;
	double MoveInputEndTime = 0.0;
	double RecoveryEndTime = 0.0;
	FVector MoveGoalLocation = FVector::ZeroVector;
	FVector StuckLocation = FVector::ZeroVector;
	FVector UnstuckDirection = FVector::ZeroVector;
	float MoveAcceptanceRadius = 0.f;
	int32 RepathAttempts = 0;
	int32 StepOffAttempts = 0;
	bool bReachedMoveGoal = false;
	EBotMoveRecovery MoveRecovery = EBotMoveRecovery::None;
	bool bWarnedStraightLine = false;
	bool bHasMoveGoal = false;
	bool bMoveBlocked = false;
	/** Walking straight at the goal without path following (a controller that has none, off the navmesh). */
	bool bSteeringToGoal = false;
};
