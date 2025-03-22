// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialShared.h"
#include "Subsystems/WorldSubsystem.h"

#include "CompositeCoreSubsystem.generated.h"

class FCompositeCoreSceneViewExtension;
struct FCompositeCoreSettings;
class SNotificationItem;
class UPrimitiveComponent;
class URendererSettings;

namespace UE::CompositeCore
{
	struct FBuiltInRenderPassOptions;
	struct FPostRenderWork;
}

/**
 * Composite subsytem used as an interface to the (private) scene view extension.
 */
UCLASS(BlueprintType, Transient)
class COMPOSITECORE_API UCompositeCoreSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	UCompositeCoreSubsystem();

	// USubsystem implementation Begin
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// USubsystem implementation End

	// FTickableGameObject implementation Begin
	virtual bool IsTickableInEditor() const override { return true; }
	virtual void Tick(float DeltaTime) override;
	// FTickableGameObject implementation End

	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UCompositeCoreSubsystem, STATGROUP_Tickables); }

	/* Register a single primitive for compositing. */
	UFUNCTION(BlueprintCallable, Category = "Composite Core")
	void RegisterPrimitive(UPrimitiveComponent* InPrimitiveComponent);

	/* Register multiple primitives for compositing. */
	void RegisterPrimitives(const TArray<UPrimitiveComponent*>& InPrimitiveComponents);

	/* Unregister a single primitive from compositing. */
	UFUNCTION(BlueprintCallable, Category = "Composite Core")
	void UnregisterPrimitive(UPrimitiveComponent* InPrimitiveComponent);

	/* Unregister multiple primitives from compositing. */
	void UnregisterPrimitives(const TArray<UPrimitiveComponent*>& InPrimitiveComponents);

	/* Set post-processing frame render work. */
	void SetPostRenderWork(UE::CompositeCore::FPostRenderWork&& InWork);

	/* Reset post-processing frame render work. */
	void ResetPostRenderWork();

	/* Set built-in composite render pass options. */
	void SetBuiltInRenderPassOptions(const UE::CompositeCore::FBuiltInRenderPassOptions& InOptions);

	/* Reset built-in composite render pass options. */
	void ResetBuiltInRenderPassOptions();

	/* Set a texture override to be used instead of the separate composited render. */
	UFUNCTION(BlueprintCallable, Category = "Composite Core")
	virtual void SetCompositeTextureOverride(UTexture* InTextureOverride);

	/** True if the project settings are valid for the CompositeCore plugin to work. */
	static bool IsProjectSettingsValid();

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
	TSharedPtr<FCompositeCoreSceneViewExtension, ESPMode::ThreadSafe> CompositeCoreViewExtension;
};

