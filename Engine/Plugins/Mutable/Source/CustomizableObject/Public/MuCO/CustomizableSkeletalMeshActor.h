// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/SkeletalMeshActor.h"

#include "CustomizableSkeletalMeshActor.generated.h"

class UCustomizableObjectInstance;
class UCustomizableSkeletalComponent;
class UCustomizableSkeletalMeshActorPrivate;

class UObject;

UCLASS(ClassGroup = CustomizableObject, Blueprintable, ComponentWrapperClass, ConversionRoot, meta = (ChildCanTick))
class CUSTOMIZABLEOBJECT_API ACustomizableSkeletalMeshActor : public ASkeletalMeshActor
{
	GENERATED_BODY()

	friend UCustomizableSkeletalMeshActorPrivate;

public:
	ACustomizableSkeletalMeshActor(const FObjectInitializer& Initializer);
	
	UE_DEPRECATED(5.6, "Plase replace with custom code.")
	UFUNCTION(BlueprintCallable, Category = CustomizableSkeletalMeshActor, meta=(DeprecatedFunction))
	void SetDebugMaterial(UMaterialInterface* InDebugMaterial);

	UE_DEPRECATED(5.6, "Plase replace with custom code.")
	UFUNCTION(BlueprintCallable, Category = CustomizableSkeletalMeshActor, meta=(DeprecatedFunction))
	void EnableDebugMaterial(bool bEnableDebugMaterial);

	UCustomizableSkeletalMeshActorPrivate* GetPrivate();
	const UCustomizableSkeletalMeshActorPrivate* GetPrivate() const;

private:
	void Init(UCustomizableObjectInstance* Instance);
	
	// DEPRECATED
	UFUNCTION()
	void SwitchComponentsMaterials(UCustomizableObjectInstance* Instance);

	/** @return the instance represented in all the actor components. */
	UCustomizableObjectInstance* GetInstance();

	/** TODO: There are as many as components in the CO (not in the COI). */
	UPROPERTY(VisibleAnywhere, Category = CustomizableSkeletalMeshActor)
	TArray<TObjectPtr<UCustomizableSkeletalComponent>> CustomizableSkeletalComponents;

	/** TODO: There are as many as components in the CO (not in the COI). */
	UPROPERTY(VisibleAnywhere, Category = CustomizableSkeletalMeshActor)
	TArray<TObjectPtr<USkeletalMeshComponent>> SkeletalMeshComponents;

	// DEPRECATED
	UPROPERTY()
	TObjectPtr<UMaterialInterface> DebugMaterial;

	// DEPRECATED
	bool bDebugMaterialEnabled = false;

	// DEPRECATED
	bool bRemoveDebugMaterial = false;

	UPROPERTY()
	TObjectPtr<UCustomizableSkeletalMeshActorPrivate> Private = nullptr;
};
