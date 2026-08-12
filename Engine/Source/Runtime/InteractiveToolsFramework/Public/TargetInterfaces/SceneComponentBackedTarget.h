// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "TargetInterfaces/SceneObjectTarget.h"

#include "SceneComponentBackedTarget.generated.h"

class USceneComponent;
class AActor;

struct FHitResult;

UINTERFACE(MinimalAPI)
class USceneComponentBackedTarget : public USceneObjectTarget
{
	GENERATED_BODY()
};

class ISceneComponentBackedTarget : public ISceneObjectTarget
{
	GENERATED_BODY()

public:

	/** @return the ActorComponent this is a Source for */
	virtual USceneComponent* GetOwnerSceneComponent() const = 0;

	/** @return the Actor that owns this Component */
	virtual AActor* GetOwnerActor() const = 0;
};

