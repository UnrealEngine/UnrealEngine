// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CustomizableSkeletalComponentPrivate.generated.h"

class UCustomizableSkeletalComponent;
class UCustomizableObjectInstanceUsage;
class UPhysicsAsset;
class USkeletalMesh;


UCLASS()
class CUSTOMIZABLEOBJECT_API UCustomizableSkeletalComponentPrivate : public UObject
{
	GENERATED_BODY()

public:
	UCustomizableSkeletalComponentPrivate();
	
	/** Common end point of all updates. Even those which failed. */
	void Callbacks() const;
	
	USkeletalMesh* GetSkeletalMesh() const;

	USkeletalMesh* GetAttachedSkeletalMesh() const;
	
	UCustomizableSkeletalComponent* GetPublic();
	
	const UCustomizableSkeletalComponent* GetPublic() const;

	UPROPERTY(Instanced)
	TObjectPtr<UCustomizableObjectInstanceUsage> InstanceUsage;
};

