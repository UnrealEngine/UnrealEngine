// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GameFramework/Actor.h"
#include "HoldoutCompositeSettings.h"

#include "Passes/HoldoutCompositePassBase.h"

#include "HoldoutComposite.generated.h"

class ACameraActor;
class UHoldoutCompositeSubsystem;
class UPrimitiveComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UTexture;

/* Struct used to pre-process composite texture inputs with a series of passes. */
USTRUCT(BlueprintType)
struct HOLDOUTCOMPOSITE_API FHoldoutCompositeProcessingPasses
{
	GENERATED_BODY()

	/* Composite texture input type. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (ValidEnumValues = "CompositeRenderPass, CompositeTexture"))
	EHoldoutCompositePassInput InputToProcess = EHoldoutCompositePassInput::CompositeRenderPass;

	/* Passes applied onto the input texture. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "", meta = (DisallowedClasses = "/Script/HoldoutComposite.HoldoutCompositePassMerge"))
	TArray<TObjectPtr<UHoldoutCompositePassBase>> Passes;
};

/* Composite actor used to control properties of the built-in rendering & (holdout) compositing functionality. */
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
	virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent) override;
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

private:
	/* Whether or not the holdout composite behavior is active. */
	UPROPERTY(EditAnywhere, BlueprintGetter = IsEnabled, BlueprintSetter = SetEnabled, Category = "HoldoutComposite", meta = (AllowPrivateAccess = true, DisplayPriority="0"))
	bool bIsEnabled = true;

public:
	/* Actors whose primitive mesh components will be marked as primitive alpha holdout, rendered separately and composited with scene color during post-processing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite")
	TArray<TObjectPtr<AActor>> CompositeMeshActors;

private:
	/* Texture to be used directly as an input for the alpha holdout composite. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetCompositeTexture, BlueprintSetter = SetCompositeTexture, Category = "HoldoutComposite")
	TObjectPtr<UTexture> CompositeTexture;

public:

	/** Activate projection of the composite texture onto the composite mesh actors. Continuously updates four material parameters called "XPlane", "YPlane", "ZPlane" & "WPlane" representing the view-projection matrix. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite")
	bool bCompositeTextureProjection = false;

	/* Camera used for material projection. If none, the active viewport camera is used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite")
	TWeakObjectPtr<ACameraActor> ProjectionCamera;

	/* Passes to pre-process the specified composite texture inputs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite", meta = (DisplayName = "Composite Processing"))
	TArray<FHoldoutCompositeProcessingPasses> CompositeProcessing;

	/* Post-processing passes to update the engine SSR (NOTE: Runs before any existing post-process material at the same location). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "HoldoutComposite|PostProcessing", meta = (DisplayName = "SSR Input"))
	TArray<TObjectPtr<UHoldoutCompositePassBase>> Passes_SSRInput;

	/* Post-processing passes to update scene color after tonemap (NOTE: Runs before any existing post-process material at the same location). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "HoldoutComposite|PostProcessing", meta = (DisplayName = "After Tone Map"))
	TArray<TObjectPtr<UHoldoutCompositePassBase>> Passes_AfterToneMap;

	/* Post-processing passes to update scene color after all of post-processing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "HoldoutComposite|PostProcessing", meta = (DisplayName = "After Post-Processing"))
	TArray<TObjectPtr<UHoldoutCompositePassBase>> Passes_AfterPostProcessing;

	/* Override default view user flags. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite", AdvancedDisplay)
	bool bOverridesViewUserFlags;

	/* Custom user flags value used to alter materials in the composite render pass. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HoldoutComposite", AdvancedDisplay, meta = (EditCondition = "bOverridesViewUserFlags"))
	int32 ViewUserFlags;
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

