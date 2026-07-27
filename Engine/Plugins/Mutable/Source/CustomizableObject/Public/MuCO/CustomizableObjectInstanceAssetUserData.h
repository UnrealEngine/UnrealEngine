// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "GameplayTagContainer.h"
#include "UObject/SoftObjectPtr.h"
#include "Templates/SubclassOf.h"

#include "MuCO/CustomizableObjectUserDataAssetCollector.h"

#include "CustomizableObjectInstanceAssetUserData.generated.h"


class UAnimInstance;

USTRUCT(BlueprintType)
struct FCustomizableObjectAnimationSlot
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CustomizableObjectInstance)
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CustomizableObjectInstance)
	TSoftClassPtr<UAnimInstance> AnimInstance;
};


/** Additional data attached to Skeletal Meshes. */
UCLASS(MinimalAPI, BlueprintType)
class UCustomizableObjectInstanceUserData : public UAssetUserData, public ICustomizableObjectUserDataAssetCollector
{
	GENERATED_BODY()

public:
	/** Return the list of tags for this instance. */
	UFUNCTION(BlueprintCallable, Category = CustomizableObjectInstance)
	CUSTOMIZABLEOBJECT_API const FGameplayTagContainer& GetAnimationGameplayTags() const;

	/** Sets the list of tags for this instance. */
	UFUNCTION(BlueprintCallable, Category = CustomizableObjectInstance)
	CUSTOMIZABLEOBJECT_API void SetAnimationGameplayTags(const FGameplayTagContainer& InstanceTags);

	/** AssetUserData Interface */
	CUSTOMIZABLEOBJECT_API virtual bool Merge(const TNotNull<UAssetUserData*> Other) override;
	
	/** ICustomizableObjectUserDataAssetCollector Interface */
	CUSTOMIZABLEOBJECT_API virtual void CollectAssets(TAdderReserverRef<FSoftObjectPath> Adder) const override;


	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CustomizableObjectInstance)
	FGameplayTagContainer AnimationGameplayTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = CustomizableObjectInstance)
	TArray<FCustomizableObjectAnimationSlot> AnimationSlots;

};
