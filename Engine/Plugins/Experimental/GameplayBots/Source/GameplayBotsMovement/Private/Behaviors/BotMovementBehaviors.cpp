// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/BotMovementBehaviors.h"
#include "BotComponent.h"
#include "BotMovementFeature.h"
#include "BotTargetSelector.h"
#include "BotsSubsystem.h"
#include "GameFramework/Pawn.h"
#include "NavigationSystem.h"
#include "Selectors/BotTargetSelectors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotMovementBehaviors)

UBotBehavior_MoveTo::UBotBehavior_MoveTo()
{
	RequiredFeatures.Add(UBotMovementFeature::StaticClass());
}

bool UBotBehavior_MoveTo::CanStart_Implementation(UBotComponent* Bot)
{
	return UBotMovementFeature::Get(Bot) && Target && Target->SelectTarget(Bot) != nullptr;
}

void UBotBehavior_MoveTo::StartBehavior_Implementation(UBotComponent* Bot)
{
	Goal = Target ? Target->SelectTarget(Bot) : nullptr;
	UBotsSubsystem* Bots = UBotsSubsystem::Get(this);
	if (Goal && Target->MaxBotsPerTarget > 0 && Bots)
	{
		Bots->ClaimTarget(Bot, Goal);
	}
	if (Goal)
	{
		SelectedGoalLocation = Target->GetGoalLocation(Bot, Goal);
		bFollowGoalActor = SelectedGoalLocation.Equals(Goal->GetActorLocation(), 1.0);
		MoveToGoal(Bot);
	}
}

FVector UBotBehavior_MoveTo::GetGoalLocation() const
{
	return bFollowGoalActor && Goal ? Goal->GetActorLocation() : SelectedGoalLocation;
}

bool UBotBehavior_MoveTo::MoveToGoal(UBotComponent* Bot) const
{
	UBotMovementFeature* Movement = UBotMovementFeature::Get(Bot);
	if (!Movement)
	{
		return false;
	}
	return bFollowGoalActor ? Movement->MoveToActor(Goal, AcceptanceRadius) : Movement->MoveToLocation(SelectedGoalLocation, AcceptanceRadius);
}

EBotBehaviorStatus UBotBehavior_MoveTo::TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	const UBotMovementFeature* Movement = UBotMovementFeature::Get(Bot);
	if (!Movement || !IsValid(Goal) || !Target->IsTargetValid(Bot, Goal))
	{
		return EBotBehaviorStatus::Failed;
	}
	const bool bArrived = Movement->HasReachedMoveGoal() || UBotMovementFeature::HasArrived(Bot->GetPawn(), GetGoalLocation(), AcceptanceRadius * 1.5f);
	if (bArrived)
	{
		return EBotBehaviorStatus::Succeeded;
	}
	if (!Movement->IsMoving() && !MoveToGoal(Bot))
	{
		return EBotBehaviorStatus::Failed;
	}
	return EBotBehaviorStatus::Running;
}

void UBotBehavior_MoveTo::EndBehavior_Implementation(UBotComponent* Bot, EBotBehaviorStatus Status)
{
	if (UBotsSubsystem* Bots = UBotsSubsystem::Get(this))
	{
		Bots->ReleaseTarget(Bot);
	}
	Goal = nullptr;
}

FString UBotBehavior_MoveTo::GetDisplayName_Implementation() const
{
	const UBotTargetSelector_NearestActorOfClass* ClassSelector = Cast<UBotTargetSelector_NearestActorOfClass>(Target);
	if (ClassSelector && ClassSelector->ActorClass)
	{
		return FString::Printf(TEXT("MoveTo(%s)"), *ClassSelector->ActorClass->GetName());
	}
	return FString::Printf(TEXT("MoveTo(%s)"), Target ? *Target->GetClass()->GetName() : TEXT("none"));
}

UBotBehavior_Follow::UBotBehavior_Follow()
{
	RequiredFeatures.Add(UBotMovementFeature::StaticClass());
}

bool UBotBehavior_Follow::CanStart_Implementation(UBotComponent* Bot)
{
	return UBotMovementFeature::Get(Bot) && Target && Target->SelectTarget(Bot) != nullptr;
}

void UBotBehavior_Follow::StartBehavior_Implementation(UBotComponent* Bot)
{
	Leader = Target ? Target->SelectTarget(Bot) : nullptr;
	UBotsSubsystem* Bots = UBotsSubsystem::Get(this);
	if (Leader && Target->MaxBotsPerTarget > 0 && Bots)
	{
		Bots->ClaimTarget(Bot, Leader);
	}
}

EBotBehaviorStatus UBotBehavior_Follow::TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	// A leader that is gone or no longer selected (the carrier dropped the flag) ends the escort; that is not a failure
	if (!IsValid(Leader) || !Target->IsTargetValid(Bot, Leader))
	{
		return EBotBehaviorStatus::Succeeded;
	}
	UBotMovementFeature* Movement = UBotMovementFeature::Get(Bot);
	if (!Movement)
	{
		return EBotBehaviorStatus::Failed;
	}
	const bool bClose = UBotMovementFeature::HasArrived(Bot->GetPawn(), Leader->GetActorLocation(), FollowDistance);
	if (bClose && Movement->IsMoving())
	{
		Movement->StopMovement();
	}
	else if (!bClose && !Movement->IsMoving() && !Movement->MoveToActor(Leader, FollowDistance * 0.5f))
	{
		return EBotBehaviorStatus::Failed;
	}
	return EBotBehaviorStatus::Running;
}

void UBotBehavior_Follow::EndBehavior_Implementation(UBotComponent* Bot, EBotBehaviorStatus Status)
{
	if (UBotsSubsystem* Bots = UBotsSubsystem::Get(this))
	{
		Bots->ReleaseTarget(Bot);
	}
	if (UBotMovementFeature* Movement = UBotMovementFeature::Get(Bot))
	{
		Movement->StopMovement();
	}
	Leader = nullptr;
}

FString UBotBehavior_Follow::GetDisplayName_Implementation() const
{
	return FString::Printf(TEXT("Follow(%s)"), Target ? *Target->GetClass()->GetName() : TEXT("none"));
}

UBotBehavior_Wander::UBotBehavior_Wander()
{
	Priority = 1.f;
	TimeoutSeconds = 15.f;
	RequiredFeatures.Add(UBotMovementFeature::StaticClass());
}

bool UBotBehavior_Wander::CanStart_Implementation(UBotComponent* Bot)
{
	return UBotMovementFeature::Get(Bot) != nullptr;
}

void UBotBehavior_Wander::StartBehavior_Implementation(UBotComponent* Bot)
{
	bHasDestination = false;
	const APawn* Pawn = Bot->GetPawn();
	UBotMovementFeature* Movement = UBotMovementFeature::Get(Bot);
	if (!Pawn || !Movement)
	{
		return;
	}

	const UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	FNavLocation RandomPoint;
	if (NavigationSystem && NavigationSystem->GetRandomReachablePointInRadius(Pawn->GetActorLocation(), Radius, RandomPoint))
	{
		Destination = RandomPoint.Location;
	}
	else
	{
		Destination = Pawn->GetActorLocation() + FRotator(0.f, FMath::FRandRange(0.f, 360.f), 0.f).Vector() * FMath::FRandRange(AcceptanceRadius * 2.f, Radius);
	}
	bHasDestination = Movement->MoveToLocation(Destination, AcceptanceRadius);
}

EBotBehaviorStatus UBotBehavior_Wander::TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	const UBotMovementFeature* Movement = UBotMovementFeature::Get(Bot);
	if (!bHasDestination || !Movement)
	{
		return EBotBehaviorStatus::Failed;
	}
	const bool bArrived = Movement->HasReachedMoveGoal() || UBotMovementFeature::HasArrived(Bot->GetPawn(), Destination, AcceptanceRadius * 1.5f);
	if (bArrived)
	{
		return EBotBehaviorStatus::Succeeded;
	}
	return Movement->IsMoving() ? EBotBehaviorStatus::Running : EBotBehaviorStatus::Failed;
}
