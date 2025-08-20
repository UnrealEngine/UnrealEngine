// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeLayerBase.h"
#include "Passes/CompositePassOpenColorIO.h"
#include "Tickable.h"

#include "CompositeLayerPlate.generated.h"

#define UE_API COMPOSITE_API

class UCompositeCoreSubsystem;
class UPrimitiveComponent;
class UTexture;
class FObjectPreSaveContext;
class UTextureRenderTarget2D;

/**
* Convenience layer for media texture integration, with additional processing options.
* 
* Note that when "Holdout Composite" is active, the media texture is projected onto composite meshes & rendered separately as a custom render pass.
* The result is dilated and combined with other layers such as the main render (with composite meshes rendered as holdouts).
*/
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "Plate"))
class UCompositeLayerPlate : public UCompositeLayerBase, public FTickableGameObject
{
	GENERATED_BODY()

public:
	/** Composite (media) texture material parameter name. */
	UE_API static const FLazyName CompositeTextureName;

	/** Constructor. */
	UE_API UCompositeLayerPlate(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor. */
	UE_API virtual ~UCompositeLayerPlate();

	//~ Begin FTickableGameObject interface
	UE_API virtual void Tick(float DeltaTime) override;
	
	UE_API virtual bool IsTickableWhenPaused() const override { return true; }
	UE_API virtual bool IsTickableInEditor() const override { return true; }
	UE_API virtual ETickableTickType GetTickableTickType() const override;
	UE_API virtual bool IsTickable() const override;

	UE_API virtual UWorld* GetTickableGameObjectWorld() const override;
	UE_API virtual TStatId GetStatId() const override;
	//~ End FTickableGameObject interface

	/** Getter function to override, returning pass layer proxies to be passed to the render thread. (Proxy objects should be allocated from the provided allocator.) */
	UE_API virtual bool GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

	/** Get array of all composite mesh primitives. */
	UE_API TArray<UPrimitiveComponent*> GetPrimitives() const;

protected:
	//~ Begin UObject Interface
	UE_API virtual void PostInitProperties() override;
	UE_API virtual void PostLoad() override;
	UE_API virtual void BeginDestroy() override;

#if WITH_EDITOR
	UE_API virtual bool CanEditChange(const FProperty* InProperty) const;
	UE_API virtual void PreEditChange(FProperty* PropertyThatWillChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostTransacted(const FTransactionObjectEvent& InTransactionEvent) override;
#endif
	//~ End UObject Interface

public:

	/** Get composite meshes. */
	UFUNCTION(BlueprintGetter)
	UE_API const TArray<AActor*> GetCompositeMeshes() const;

	/** Set composite meshes. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetCompositeMeshes(TArray<AActor*> InCompositeMeshes);

	/** Get whether the holdout composite pipeline is active. */
	UFUNCTION(BlueprintGetter)
	UE_API bool IsHoldoutComposite() const { return bHoldoutComposite; }

	/** Enable/disable the holdout composite pipeline. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetHoldoutComposite(bool bInHoldoutComposite);

	/** Returns the media texture, optionally pre-processed into a render target. */
	UFUNCTION(BlueprintCallable, Category = "Composite")
	UTexture* GetCompositeTexture() const;

private:
	/** Actors whose primitive mesh components will be marked as primitive alpha holdout, and rendered separately with the projected (media) texture. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetCompositeMeshes, BlueprintSetter = SetCompositeMeshes, Category = "", meta = (AllowPrivateAccess = true))
	TArray<TObjectPtr<AActor>> CompositeMeshes;

public:
	/** Media texture for compositing layer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (AllowedClasses="/Script/Engine.Texture2D, /Script/MediaAssets.MediaTexture"))
	TObjectPtr<UTexture> Texture;

	/** Texture pre-processing passes, applied at the start of rendering and updating a render target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "", meta = (DisplayName = "Pre-Processing", DisallowedClasses = "/Script/Composite.CompositePassMaterial"))
	TArray<TObjectPtr<UCompositePassBase>> Preprocessing;

	/** Sub-passes applied during post-processing on the texture or holdout composite render. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "", meta = (DisplayName = "Post-Processing"))
	TArray<TObjectPtr<UCompositePassBase>> Postprocessing;

private:
	/** Enable holdout composite pipeline on the composite meshes. (Automatically disabled when the layer is moved above the main render.) */
	UPROPERTY(EditAnywhere, BlueprintGetter = IsHoldoutComposite, BlueprintSetter = SetHoldoutComposite, Category = "")
	bool bHoldoutComposite;

private:
	/** Update the (media) texture on all composite meshes. We also add a user asset data to track changes. */
	void UpdateCompositeMeshes(bool bRegisterOnly = false) const;
	
	/** Update the (media) texture on a primitive component. */
	void UpdatePrimitiveComponent(UPrimitiveComponent& InPrimitiveComponent) const;

	/** Handle state change of the owner composite actor. */
	void HandleHoldoutCompositeStateChange(bool bInEnabled, UCompositeCoreSubsystem* InSubsystem) const;

	/** Convenience function verify if the composite mesh actor is already in use by another layer. */
	bool IsCompositeMeshActorAlreadyInUse(AActor* InCompositeMeshActor) const;

	/** Get number of valid primitives. */
	int32 GetValidPrimitivesNum() const;

	/** Get number of valid pre-processing passes. */
	int32 GetValidPreprocessingPassNum() const;

private:
#if WITH_EDITOR
	/** Pre-edit list of registered composite meshes. */
	TArray<TObjectPtr<AActor>> PreEditCompositeMeshes;

	/**
	 * Called before a level saves.
	 */
	void OnPreSaveWorld(UWorld* InWorld, FObjectPreSaveContext ObjectSaveContext);

	/**
	 * Called after a level has saved.
	 */
	void OnPostSaveWorld(UWorld* InWorld, FObjectPostSaveContext ObjectSaveContext);
#endif

	/** Processed texture render target. Note: Should be replaced by pool-managed RT. */
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> TextureProcessed;
};

#undef UE_API

