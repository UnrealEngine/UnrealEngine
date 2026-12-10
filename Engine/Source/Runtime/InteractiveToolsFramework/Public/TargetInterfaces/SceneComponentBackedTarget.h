// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "TargetInterfaces/SceneObjectTarget.h"
#include "Components/SceneComponent.h"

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

	/**
	 * Set the world transform of the object associated with this Target.
	 * @param InTransform the new world transform
	 */
	virtual void SetWorldTransform(const FTransform& InTransform) override
	{
		if (USceneComponent* Component = GetOwnerSceneComponent())
		{
			Component->Modify();
			Component->SetWorldTransform(InTransform);
		}
	}
};

