// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "ActorToolsetTestFixtures.generated.h"

/**
 * A minimal, concrete, non-SceneComponent ActorComponent, for tests exercising AddComponent's
 * "non-scene component" path. UActorComponent itself is abstract and cannot be instantiated -
 * attempting to do so trips an engine-side ensure (StaticAllocateObjectErrorTests) that fails
 * the Automation test even when the toolset code under test behaves correctly.
 */
UCLASS(MinimalAPI)
class UActorToolsetTestComponent : public UActorComponent
{
	GENERATED_BODY()
};

/** A component with "Within" markup, which USubobjectDataSubsystem refuses to add. */
UCLASS(MinimalAPI, Within = Actor)
class UActorToolsetTestWithinComponent : public UActorComponent
{
	GENERATED_BODY()
};
