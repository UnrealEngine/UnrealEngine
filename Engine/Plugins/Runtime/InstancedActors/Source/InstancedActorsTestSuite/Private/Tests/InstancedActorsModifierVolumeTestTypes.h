// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "InstancedActorsSubsystem.h"
#include "InstancedActorsModifierVolumeTestTypes.generated.h"

class UStaticMeshComponent;

/** An actor class with one static mesh component (the engine cube), instanced by the modifier volume tests so no test asset is checked in. */
UCLASS(NotPlaceable, Transient, HideDropdown)
class AInstancedActorsModifierVolumeTestMeshActor : public AActor
{
	GENERATED_BODY()

public:
	AInstancedActorsModifierVolumeTestMeshActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> MeshComponent;
};

/**
 * A second Instanced Actors subsystem class, the shape a Game Feature subclass subsystem has when it joins a world that already holds the
 * base one. Created only in AllowedWorld, so FSubsystemCollectionBase::ActivateExternalSubsystem adds it to no other world.
 */
UCLASS(Transient, HideDropdown)
class UInstancedActorsTestSubclassSubsystem : public UInstancedActorsSubsystem
{
	GENERATED_BODY()

public:
	/** The one world this class may be created in; set by a test for the duration of its activation, null otherwise. */
	static TWeakObjectPtr<UWorld> AllowedWorld;

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
};
