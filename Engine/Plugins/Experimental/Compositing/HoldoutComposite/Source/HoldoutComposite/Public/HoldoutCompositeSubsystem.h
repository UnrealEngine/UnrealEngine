// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialShared.h"
#include "Subsystems/WorldSubsystem.h"

#include "HoldoutCompositeSubsystem.generated.h"

class AHoldoutComposite;
class FHoldoutCompositeSceneViewExtension;
struct FHoldoutCompositeSettings;
class SNotificationItem;
class UPrimitiveComponent;
class URendererSettings;

class UHoldoutCompositePassBase;

/**
 * Composite subsytem used as an interface to the (private) scene view extension.
 */
UCLASS(BlueprintType, Transient)
class HOLDOUTCOMPOSITE_API UHoldoutCompositeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	UHoldoutCompositeSubsystem();

	// USubsystem implementation Begin
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// USubsystem implementation End

	// FTickableGameObject implementation Begin
	virtual bool IsTickableInEditor() const override { return true; }
	virtual void Tick(float DeltaTime) override;
	// FTickableGameObject implementation End

	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UHoldoutCompositeSubsystem, STATGROUP_Tickables); }

	/* Register the composite actor for full control over the compositing process. */
	void RegisterActor(AHoldoutComposite* InActor);

	/* Unregister the composite actor. */
	void ResetActor();

	/* Register a single primitive for compositing. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	void RegisterPrimitive(UPrimitiveComponent* InPrimitiveComponent);

	/* Register multiple primitives for compositing. */
	void RegisterPrimitives(const TArray<UPrimitiveComponent*>& InPrimitiveComponents);

	/* Unregister a single primitive from compositing. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	void UnregisterPrimitive(UPrimitiveComponent* InPrimitiveComponent);

	/* Unregister multiple primitives from compositing. */
	void UnregisterPrimitives(const TArray<UPrimitiveComponent*>& InPrimitiveComponents);

	/* Set a texture override to be used instead of the separate composited render. */
	UFUNCTION(BlueprintCallable, Category = "Holdout Composite")
	virtual void SetCompositeTextureOverride(UTexture* InTextureOverride);

	/** True if the project settings are valid for the HoldoutComposite plugin to work. */
	static bool IsProjectSettingsValid();

private:

	/* Returns true if the (renderer) project settings are correctly enabled for the composite to be active. */
	bool ValidateProjectSettings();

#if WITH_EDITOR
	/* Toast notification to ask users to enable the missing project settings. */
	void PrimitiveHoldoutSettingsNotification(URendererSettings* RendererSettings);

	/* Toast notification item. */
	TWeakPtr<SNotificationItem> HoldoutNotificationItem;

	/* Composite actor count to ensure no more than one actor is used. */
	int32 CompositeActorCount = 0;
#endif

	/* Registered composite actor. */
	TWeakObjectPtr<AHoldoutComposite> CompositeActorPtr;

	/* Owned scene view extension. */
	TSharedPtr<FHoldoutCompositeSceneViewExtension, ESPMode::ThreadSafe> HoldoutCompositeViewExtension;
};

