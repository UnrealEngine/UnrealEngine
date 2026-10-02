// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Actor.h"

#include "PCGSpawnActorNestedComponentTestActors.generated.h"

class UBoxComponent;
class UPCGComponent;
class UPCGComponentLite;

/**
 * Actor classes for the Spawn Actor tests: a static box root and one PCG component. The element reads the class-default component to
 * decide that the spawned actors carry a PCG component, so the tests assign the graph on it.
 */
UCLASS(MinimalAPI, NotBlueprintable, Transient, HideDropdown, meta = (Hidden))
class APCGSpawnActorTestActorWithLiteComponent : public AActor
{
	GENERATED_BODY()

public:
	APCGSpawnActorTestActorWithLiteComponent(const FObjectInitializer& InObjectInitializer);

	UPROPERTY()
	TObjectPtr<UBoxComponent> Bounds;

	UPROPERTY()
	TObjectPtr<UPCGComponentLite> PCGComponent;
};

UCLASS(MinimalAPI, NotBlueprintable, Transient, HideDropdown, meta = (Hidden))
class APCGSpawnActorTestActorWithLegacyComponent : public AActor
{
	GENERATED_BODY()

public:
	APCGSpawnActorTestActorWithLegacyComponent(const FObjectInitializer& InObjectInitializer);

	UPROPERTY()
	TObjectPtr<UBoxComponent> Bounds;

	UPROPERTY()
	TObjectPtr<UPCGComponent> PCGComponent;
};
