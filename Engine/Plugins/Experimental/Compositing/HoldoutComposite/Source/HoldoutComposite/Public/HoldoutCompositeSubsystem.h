// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialShared.h"
#include "Subsystems/WorldSubsystem.h"

#include "HoldoutCompositeSubsystem.generated.h"

class FHoldoutCompositeSceneViewExtension;
struct FHoldoutCompositeSettings;
class SNotificationItem;
class UPrimitiveComponent;
class URendererSettings;

/**
 * Composite subsytem used as an interface to the (private) scene view extension.
 */
UCLASS(BlueprintType, Transient)
class HOLDOUTCOMPOSITE_API UHoldoutCompositeSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UHoldoutCompositeSubsystem();

	// USubsystem implementation Begin
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// USubsystem implementation End

	/* Register a single primitive for compositing. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void RegisterPrimitive(UPrimitiveComponent* InPrimitiveComponent, bool bInHoldoutState=true);

	/* Register multiple primitives for compositing. */
	virtual void RegisterPrimitives(const TArray<UPrimitiveComponent*>& InPrimitiveComponents, bool bInHoldoutState=true);

	/* Unregister a single primitive from compositing. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void UnregisterPrimitive(UPrimitiveComponent* InPrimitiveComponent, bool bInHoldoutState=false);

	/* Unregister multiple primitives from compositing. */
	virtual void UnregisterPrimitives(const TArray<UPrimitiveComponent*>& InPrimitiveComponents, bool bInHoldoutState=false);

	/* Set additional post-process materials to be applied on the separate composited render. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void SetCompositePostProcessMaterials(const TArray<UMaterialInterface*>& InMaterials);

	/* Remove all post-process materials to be applied on the separate composited render. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void ResetCompositePostProcessMaterials();

	/* Override project default composite settings for the active holdout composite passes. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void OverrideCompositeSettings(const FHoldoutCompositeSettings& InSettings);

	/* Revert composite settings back to project defaults. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void ResetCompositeSettings();

	/* Set a texture override to be used instead of the separate composited render. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void SetCompositeTextureOverride(UTexture* InTextureOverride);

	/** True if the project settings are valid for the HoldoutComposite plugin to work. */
	static bool IsProjectSettingsValid();

protected:
	/** Inherited classes can implement notification in a different way. */
	virtual bool EnableHoldoutSettingsNotification() const;

private:

	/* Returns true if the (renderer) project settings are correctly enabled for the composite to be active. */
	bool ValidateProjectSettings();

#if WITH_EDITOR
	/* Toast notification to ask users to enable the missing project settings. */
	void PrimitiveHoldoutSettingsNotification(URendererSettings* RendererSettings);

	/* Toast notification item. */
	TWeakPtr<SNotificationItem> HoldoutNotificationItem;
#endif

	/* Owned scene view extension. */
	TSharedPtr<FHoldoutCompositeSceneViewExtension, ESPMode::ThreadSafe> HoldoutCompositeViewExtension;
};

