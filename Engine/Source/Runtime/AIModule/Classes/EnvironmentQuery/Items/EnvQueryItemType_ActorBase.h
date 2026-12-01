// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_ObjectBase.h"
#include "EnvQueryItemType_ActorBase.generated.h"

class AActor;

UCLASS(Abstract, MinimalAPI)
class UEnvQueryItemType_ActorBase : public UEnvQueryItemType_ObjectBase
{
	GENERATED_BODY()

public:
	AIMODULE_API virtual AActor* GetActor(const uint8* RawData) const;

	AIMODULE_API virtual UObject* GetItemObject(const uint8* RawData) const override;
	AIMODULE_API virtual UClass* GetBlackboardObjectClass() const override;
	AIMODULE_API virtual void AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const override;
	AIMODULE_API virtual bool GetObjectGameplayTags(const UObject& Object, bool bSearchComponents, FGameplayTagContainer& OutTags) const override;
	AIMODULE_API virtual const ANavigationData* FindNavigationData(const UNavigationSystemV1& NavSys, const UObject& Object) const override;
	AIMODULE_API virtual bool GetObjectForward(const UObject& Object, FVector& OutForward) const override;
};
