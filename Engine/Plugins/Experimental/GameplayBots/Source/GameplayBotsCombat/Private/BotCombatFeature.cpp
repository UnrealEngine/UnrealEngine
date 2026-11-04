// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotCombatFeature.h"
#include "AIController.h"
#include "BotComponent.h"
#include "BotGameAdapter.h"
#include "BotQueries.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayBotsLog.h"
#include "GenericTeamAgentInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotCombatFeature)

namespace GameplayBots
{
	/** Between counted shots when the feature holds the trigger down (RefireIntervalSeconds 0). */
	static constexpr float DefaultShotIntervalSeconds = 0.3f;
}

UBotCombatFeature* UBotCombatFeature::Get(const UBotComponent* Bot)
{
	return Bot ? Bot->FindFeature<UBotCombatFeature>() : nullptr;
}

void UBotCombatFeature::SetAimTarget(AActor* Target)
{
	AimTarget = Target;
	AimLocation.Reset();
	const UBotComponent* Bot = GetBot();
	if (AAIController* AIController = Bot ? Bot->GetAIController() : nullptr)
	{
		AIController->SetFocus(Target);
	}
}

void UBotCombatFeature::SetAimLocation(const FVector& Location)
{
	AimTarget = nullptr;
	AimLocation = Location;
	const UBotComponent* Bot = GetBot();
	if (AAIController* AIController = Bot ? Bot->GetAIController() : nullptr)
	{
		AIController->SetFocalPoint(Location);
	}
}

void UBotCombatFeature::ClearAimTarget()
{
	AimTarget = nullptr;
	AimLocation.Reset();
	const UBotComponent* Bot = GetBot();
	if (AAIController* AIController = Bot ? Bot->GetAIController() : nullptr)
	{
		AIController->ClearFocus(EAIFocusPriority::Gameplay);
	}
}

void UBotCombatFeature::StartFiring()
{
	const UBotComponent* Bot = GetBot();
	APawn* Pawn = Bot ? Bot->GetPawn() : nullptr;
	if (Pawn && FiringPawn != Pawn)
	{
		FiringPawn = Pawn;
		StartFire(Pawn);
		bTriggerHeld = true;
		NextTriggerToggleTime = Bot->GetNow() + GetRefireInterval() * 0.5f;
	}
}

void UBotCombatFeature::StopFiring()
{
	if (IsValid(FiringPawn))
	{
		StopFire(FiringPawn);
	}
	FiringPawn = nullptr;
	bTriggerHeld = false;
	ShotsLeft = 0;
}

void UBotCombatFeature::FireShots(int32 Count)
{
	StopFiring();
	if (Count > 0)
	{
		ShotsLeft = Count;
		StartFiring();
		if (!FiringPawn)
		{
			ShotsLeft = 0;
		}
	}
}

float UBotCombatFeature::GetRefireInterval() const
{
	return ShotsLeft > 0 ? FMath::Max(RefireIntervalSeconds, GameplayBots::DefaultShotIntervalSeconds) : RefireIntervalSeconds;
}

void UBotCombatFeature::TickRefire()
{
	const UBotComponent* Bot = GetBot();
	const float Interval = GetRefireInterval();
	if (!Bot || !IsValid(FiringPawn) || Interval <= 0.f || Bot->GetNow() < NextTriggerToggleTime)
	{
		return;
	}

	// Half the interval pressed, half released
	NextTriggerToggleTime = Bot->GetNow() + Interval * 0.5f;
	if (!bTriggerHeld)
	{
		StartFire(FiringPawn);
		bTriggerHeld = true;
		return;
	}
	StopFire(FiringPawn);
	bTriggerHeld = false;
	if (ShotsLeft > 0 && --ShotsLeft == 0)
	{
		FiringPawn = nullptr;
	}
}

bool UBotCombatFeature::IsVisibleEnemy(APawn* Candidate) const
{
	const UBotComponent* Bot = GetBot();
	APawn* Self = Bot ? Bot->GetPawn() : nullptr;
	const UBotGameAdapter* Adapter = Bot ? Bot->GetGameAdapter() : nullptr;
	return Self && Candidate && (!Adapter || Adapter->IsAlive(Candidate)) && AreHostile(Self, Candidate) && GameplayBots::HasLineOfSight(Self, Candidate);
}

void UBotCombatFeature::TickFeature_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	UpdateAimForPlayerController();
	TickRefire();
}

void UBotCombatFeature::UpdateAimForPlayerController() const
{
	const UBotComponent* Bot = GetBot();
	APlayerController* PlayerController = Bot ? Cast<APlayerController>(Bot->GetOwner()) : nullptr;
	const APawn* Pawn = Bot ? Bot->GetPawn() : nullptr;
	if (PlayerController && Pawn && (AimTarget || AimLocation))
	{
		const FVector AimPoint = AimTarget ? AimTarget->GetActorLocation() : AimLocation.GetValue();
		PlayerController->SetControlRotation((AimPoint - Pawn->GetPawnViewLocation()).Rotation());
	}
}

void UBotCombatFeature::ReleaseFeature_Implementation(UBotComponent* Bot)
{
	StopFiring();
	ClearAimTarget();
}

void UBotCombatFeature::ShutdownFeature_Implementation(UBotComponent* Bot)
{
	StopFiring();
	ClearAimTarget();
}

FString UBotCombatFeature::DescribeState() const
{
	const FString AimText = AimTarget ? FString::Printf(TEXT("aim=%s"), *AimTarget->GetName())
		: AimLocation ? FString::Printf(TEXT("aim=%s"), *AimLocation->ToCompactString()) : FString();
	const FString FireText = !IsFiring() ? FString() : ShotsLeft > 0 ? FString::Printf(TEXT("firing(%d shots left)"), ShotsLeft) : FString(TEXT("firing"));
	return AimText.IsEmpty() || FireText.IsEmpty() ? AimText + FireText : AimText + TEXT(" ") + FireText;
}

bool UBotCombatFeature::AreHostile_Implementation(APawn* Observer, APawn* Other) const
{
	if (!Observer || !Other || Observer == Other)
	{
		return false;
	}
	const UBotComponent* Bot = GetBot();
	const UBotGameAdapter* Adapter = Bot ? Bot->GetGameAdapter() : nullptr;
	const int32 ObserverTeam = Adapter ? Adapter->GetTeam(Observer->GetPlayerState()) : INDEX_NONE;
	const int32 OtherTeam = Adapter ? Adapter->GetTeam(Other->GetPlayerState()) : INDEX_NONE;
	const bool bBothOnTeams = ObserverTeam >= 0 && OtherTeam >= 0;
	if (bBothOnTeams)
	{
		return ObserverTeam != OtherTeam;
	}
	if (const IGenericTeamAgentInterface* ObserverTeamAgent = Cast<IGenericTeamAgentInterface>(Observer->GetController()))
	{
		return ObserverTeamAgent->GetTeamAttitudeTowards(*Other) == ETeamAttitude::Hostile;
	}
	return true;
}

void UBotCombatFeature::StartFire_Implementation(APawn* Pawn)
{
	UE_LOGF(LogGameplayBots, Warning, "%ls has no StartFire; override it in the game's combat feature", *GetClass()->GetName());
}

void UBotCombatFeature::StopFire_Implementation(APawn* Pawn)
{
}
