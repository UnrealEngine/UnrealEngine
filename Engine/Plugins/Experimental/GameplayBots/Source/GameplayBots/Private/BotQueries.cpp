// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotQueries.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"

namespace GameplayBots
{
	AActor* FindNearestActor(const UWorld* World, TSubclassOf<AActor> ActorClass, const AActor* From, float MaxDistance, TFunctionRef<bool(const AActor&)> Filter)
	{
		if (!World || !ActorClass)
		{
			return nullptr;
		}

		const double MaxDistanceSquared = MaxDistance > 0.f ? FMath::Square(MaxDistance) : TNumericLimits<double>::Max();
		AActor* Nearest = nullptr;
		double NearestDistanceSquared = MaxDistanceSquared;
		for (TActorIterator<AActor> It(World, ActorClass); It; ++It)
		{
			AActor* Candidate = *It;
			if (Candidate == From || !IsValid(Candidate) || !Filter(*Candidate))
			{
				continue;
			}
			if (!From)
			{
				return Candidate;
			}
			const double DistanceSquared = FVector::DistSquared(From->GetActorLocation(), Candidate->GetActorLocation());
			if (DistanceSquared <= NearestDistanceSquared)
			{
				Nearest = Candidate;
				NearestDistanceSquared = DistanceSquared;
			}
		}
		return Nearest;
	}

	bool HasLineOfSight(const AActor* From, const AActor* To)
	{
		if (!From || !To)
		{
			return false;
		}

		FVector EyeLocation;
		FRotator EyeRotation;
		From->GetActorEyesViewPoint(EyeLocation, EyeRotation);

		FCollisionQueryParams Params(SCENE_QUERY_STAT(BotLineOfSight), false, From);
		Params.AddIgnoredActor(To);
		return !From->GetWorld()->LineTraceTestByChannel(EyeLocation, To->GetActorLocation(), ECC_Visibility, Params);
	}
}
