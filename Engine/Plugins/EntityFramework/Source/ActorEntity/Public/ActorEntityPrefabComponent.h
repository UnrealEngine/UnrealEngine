// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "Delegates/IDelegateInstance.h"
#include "EntityPrefab.h"

#include "ActorEntityPrefabComponent.generated.h"

namespace verse
{
	class entity;
}

UCLASS(MinimalAPI, ClassGroup=(Prefab), meta=(BlueprintSpawnableComponent))
class UActorEntityPrefabComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	ACTORENTITY_API UActorEntityPrefabComponent();

	verse::entity* CreateEntity(UObject* Outer, FName Name, bool bEnableEntityReplication);
	
protected:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Entity)
	TSoftClassPtr<UObject> EntityClass; //TODO: Convert to TSoftClassPtr<verse::entity> when possible
};
