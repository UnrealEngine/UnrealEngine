// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SphereComponent.h"

#include "ContextualAnimPreloadSphereComponent.generated.h"

#define UE_API CONTEXTUALANIMATION_API

class AActor;
class APawn;
class UContextualAnimSceneActorComponent;

/** Sphere Component that can be used to preload the animations in a 'sibling' UContextualAnimSceneActorComponent based on proximity */
UCLASS(MinimalAPI, ClassGroup = (ContextualAnim), meta = (BlueprintSpawnableComponent))
class UContextualAnimPreloadSphereComponent : public USphereComponent
{
	GENERATED_BODY()

public:

	UE_API UContextualAnimPreloadSphereComponent(const FObjectInitializer& ObjectInitializer);

protected:

	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION()
	UE_API void OnSphereBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	UFUNCTION()
	UE_API void OnSphereEndOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex);

	/** Sibling component cached in BeginPlay. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UContextualAnimSceneActorComponent> SceneActorComponent;

private:

	/** Adds a pawn to the overlap set. Starts the preload when the first pawn enters the sphere. */
	void AddPawn(APawn* Pawn);

	/** Removes a pawn from the overlap set. Releases the preloaded animations when the last pawn leaves. */
	void RemovePawn(APawn* Pawn);

	/** Pawns currently overlapping */
	TSet<TWeakObjectPtr<APawn>> OverlappingPawns;
};

#undef UE_API
