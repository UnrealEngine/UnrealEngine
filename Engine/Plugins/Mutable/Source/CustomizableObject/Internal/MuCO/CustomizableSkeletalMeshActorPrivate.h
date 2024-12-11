// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "UObject/ObjectPtr.h"
#include "Containers/Array.h"

#include "CustomizableSkeletalMeshActorPrivate.generated.h"

class UCustomizableObjectInstance;
class UCustomizableSkeletalComponent;
class ACustomizableSkeletalMeshActor;


UCLASS()
class CUSTOMIZABLEOBJECT_API UCustomizableSkeletalMeshActorPrivate : public UObject
{
	GENERATED_BODY()

public:
	ACustomizableSkeletalMeshActor* GetPublic();

	void Init(UCustomizableObjectInstance* Instance);
	
	TArray<TObjectPtr<UCustomizableSkeletalComponent>>& GetComponents();
};
