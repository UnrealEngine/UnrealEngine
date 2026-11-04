// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotMovementFeature.h"
#include "AIController.h"
#include "BotComponent.h"
#include "BotNavigationUpdateTrigger.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/NavMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameplayBotsLog.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotMovementFeature)

namespace GameplayBots
{
	static constexpr int32 StuckSampleCount = 10;
	static constexpr float UnstuckMoveSeconds = 0.5f;
	static constexpr float ReturnToNavmeshSeconds = 3.f;
	static constexpr float StepOffSeconds = 2.5f;
	static constexpr float MaxApproachEdgeSeconds = 15.f;
	static constexpr int32 MaxStepOffAttempts = 2;
	/** A partial path is worth following only when it gets this much closer to the goal. */
	static constexpr double MinApproachGain = 100.0;
	static constexpr float MaxArrivalHeightDifference = 150.f;
	static const FVector ReturnToNavmeshExtent(400.f, 400.f, 300.f);
	/** Tried when nothing is close: a spawn point or pad area the navmesh leaves out. */
	static const FVector ReturnToNavmeshWideExtent(1500.f, 1500.f, 300.f);
	/** Slower than any walk speed, so the time limit never cuts a straight walk back short. */
	static constexpr double ReturnToNavmeshMinSpeed = 250.0;

	/** Headroom above the highest walkable surface, so agents standing on it are inside the navmesh bounds. */
	static constexpr double NavigationBoundsMargin = 300.0;
}

UBotMovementFeature::UBotMovementFeature()
{
	NavigationUpdateTriggers.Add(CreateDefaultSubobject<UBotNavigationUpdateTrigger_LevelsChanged>(TEXT("LevelsChangedTrigger")));
}

UBotMovementFeature* UBotMovementFeature::Get(const UBotComponent* Bot)
{
	return Bot ? Bot->FindFeature<UBotMovementFeature>() : nullptr;
}

APawn* UBotMovementFeature::GetPawn() const
{
	const UBotComponent* Bot = GetBot();
	return Bot ? Bot->GetPawn() : nullptr;
}

AController* UBotMovementFeature::GetController() const
{
	const UBotComponent* Bot = GetBot();
	return Bot ? Bot->GetController() : nullptr;
}

AAIController* UBotMovementFeature::GetAIController() const
{
	const UBotComponent* Bot = GetBot();
	return Bot ? Bot->GetAIController() : nullptr;
}

int32 UBotMovementFeature::GetBotIndex() const
{
	const UBotComponent* Bot = GetBot();
	return Bot ? Bot->GetBotIndex() : INDEX_NONE;
}

double UBotMovementFeature::GetNow() const
{
	const UBotComponent* Bot = GetBot();
	return Bot ? Bot->GetNow() : 0.0;
}

void UBotMovementFeature::FailBehavior(const TCHAR* Reason)
{
	LastMoveFailure = Reason;
	if (UBotComponent* Bot = GetBot())
	{
		Bot->EndCurrentBehavior(EBotBehaviorStatus::Failed, Reason);
	}
}

void UBotMovementFeature::InitializeFeature_Implementation(UBotComponent* Bot)
{
	ObservePathFollowing();
}

void UBotMovementFeature::TickBeforeBehavior(float DeltaSeconds)
{
	ConfigurePawnMovement();
	TickMoveRecovery(GetNow());
	TickMoveInput(GetNow());
	TickSteering();
}

void UBotMovementFeature::ReleaseFeature_Implementation(UBotComponent* Bot)
{
	StopMovement();
}

void UBotMovementFeature::ShutdownFeature_Implementation(UBotComponent* Bot)
{
	if (UPathFollowingComponent* PathFollowing = ObservedPathFollowing.Get())
	{
		PathFollowing->OnRequestFinished.RemoveAll(this);
	}
	ObservedPathFollowing.Reset();
	ClearMoveGoal();
}

void UBotMovementFeature::ConfigurePawnMovement()
{
	APawn* Pawn = GetPawn();
	if (!bMoveWithAcceleration || !Pawn || MovementConfiguredPawn == Pawn)
	{
		return;
	}
	MovementConfiguredPawn = Pawn;
	if (UNavMovementComponent* Movement = Pawn->FindComponentByClass<UNavMovementComponent>())
	{
		Movement->GetNavMovementProperties()->bUseAccelerationForPaths = true;
	}
}

bool UBotMovementFeature::MoveToActor(AActor* Goal, float AcceptanceRadius)
{
	return Goal && SetMoveGoal(Goal, Goal->GetActorLocation(), AcceptanceRadius);
}

bool UBotMovementFeature::MoveToLocation(const FVector& Goal, float AcceptanceRadius)
{
	return SetMoveGoal(nullptr, Goal, AcceptanceRadius);
}

bool UBotMovementFeature::SetMoveGoal(AActor* GoalActor, const FVector& GoalLocation, float AcceptanceRadius)
{
	const bool bSameGoal = bHasMoveGoal && (GoalActor ? MoveGoalActor == GoalActor : !MoveGoalActor.IsValid() && MoveGoalLocation.Equals(GoalLocation, 1.0));
	const bool bRecovering = bMoveBlocked || MoveRecovery != EBotMoveRecovery::None;
	if (bSameGoal && bRecovering)
	{
		return true;
	}
	if (!bSameGoal)
	{
		ClearMoveGoal();
		LastMoveFailure.Reset();
	}
	MoveInputEndTime = 0.0;
	bReachedMoveGoal = false;

	bHasMoveGoal = true;
	MoveGoalActor = GoalActor;
	MoveGoalLocation = GoalLocation;
	MoveAcceptanceRadius = AcceptanceRadius;
	return RequestMove();
}

bool UBotMovementFeature::RequestMove()
{
	AController* Controller = GetController();
	if (!Controller)
	{
		return false;
	}

	// Paths start on the navmesh: a falling pawn is above it, so it steers with air control until it lands
	if (IsFalling())
	{
		MoveRecovery = EBotMoveRecovery::Airborne;
		ObservePathFollowing();
		return true;
	}

	const bool bOnNavmesh = IsOnNavmesh();
	if (!bOnNavmesh && !bMoveStraightWithoutNavmesh && StartReturnToNavmesh())
	{
		ObservePathFollowing();
		return true;
	}
	bool bRequested = (bOnNavmesh || bMoveStraightWithoutNavmesh) && RequestPathMove(*Controller, bOnNavmesh);
	if (bRequested && bOnNavmesh)
	{
		StepOffAttempts = 0;
	}
	if (!bRequested && bOnNavmesh && bStepOffLedgesWithoutPath && StartStepOff())
	{
		ObservePathFollowing();
		return true;
	}
	if (!bRequested && bOnNavmesh && bMoveStraightWithoutNavmesh)
	{
		WarnMovingInStraightLine(TEXT("no path to the goal"));
		bRequested = RequestPathMove(*Controller, false);
	}
	else if (!bOnNavmesh && bMoveStraightWithoutNavmesh)
	{
		WarnMovingInStraightLine(TEXT("not on the navmesh"));
	}
	UE_CLOGF(!bRequested, LogGameplayBots, Log, "Bot %d: can't move to %ls: %ls", GetBotIndex(), *GetMoveGoalLocation().ToCompactString(),
		bOnNavmesh ? TEXT("no navmesh path") : TEXT("off the navmesh, none within reach"));

	// Player controllers get their path following component on their first path move
	ObservePathFollowing();
	return bRequested;
}

bool UBotMovementFeature::RequestPathMove(AController& Controller, bool bUsePathfinding)
{
	bSteeringToGoal = false;
	if (AAIController* AIController = Cast<AAIController>(&Controller))
	{
		return RequestAIMove(*AIController, bUsePathfinding);
	}
	if (!bUsePathfinding)
	{
		bSteeringToGoal = true;
		return true;
	}
	return RequestPlayerPathMove(Controller, MoveGoalActor.Get(), MoveGoalLocation, MoveAcceptanceRadius);
}

bool UBotMovementFeature::RequestPlayerPathMove(AController& Controller, AActor* GoalActor, const FVector& GoalLocation, float AcceptanceRadius)
{
	APawn* Pawn = GetPawn();
	if (!Pawn)
	{
		return false;
	}

	UPathFollowingComponent* PathFollowing = Controller.FindComponentByClass<UPathFollowingComponent>();
	if (!PathFollowing)
	{
		// What the engine's simple moves add to a player controller
		PathFollowing = NewObject<UPathFollowingComponent>(&Controller);
		PathFollowing->RegisterComponentWithWorld(Controller.GetWorld());
		PathFollowing->Initialize();
	}

	UNavigationPath* Path = GoalActor
		? UNavigationSystemV1::FindPathToActorSynchronously(Pawn, Pawn->GetNavAgentLocation(), GoalActor, 50.f, Pawn)
		: UNavigationSystemV1::FindPathToLocationSynchronously(Pawn, Pawn->GetNavAgentLocation(), GoalLocation, Pawn);
	// No partial paths, as for AI moves
	if (!Path || !Path->IsValid() || Path->IsPartial())
	{
		return false;
	}

	FAIMoveRequest Request = GoalActor ? FAIMoveRequest(GoalActor) : FAIMoveRequest(GoalLocation);
	Request.SetAcceptanceRadius(AcceptanceRadius);
	Request.SetAllowPartialPath(false);
	if (GoalActor)
	{
		Path->GetPath()->SetGoalActorObservation(*GoalActor, 100.f);
	}
	return PathFollowing->RequestMove(Request, Path->GetPath()).IsValid();
}

bool UBotMovementFeature::StartStepOff()
{
	APawn* Pawn = GetPawn();
	AController* Controller = GetController();
	if (!Pawn || !Controller || StepOffAttempts >= GameplayBots::MaxStepOffAttempts)
	{
		return false;
	}
	++StepOffAttempts;

	const FVector Goal = GetMoveGoalLocation();
	const FVector Start = Pawn->GetNavAgentLocation();
	const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(Pawn, Start, Goal, Pawn);
	const bool bHasPartialPath = Path && Path->IsValid() && Path->IsPartial() && Path->PathPoints.Num() > 0;
	const FVector Edge = bHasPartialPath ? Path->PathPoints.Last() : Start;
	const bool bEdgeIsCloser = bHasPartialPath && FVector::Dist2D(Edge, Goal) < FVector::Dist2D(Start, Goal) - GameplayBots::MinApproachGain;

	UE_LOGF(LogGameplayBots, Log, "Bot %d: no path to %ls, %ls and stepping off toward it (attempt %d of %d)", GetBotIndex(), *Goal.ToCompactString(),
		bEdgeIsCloser ? *FString::Printf(TEXT("walking to the closest reachable point %s"), *Edge.ToCompactString()) : TEXT("already at the closest reachable point"),
		StepOffAttempts, GameplayBots::MaxStepOffAttempts);

	if (!bEdgeIsCloser)
	{
		BeginStepOff(GetNow());
		return true;
	}

	bool bApproaching = false;
	if (AAIController* AIController = Cast<AAIController>(Controller))
	{
		bApproaching = AIController->MoveToLocation(Edge, MoveAcceptanceRadius * 0.5f, true, true, true, true, nullptr, false) != EPathFollowingRequestResult::Failed;
	}
	else
	{
		bApproaching = RequestPlayerPathMove(*Controller, nullptr, Edge, MoveAcceptanceRadius * 0.5f);
	}
	if (!bApproaching)
	{
		BeginStepOff(GetNow());
		return true;
	}
	MoveRecovery = EBotMoveRecovery::ApproachEdge;
	RecoveryEndTime = GetNow() + GameplayBots::MaxApproachEdgeSeconds;
	return true;
}

void UBotMovementFeature::BeginStepOff(double Now)
{
	if (AController* Controller = GetController())
	{
		Controller->StopMovement();
	}
	MoveRecovery = EBotMoveRecovery::StepOff;
	RecoveryEndTime = Now + GameplayBots::StepOffSeconds;
}

void UBotMovementFeature::TickStepOff(double Now)
{
	if (IsFalling())
	{
		// Off the ledge: the airborne recovery steers and paths again after landing
		MoveRecovery = EBotMoveRecovery::Airborne;
		return;
	}

	if (MoveRecovery == EBotMoveRecovery::ApproachEdge)
	{
		const UPathFollowingComponent* PathFollowing = ObservedPathFollowing.Get();
		const bool bStillApproaching = PathFollowing && PathFollowing->GetStatus() == EPathFollowingStatus::Moving;
		if (bStillApproaching && Now < RecoveryEndTime)
		{
			return;
		}
		BeginStepOff(Now);
		return;
	}

	if (Now >= RecoveryEndTime)
	{
		MoveRecovery = EBotMoveRecovery::None;
		// Maybe the goal is above: path again from here, failing the behavior when there is still none
		RequestMoveOrFail(TEXT("no path to the goal"));
		return;
	}
	if (APawn* Pawn = GetPawn())
	{
		Pawn->AddMovementInput((GetMoveGoalLocation() - Pawn->GetActorLocation()).GetSafeNormal2D());
	}
}

void UBotMovementFeature::TickSteering()
{
	APawn* Pawn = GetPawn();
	if (!bSteeringToGoal || !Pawn)
	{
		return;
	}

	const FVector Goal = GetMoveGoalLocation();
	if (HasArrived(Pawn, Goal, MoveAcceptanceRadius))
	{
		bSteeringToGoal = false;
		RepathAttempts = 0;
		return;
	}
	Pawn->AddMovementInput((Goal - Pawn->GetActorLocation()).GetSafeNormal2D());
}

FVector UBotMovementFeature::GetMoveGoalLocation() const
{
	const AActor* GoalActor = MoveGoalActor.Get();
	return GoalActor ? GoalActor->GetActorLocation() : MoveGoalLocation;
}

void UBotMovementFeature::ClearMoveGoal()
{
	bHasMoveGoal = false;
	bReachedMoveGoal = false;
	bMoveBlocked = false;
	bSteeringToGoal = false;
	MoveGoalActor.Reset();
	RepathAttempts = 0;
	StepOffAttempts = 0;
	MoveRecovery = EBotMoveRecovery::None;
}

void UBotMovementFeature::ObservePathFollowing()
{
	const AController* Controller = GetController();
	UPathFollowingComponent* PathFollowing = Controller ? Controller->FindComponentByClass<UPathFollowingComponent>() : nullptr;
	if (!PathFollowing || ObservedPathFollowing == PathFollowing)
	{
		return;
	}

	ObservedPathFollowing = PathFollowing;
	PathFollowing->OnRequestFinished.AddUObject(this, &UBotMovementFeature::HandleMoveFinished);
	ApplyStuckDetection();
}

void UBotMovementFeature::ApplyStuckDetection()
{
	if (UPathFollowingComponent* PathFollowing = ObservedPathFollowing.Get())
	{
		PathFollowing->SetBlockDetection(StuckDistance, StuckSeconds / GameplayBots::StuckSampleCount, GameplayBots::StuckSampleCount);
		PathFollowing->SetBlockDetectionState(true);
	}
}

void UBotMovementFeature::HandleMoveFinished(FAIRequestID RequestID, const FPathFollowingResult& Result)
{
	// Called from inside path following: the recovery runs on the next tick
	if (Result.Code == EPathFollowingResult::Blocked && bHasMoveGoal)
	{
		bMoveBlocked = true;
		const APawn* Pawn = GetPawn();
		StuckLocation = Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector;
	}
	else if (Result.IsSuccess())
	{
		RepathAttempts = 0;
		bReachedMoveGoal = bHasMoveGoal;
	}
}

void UBotMovementFeature::TickMoveRecovery(double Now)
{
	if (bMoveBlocked)
	{
		bMoveBlocked = false;
		StartMoveRecovery(Now);
		return;
	}

	if (MoveRecovery == EBotMoveRecovery::UnstuckMove)
	{
		if (Now < RecoveryEndTime)
		{
			if (APawn* Pawn = GetPawn())
			{
				Pawn->AddMovementInput(UnstuckDirection);
			}
			return;
		}
		MoveRecovery = EBotMoveRecovery::WaitToRepath;
		RecoveryEndTime = Now + RepathDelaySeconds;
	}

	if (MoveRecovery == EBotMoveRecovery::WaitToRepath && Now >= RecoveryEndTime)
	{
		MoveRecovery = EBotMoveRecovery::None;
		RequestMoveOrFail(TEXT("no path to the goal"));
	}
	else if (MoveRecovery == EBotMoveRecovery::Airborne)
	{
		TickAirborne();
	}
	else if (MoveRecovery == EBotMoveRecovery::ReturnToNavmesh)
	{
		TickReturnToNavmesh(Now);
	}
	else if (MoveRecovery == EBotMoveRecovery::ApproachEdge || MoveRecovery == EBotMoveRecovery::StepOff)
	{
		TickStepOff(Now);
	}
}

void UBotMovementFeature::RequestMoveOrFail(const TCHAR* Reason)
{
	if (!RequestMove())
	{
		ClearMoveGoal();
		FailBehavior(Reason);
	}
}

void UBotMovementFeature::TickAirborne()
{
	if (IsFalling())
	{
		// Path following drives the pawn while it crosses a nav link; otherwise steer at the goal (off a bounce pad, onto a ledge)
		const UPathFollowingComponent* PathFollowing = ObservedPathFollowing.Get();
		APawn* Pawn = GetPawn();
		if (Pawn && !(PathFollowing && PathFollowing->GetStatus() == EPathFollowingStatus::Moving))
		{
			Pawn->AddMovementInput((GetMoveGoalLocation() - Pawn->GetActorLocation()).GetSafeNormal2D());
		}
		return;
	}
	MoveRecovery = EBotMoveRecovery::None;
	RequestMoveOrFail(TEXT("no path after landing"));
}

bool UBotMovementFeature::StartReturnToNavmesh()
{
	const APawn* Pawn = GetPawn();
	const UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	FNavLocation NavLocation;
	const bool bFound = Pawn && NavigationSystem
		&& (NavigationSystem->ProjectPointToNavigation(Pawn->GetNavAgentLocation(), NavLocation, GameplayBots::ReturnToNavmeshExtent)
			|| NavigationSystem->ProjectPointToNavigation(Pawn->GetNavAgentLocation(), NavLocation, GameplayBots::ReturnToNavmeshWideExtent));
	if (!bFound)
	{
		return false;
	}

	UE_LOGF(LogGameplayBots, Log, "Bot %d: off the navmesh at %ls, stepping back on at %ls", GetBotIndex(), *Pawn->GetActorLocation().ToCompactString(), *NavLocation.Location.ToCompactString());
	if (AAIController* AIController = GetAIController())
	{
		AIController->MoveToLocation(NavLocation.Location, 20.f, false, false);
	}
	ReturnToNavmeshLocation = NavLocation.Location;
	MoveRecovery = EBotMoveRecovery::ReturnToNavmesh;
	const double WalkSeconds = FVector::Dist2D(Pawn->GetActorLocation(), NavLocation.Location) / GameplayBots::ReturnToNavmeshMinSpeed;
	RecoveryEndTime = GetNow() + FMath::Max<double>(GameplayBots::ReturnToNavmeshSeconds, WalkSeconds);
	return true;
}

void UBotMovementFeature::TickReturnToNavmesh(double Now)
{
	const bool bBackOnNavmesh = IsOnNavmesh();
	if (!bBackOnNavmesh && Now < RecoveryEndTime)
	{
		// AI controllers walk there with path following; a player controller has none for straight moves
		APawn* Pawn = GetPawn();
		if (Pawn && !GetAIController())
		{
			Pawn->AddMovementInput((ReturnToNavmeshLocation - Pawn->GetActorLocation()).GetSafeNormal2D());
		}
		return;
	}

	MoveRecovery = EBotMoveRecovery::None;
	if (!bBackOnNavmesh)
	{
		// Not again: a pawn the straight move can't bring back would retry forever
		ClearMoveGoal();
		FailBehavior(TEXT("could not get back on the navmesh"));
		return;
	}
	RequestMoveOrFail(TEXT("no path from the navmesh"));
}

void UBotMovementFeature::StartMoveRecovery(double Now)
{
	const FVector Goal = GetMoveGoalLocation();
	++RepathAttempts;
	OnMoveBlocked.Broadcast(GetBot(), StuckLocation, RepathAttempts);

	if (RepathAttempts > MaxRepathAttempts)
	{
		UE_LOGF(LogGameplayBots, Log, "Bot %d: still stuck at %ls after %d new paths to %ls, giving up",
			GetBotIndex(), *StuckLocation.ToCompactString(), MaxRepathAttempts, *Goal.ToCompactString());
		ClearMoveGoal();
		FailBehavior(TEXT("path blocked"));
		return;
	}

	UE_LOGF(LogGameplayBots, Log, "Bot %d: stuck at %ls on the way to %ls (attempt %d of %d)",
		GetBotIndex(), *StuckLocation.ToCompactString(), *Goal.ToCompactString(), RepathAttempts, MaxRepathAttempts);

	float WaitSeconds = 0.f;
	if (UnblockPath(GetController(), Goal, StuckLocation, WaitSeconds))
	{
		MoveRecovery = EBotMoveRecovery::WaitToRepath;
		RecoveryEndTime = Now + FMath::Max(WaitSeconds, 0.f);
	}
	else if (bTryUnstuckMoves)
	{
		BeginUnstuckMove(Now);
	}
	else
	{
		MoveRecovery = EBotMoveRecovery::WaitToRepath;
		RecoveryEndTime = Now + RepathDelaySeconds;
	}
}

void UBotMovementFeature::BeginUnstuckMove(double Now)
{
	// Back away from the goal first, then try each side
	APawn* Pawn = GetPawn();
	const FVector ToGoal = Pawn ? (GetMoveGoalLocation() - Pawn->GetActorLocation()).GetSafeNormal2D() : FVector::ForwardVector;
	const FVector Side = FVector::CrossProduct(ToGoal, FVector::UpVector);
	const FVector Directions[] = { -ToGoal, Side, -Side };
	UnstuckDirection = Directions[(RepathAttempts - 1) % UE_ARRAY_COUNT(Directions)];

	if (AController* Controller = GetController())
	{
		Controller->StopMovement();
	}
	Jump(Pawn);
	MoveRecovery = EBotMoveRecovery::UnstuckMove;
	RecoveryEndTime = Now + GameplayBots::UnstuckMoveSeconds;
}

bool UBotMovementFeature::RequestAIMove(AAIController& AIController, bool bUsePathfinding)
{
	AActor* GoalActor = MoveGoalActor.Get();
	// No partial paths: one ends at the nearest reachable point (under a goal on a platform) and the bot would wait there forever
	const EPathFollowingRequestResult::Type Result = GoalActor
		? AIController.MoveToActor(GoalActor, MoveAcceptanceRadius, true, bUsePathfinding, true, nullptr, false)
		: AIController.MoveToLocation(MoveGoalLocation, MoveAcceptanceRadius, true, bUsePathfinding, bUsePathfinding, true, nullptr, false);
	return Result != EPathFollowingRequestResult::Failed;
}

bool UBotMovementFeature::IsOnNavmesh() const
{
	const APawn* Pawn = GetPawn();
	const UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	FNavLocation NavLocation;
	return Pawn && NavigationSystem && NavigationSystem->GetDefaultNavDataInstance()
		&& NavigationSystem->ProjectPointToNavigation(Pawn->GetNavAgentLocation(), NavLocation);
}

bool UBotMovementFeature::IsFalling() const
{
	const APawn* Pawn = GetPawn();
	const UPawnMovementComponent* Movement = Pawn ? Pawn->GetMovementComponent() : nullptr;
	return Movement && Movement->IsFalling();
}

void UBotMovementFeature::WarnMovingInStraightLine(const TCHAR* Reason)
{
	UE_CLOGF(!bWarnedStraightLine, LogGameplayBots, Warning, "Bot %d: %ls, moving in a straight line (logged once per bot)", GetBotIndex(), Reason);
	UE_CLOGF(bWarnedStraightLine, LogGameplayBots, Verbose, "Bot %d: %ls, moving in a straight line", GetBotIndex(), Reason);
	bWarnedStraightLine = true;
}

void UBotMovementFeature::SetMoveInput(const FVector& WorldDirection, float Seconds)
{
	StopMovement();
	MoveInputDirection = WorldDirection.GetSafeNormal2D();
	MoveInputEndTime = Seconds > 0.f && !MoveInputDirection.IsZero() ? GetNow() + Seconds : 0.0;
}

void UBotMovementFeature::TickMoveInput(double Now)
{
	APawn* Pawn = GetPawn();
	if (Pawn && Now < MoveInputEndTime)
	{
		Pawn->AddMovementInput(MoveInputDirection);
	}
}

void UBotMovementFeature::StopMovement()
{
	MoveInputEndTime = 0.0;
	ClearMoveGoal();
	if (AController* Controller = GetController())
	{
		Controller->StopMovement();
	}
}

bool UBotMovementFeature::IsMoving() const
{
	const UPathFollowingComponent* PathFollowing = ObservedPathFollowing.Get();
	const bool bFollowingPath = PathFollowing && PathFollowing->GetStatus() == EPathFollowingStatus::Moving;
	return bFollowingPath || bMoveBlocked || bSteeringToGoal || MoveRecovery != EBotMoveRecovery::None || GetNow() < MoveInputEndTime;
}

bool UBotMovementFeature::IsReachable(const FVector& Goal) const
{
	APawn* Pawn = GetPawn();
	if (!Pawn)
	{
		return false;
	}
	if (!HasNavigationData(GetWorld()))
	{
		return true;
	}

	const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(Pawn, Pawn->GetNavAgentLocation(), Goal, Pawn);
	return Path && Path->IsValid() && !Path->IsPartial();
}

bool UBotMovementFeature::HasArrived(const APawn* Pawn, const FVector& Goal, float Radius)
{
	if (!Pawn)
	{
		return false;
	}
	const FVector Feet = Pawn->GetNavAgentLocation();
	return FVector::Dist2D(Feet, Goal) <= Radius && FMath::Abs(Feet.Z - Goal.Z) <= GameplayBots::MaxArrivalHeightDifference;
}

bool UBotMovementFeature::HasNavigationData(const UWorld* World)
{
	const UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	return NavigationSystem && NavigationSystem->GetDefaultNavDataInstance() != nullptr;
}

bool UBotMovementFeature::UnblockPath_Implementation(AController* Bot, const FVector& Goal, const FVector& BlockedLocation, float& OutWaitSeconds)
{
	OutWaitSeconds = 0.f;
	return false;
}

void UBotMovementFeature::Jump_Implementation(APawn* Pawn)
{
	if (ACharacter* Character = Cast<ACharacter>(Pawn))
	{
		Character->Jump();
	}
}

FBox UBotMovementFeature::GetNavigationBounds_Implementation() const
{
	return CalculateNavigationGeometryBounds(GetWorld());
}

FBox UBotMovementFeature::CalculateNavigationGeometryBounds(const UWorld* World)
{
	// Only geometry the navmesh is built from: level bounds would also count pawns, debug helpers and the bounds volume itself.
	// Movable components are left out: doors stay inside the level anyway, and props falling out of the world grew the bounds by kilometres
	FBox Bounds(ForceInit);
	if (!World)
	{
		return Bounds;
	}

	for (const ULevel* Level : World->GetLevels())
	{
		if (!Level || !Level->bIsVisible)
		{
			continue;
		}
		for (const AActor* Actor : Level->Actors)
		{
			if (!Actor || Actor->IsA<APawn>())
			{
				continue;
			}
			Actor->ForEachComponent<UPrimitiveComponent>(false, [&Bounds](const UPrimitiveComponent* Component)
			{
				if (Component->IsRegistered() && Component->Mobility != EComponentMobility::Movable && Component->IsNavigationRelevant())
				{
					Bounds += Component->Bounds.GetBox();
				}
			});
		}
	}
	return Bounds.IsValid ? Bounds.ExpandBy(GameplayBots::NavigationBoundsMargin) : Bounds;
}

FString UBotMovementFeature::DescribeState() const
{
	TArray<FString> Parts;
	if (GetNow() < MoveInputEndTime)
	{
		Parts.Add(FString::Printf(TEXT("move=input %s"), *MoveInputDirection.ToCompactString()));
	}
	else if (bHasMoveGoal)
	{
		const FVector Goal = GetMoveGoalLocation();
		const bool bArrived = bReachedMoveGoal || HasArrived(GetPawn(), Goal, MoveAcceptanceRadius);
		const TCHAR* MoveState = IsMoving() ? TEXT("to") : bArrived ? TEXT("arrived") : TEXT("stopped");
		Parts.Add(FString::Printf(TEXT("move=%s %s"), MoveState, *Goal.ToCompactString()));
	}
	if (RepathAttempts > 0)
	{
		Parts.Add(FString::Printf(TEXT("stuck=%d"), RepathAttempts));
	}
	if (!LastMoveFailure.IsEmpty())
	{
		Parts.Add(FString::Printf(TEXT("moveFailed=\"%s\""), *LastMoveFailure));
	}
	return FString::Join(Parts, TEXT(" "));
}
