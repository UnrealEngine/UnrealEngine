// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GameFramework/Actor.h"

#include "Passes/CompositePassBase.h"
#include "Layers/CompositeLayerBase.h"

#include "CompositeActor.generated.h"

#define UE_API COMPOSITE_API

class ACameraActor;
class UCompositeCoreSubsystem;
class UCompositeShadowReflectionCatcherComponent;
class UPrimitiveComponent;

using TShadowReflectionCatcherPair = TStaticArray<TObjectPtr<UCompositeShadowReflectionCatcherComponent>, 2>;

DECLARE_DELEGATE_TwoParams(FOnCompositeActorEnabledStateChange, bool /* */, UCompositeCoreSubsystem* /* */);

/** Actor used to control properties of the composite pipeline. */
UCLASS(MinimalAPI)
class ACompositeActor : public AActor
{
	GENERATED_BODY()

public:
	/** Constructor. */
	UE_API ACompositeActor(const FObjectInitializer& ObjectInitializer);

	/** Destructor. */
	UE_API ~ACompositeActor();

	//~ Begin AActor Interface
	UE_API virtual void PostRegisterAllComponents() override;
	UE_API virtual void UnregisterAllComponents(bool bForReregister = false) override;
	UE_API virtual void PostUnregisterAllComponents() override;
	UE_API virtual void Tick(float DeltaSeconds) override;
	//~ End AActor Interface

#if WITH_EDITOR
	UE_API virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	UE_API virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedChainEvent) override;
	UE_API virtual void SetIsTemporarilyHiddenInEditor(bool bIsHidden) override;
	UE_API virtual bool ShouldTickIfViewportsOnly() const override;
#endif // WITH_EDITOR

	/** Get the enabled state. */
	UFUNCTION(BlueprintGetter)
	UE_API bool IsEnabled() const;

	/** Set the enabled state. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetEnabled(bool bInEnabled);

	/** Camera component getter. */
	UFUNCTION(BlueprintGetter)
	UE_API FComponentReference& GetCamera();

	/** Camera component setter. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetCamera(const FComponentReference& InComponentReference);

	/** Bind to this to get a callback when the enabled state changes. */
	FOnCompositeActorEnabledStateChange OnEnabledStateChange;

private:
	/** Component responsible for continuously updating a material parameter collection with the composite camera view projection matrix. */
	UPROPERTY(Instanced)
	TObjectPtr<class UCompositeViewProjectionComponent> ViewProjectionComponent;

	/** Whether or not the composite behavior is active. */
	UPROPERTY(EditAnywhere, BlueprintGetter = IsEnabled, BlueprintSetter = SetEnabled, Category = "Composite", meta = (AllowPrivateAccess = true, DisplayPriority="0"))
	bool bIsEnabled;

public:
	/** Composite render (output) resolution. Currently only used for transient scene capture render targets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite")
	FIntPoint RenderResolution;

private:
	/** The primary camera used for the composite. Used by the camera view projection component for continuous view-projection matrix updates. */
	UPROPERTY(EditInstanceOnly, BlueprintGetter = GetCamera, BlueprintSetter = SetCamera, Category = "Composite", meta = (AllowPrivateAccess, UseComponentPicker, AllowAnyActor, AllowedClasses = "/Script/Engine.CameraComponent, /Script/CinematicCamera.CineCameraComponent"))
	FComponentReference Camera;

public:
	/** Convenience pre-configured layer of passes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Instanced, Category = "Composite", meta = (DisplayName = "Layers"))
	TArray<TObjectPtr<UCompositeLayerBase>> CompositeLayers;

	/** Also provide the post-processing composite graph to SSR input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite", AdvancedDisplay)
	bool bEnableScreenSpaceReflections;

	/** Override default view user flags. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite", AdvancedDisplay)
	bool bOverridesViewUserFlags;

	/** Custom user flags value used to alter materials in the composite render pass. Set to one by default such that branching can be used in Lit materials. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Composite", AdvancedDisplay, meta = (EditCondition = "bOverridesViewUserFlags"))
	int32 ViewUserFlags;

public:
	/** Convenience function used by layers to request a reflection & shadow catcher component pair. */
	UE_API TShadowReflectionCatcherPair FindOrCreateReflectionShadowCatcherPair(const UCompositeLayerBase* InLayer, const TArray<TObjectPtr<AActor>>& InActorsToHide);

	/** Convenience function used by layers to remove and destroy a reflection & shadow catcher component pair. */
	UE_API void DestroyReflectionShadowCatcherPair(const UCompositeLayerBase* InLayer);

	/** Convenience function used by layers to control the capture state of their reflection & shadow catcher component pair. */
	UE_API void SetReflectionShadowCatcherCaptureEveryFrame(const UCompositeLayerBase* InLayer, bool bState);

	/** Returns true if the composite is active. */
	UE_API bool IsActive() const;

private:
	/** Apply all actor state to the composite subsystem. */
	void ApplyAllState();

	/** Remove all actor state from the composite subsystem. */
	void RemoveAllState();

	/** Managed reflection & shadow catcher components. */
	UPROPERTY()
	TMap<TWeakObjectPtr<const UCompositeLayerBase>, TObjectPtr<UCompositeShadowReflectionCatcherComponent>> ReflectionShadowCatchers_CG;

	/** Managed reflection & shadow catcher components. */
	UPROPERTY()
	TMap<TWeakObjectPtr<const UCompositeLayerBase>, TObjectPtr<UCompositeShadowReflectionCatcherComponent>> ReflectionShadowCatchers_NoCG;

#if WITH_EDITORONLY_DATA
	/** Used to update components after we remove layers. */
	TArray<UCompositeLayerBase*> PreEditCompositeLayers;
#endif

	/** Flag used to determine in which cases we should ignore PostRegister / Unregister calls. */
	bool bIsModifyingAProperty;
};

#undef UE_API

