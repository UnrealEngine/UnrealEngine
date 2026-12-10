// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Perception/AIPerceivableInterface.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISightTargetInterface.h"
#include "Perception/AISense_Sight.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "PerceptionSightTestTarget.generated.h"

/**
 * A minimal sight target for the perception CQ tests: a plain UObject (no actor) with its own world-space
 * location (no mesh, no components) that implements both perception seams directly:
 *  - IAIPerceivableInterface supplies placement (location, team) so UAISense_Sight and UAIPerceptionComponent
 *    can source it without an AActor; its perception key is system-minted from its UObject id (GetUniqueID()).
 *  - IAISightTargetInterface::CanBeSeenFrom answers visibility with a location->location line trace: if the
 *    trace hits anything the target is occluded (NotVisible), otherwise Visible.
 */
UCLASS()
class UPerceptionSightTestTarget : public UObject, public IAIPerceivableInterface, public IAISightTargetInterface
{
	GENERATED_BODY()

public:
	/** Place the target in a world. Its perception key is minted by the system from GetUniqueID(); nothing to seed here. */
	void Init(UWorld* InWorld, const FVector& InLocation)
	{
		World = InWorld;
		Location = InLocation;
	}

	//~ Begin IAIPerceivableInterface
	virtual FVector GetPerceptionLocation() const override
	{
		return Location;
	}

	virtual FGenericTeamId GetPerceptionTeamId() const override
	{
		return TeamId;
	}
	//~ End IAIPerceivableInterface

	//~ Begin IAISightTargetInterface
	virtual UAISense_Sight::EVisibilityResult CanBeSeenFrom(const FCanBeSeenFromContext& Context, FVector& OutSeenLocation,
		int32& OutNumberOfLoSChecksPerformed, int32& OutNumberOfAsyncLosCheckRequested, float& OutSightStrength,
		int32* UserData, const FOnPendingVisibilityQueryProcessedDelegate* Delegate) override
	{
		OutNumberOfAsyncLosCheckRequested = 0;
		++OutNumberOfLoSChecksPerformed;

		FHitResult Hit;
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(PerceptionSightTestTargetLoS), /*bTraceComplex*/ true, Context.IgnoreActor);
		const bool bHit = World.IsValid()
			&& World->LineTraceSingleByChannel(Hit, Context.ObserverLocation, Location, ECC_Visibility, Params);
		if (bHit)
		{
			return UAISense_Sight::EVisibilityResult::NotVisible;
		}

		OutSeenLocation = Location;
		OutSightStrength = 1.f;
		return UAISense_Sight::EVisibilityResult::Visible;
	}
	//~ End IAISightTargetInterface

	FVector Location = FVector::ZeroVector;
	TWeakObjectPtr<UWorld> World;

	// Team the target publishes to perceivers. Under the default attitude solver a team differing from the
	// observer's reads Hostile and a matching one reads Friendly, so tests drive row attitude by setting this.
	FGenericTeamId TeamId = FGenericTeamId::NoTeam;
};

/**
 * A UObject sink for the actor-agnostic perception delegates. Dynamic multicast delegates bind only to a
 * UFUNCTION on a UObject (TEST_CLASS is neither), so the CQ tests route OnPerceivedTargetInfoUpdated /
 * OnPerceivedTargetForgotten through this listener and then inspect the captured counts and last payloads.
 */
UCLASS()
class UPerceptionDelegateListener : public UObject
{
	GENERATED_BODY()

public:
	/** Bound to UAIPerceptionComponent::OnPerceivedTargetInfoUpdated; records a copy of the latest update. */
	UFUNCTION()
	void OnInfoUpdated(const FPerceivedTargetUpdateInfo& UpdateInfo)
	{
		++InfoUpdateCount;
		LastUpdateInfo = UpdateInfo;
	}

	/** Bound to UAIPerceptionComponent::OnPerceivedTargetForgotten; records the forgotten target union. */
	UFUNCTION()
	void OnForgotten(const FPerceptionTarget& Target)
	{
		++ForgottenCount;
		LastForgotten = Target;
	}

	int32 InfoUpdateCount = 0;
	FPerceivedTargetUpdateInfo LastUpdateInfo;

	int32 ForgottenCount = 0;
	FPerceptionTarget LastForgotten;
};
