// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GameFramework/Actor.h"
#include "HoldoutCompositeSettings.h"

#include "HoldoutComposite.generated.h"

class UPrimitiveComponent;
class UMaterialInterface;
class UTexture;

UCLASS()
class HOLDOUTCOMPOSITE_API AHoldoutComposite : public AActor
{
	GENERATED_BODY()

public:

	AHoldoutComposite(const FObjectInitializer& ObjectInitializer);
	~AHoldoutComposite();

	//~ Begin AActor Interface
	virtual void PostActorCreated();
	virtual void PostRegisterAllComponents() override;
	virtual void PostUnregisterAllComponents() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void BeginDestroy() override;
	//~ End AActor Interface

#if WITH_EDITOR
	virtual void PreEditChange(FProperty* PropertyThatWillChange) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void SetIsTemporarilyHiddenInEditor(bool bIsHidden) override;
	virtual bool ShouldTickIfViewportsOnly() const override;
#endif // WITH_EDITOR

	/* Get the enabled state of the component. */
	UFUNCTION(BlueprintGetter)
	bool IsEnabled() const;

	/* Set the enabled state of the component. */
	UFUNCTION(BlueprintSetter)
	void SetEnabled(bool bInEnabled);

private:

	/* Whether or not the component activates the composite. */
	UPROPERTY(EditAnywhere, BlueprintGetter = IsEnabled, BlueprintSetter = SetEnabled, Category = HoldoutComposite, meta = (AllowPrivateAccess = true))
	bool bIsEnabled = true;

public:

	/* Actors whose primitive (mesh) components will be marked as primitive alpha holdout, rendered separately and composited with scene color after post-processing. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = HoldoutComposite)
	TArray<TObjectPtr<AActor>> CompositeMeshActors;

	/** Post-process material(s) to be applied on the separate composited render.*/
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = HoldoutComposite)
	TArray<TObjectPtr<UMaterialInterface>> CompositePostProcessMaterials;

	/** Enable composite texture override.*/
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = HoldoutComposite)
	bool bOverrideCompositeTexture = false;

	/* Instead of rendering the holdout composite actors separately, we only use them as primitive alpha holdout masks and composite the texture directly with scene color. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = HoldoutComposite, meta = (EditCondition = bOverrideCompositeTexture))
	TObjectPtr<UTexture> CompositeTexture;

	/** Enable local settings override.*/
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = HoldoutComposite)
	bool bOverrideDefaultSettings = false;

	/** Post process settings to use for this holdout composite. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = HoldoutComposite, meta=(EditCondition=bOverrideDefaultSettings))
	FHoldoutCompositeSettings SettingsOverride = {};

private:

	/* Private implementation of the register method. */
	void RegisterCompositeImpl(bool bIsTick = false);

	/* Private implementation of the unregister method. */
	void UnregisterCompositeImpl();
};

