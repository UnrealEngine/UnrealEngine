// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GameFramework/Actor.h"
#include "HoldoutCompositeSettings.h"

#include "HoldoutComposite.generated.h"

class ACameraActor;
class UHoldoutCompositeSubsystem;
class UPrimitiveComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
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

	/* Get the enabled state. */
	UFUNCTION(BlueprintGetter)
	bool IsEnabled() const;

	/* Set the enabled state. */
	UFUNCTION(BlueprintSetter)
	void SetEnabled(bool bInEnabled);

	/* Get the composite texture. */
	UFUNCTION(BlueprintGetter)
	UTexture* GetCompositeTexture() const;

	/* Set the composite texture. */
	UFUNCTION(BlueprintSetter)
	void SetCompositeTexture(UTexture* InCompositeTexture);

	/* Set the override settings. */
	UFUNCTION(BlueprintSetter)
	void SetEnableOverrideSettings(bool InEnable);

	/* Get the override settings. */
	UFUNCTION(BlueprintGetter)
	bool GetEnableOverrideSettings() const;

private:
	/* Whether or not the holdout composite is active. */
	UPROPERTY(EditAnywhere, BlueprintGetter = IsEnabled, BlueprintSetter = SetEnabled, Category = "HoldoutComposite", meta = (AllowPrivateAccess = true, DisplayPriority="0"))
	bool bIsEnabled = true;

public:
	/* Actors whose primitive (mesh) components will be marked as primitive alpha holdout, rendered separately and composited with scene color after post-processing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite")
	TArray<TObjectPtr<AActor>> CompositeMeshActors;

	/** Post-process material(s) to be applied on the separate composited render.*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite")
	TArray<TObjectPtr<UMaterialInterface>> CompositePostProcessMaterials;

private:
	/* Texture to be used directly for alpha holdout composite and/or to be projected onto composite meshes. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetCompositeTexture, BlueprintSetter = SetCompositeTexture, Category = "HoldoutComposite")
	TObjectPtr<UTexture> CompositeTexture;

public:
	/** Directly sample the specified composite texture in screen space for the final post-processing composite, instead of using the separate built-in custom render pass. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite", meta = (EditCondition = "CompositeTexture != nullptr"))
	bool bCompositeTextureOverrideRender = false;

	/** Activate projection of the composite texture onto the composite mesh actors. Continuously updates four material parameters called "XPlane", "YPlane", "ZPlane" & "WPlane" representing the view-projection matrix. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite")
	bool bCompositeTextureProjection = false;

	/* Camera used for material projection. If none, the active viewport camera is used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite")
	TWeakObjectPtr<ACameraActor> ProjectionCamera;

	/** Enable local settings override.*/
	UPROPERTY(EditAnywhere, BlueprintGetter = GetEnableOverrideSettings, BlueprintSetter = SetEnableOverrideSettings, Category = "HoldoutComposite")
	bool bEnableOverrideSettings = false;

	/** Post process settings to use for this holdout composite. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HoldoutComposite", meta = (EditCondition = bOverrideDefaultSettings, DisplayAfter = "bOverrideDefaultSettings"))
	FHoldoutCompositeSettings OverrideSettings = {};

private:

	/* Returns true if the holdout composite is active. */
	bool IsActive() const;

	/* Apply all actor state to the holdout composite subsystem. */
	void ApplyAllState();

	/* Remove all actor state from the holdout composite subsystem. */
	void RemoveAllState();

	/* End-of-frame update, primarily used for updating MID parameters on all composite mesh primitives (after viewport ticks). */
	void EndOfFrameUpdate(UWorld* InWorld);

	/* Convenience function to visit all composite meshes and update parameters on their MIDs. */
	void SetMaterialParameterOnCompositeMeshes(TFunction<void(UMaterialInstanceDynamic* MID)> ApplyFn);

	/* Cached view projection matrix to avoid unecessary reprojections. */
	FMatrix CachedViewProjectionMatrix = FMatrix::Identity;

	/* Cached previous frame counter to avoid double updates on the same frame. */
	uint64 PreviousFrameCounter = 0;

	/* Post-viewport update callback. */
	FDelegateHandle OnWorldPreSendAllEndOfFrameUpdatesHandle;
};

