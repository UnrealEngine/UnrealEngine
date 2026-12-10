// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "InstancedActorsManager.h"
#if WITH_EDITOR
#include "ActorFactories/ActorFactory.h"
#endif
#include "InstancedActorsScriptingTestTypes.generated.h"

class UStaticMeshComponent;

/**
 * An actor with one static mesh component (the engine cube), instanced by the scripting tests so no test asset is checked in.
 * Neither NotPlaceable nor Transient, so the editor's AddActor can place it when a conversion back to actors runs; Hidden keeps it out of class
 * lists.
 */
UCLASS(Hidden, HideDropdown)
class AInstancedActorsScriptingTestMeshActor : public AActor
{
	GENERATED_BODY()

public:
	AInstancedActorsScriptingTestMeshActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> MeshComponent;
};

#if WITH_EDITOR
/**
 * An actor factory that refuses to spawn once FailAfter spawns have happened, so a conversion back to actors can be made to fail mid-batch.
 * Not auto-registered: the test registers an instance with NewActorClass set to the class under test and removes it afterwards.
 */
UCLASS(Hidden, HideDropdown)
class UInstancedActorsScriptingTestFailingActorFactory : public UActorFactory
{
	GENERATED_BODY()

public:
	UInstancedActorsScriptingTestFailingActorFactory(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/** The number of spawns that succeed before every later one returns null. */
	void SetFailAfter(int32 InFailAfter)
	{
		FailAfter = InFailAfter;
	}

	/** Spawns attempted so far, refused ones included. */
	int32 GetNumSpawns() const
	{
		return NumSpawns;
	}

	/**
	 * Refuses every asset. UPlacementSubsystem instantiates every non-abstract factory class whatever bShouldAutoRegister says, and its
	 * instance has no NewActorClass, so the base implementation dereferences a null default actor.
	 */
	virtual bool CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg) override;

protected:
	virtual AActor* SpawnActor(UObject* InAsset, ULevel* InLevel, const FTransform& InTransform, const FActorSpawnParameters& InSpawnParams) override;

private:
	int32 FailAfter = 0;
	int32 NumSpawns = 0;
};
#endif // WITH_EDITOR

/** A manager class the add must refuse to spawn. */
UCLASS(Abstract, NotPlaceable, Transient, HideDropdown)
class AInstancedActorsScriptingTestAbstractManager : public AInstancedActorsManager
{
	GENERATED_BODY()
};

/** A deprecated manager class: refused like an abstract one. */
UCLASS(Deprecated, NotPlaceable, Transient, HideDropdown)
class ADEPRECATED_InstancedActorsScriptingTestManager : public AInstancedActorsManager
{
	GENERATED_BODY()
};

/** A manager whose BeginPlay marks the actor begun without the entity spawn path, so a begun-play manager can exist in an editor world. */
UCLASS(NotPlaceable, Transient, HideDropdown)
class AInstancedActorsScriptingTestBegunPlayManager : public AInstancedActorsManager
{
	GENERATED_BODY()

protected:
	virtual void BeginPlay() override
	{
		AActor::BeginPlay();
	}

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override
	{
		AActor::EndPlay(EndPlayReason);
	}
};

/** A deprecated class: the script add refuses it before anything would spawn it. */
UCLASS(Deprecated, NotPlaceable, Transient, HideDropdown)
class ADEPRECATED_InstancedActorsScriptingTestActor : public AActor
{
	GENERATED_BODY()
};

/** An actor with no mesh at all: its instances get no editor preview. */
UCLASS(NotPlaceable, Transient, HideDropdown)
class AInstancedActorsScriptingTestEmptyActor : public AActor
{
	GENERATED_BODY()

public:
	AInstancedActorsScriptingTestEmptyActor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
};
