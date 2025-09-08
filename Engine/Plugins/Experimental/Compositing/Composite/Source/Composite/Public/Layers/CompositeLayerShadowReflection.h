// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CompositeLayerBase.h"

#include "Engine/TextureRenderTarget2D.h"
#include "Containers/ContainersFwd.h"

#include "CompositeLayerShadowReflection.generated.h"

#define UE_API COMPOSITE_API

class AActor;
class ACompositeActor;
class UCompositeShadowReflectionCatcherComponent;
class USceneCaptureComponent2D;

/* Automatic primitive configuration mode for registered primitives. */
UENUM(BlueprintType)
enum class ECompositeHiddenInSceneCaptureConfiguration : uint8
{
	None UMETA(ToolTip = "No primitive properties are updated"),
	Visible UMETA(ToolTip = "The following properties are set to false: bHiddenInSceneCapture, bAffectIndirectLightingWhileHidden & bCastHiddenShadow."),
	Hidden UMETA(ToolTip = "The following properties are set to true: bHiddenInSceneCapture, bAffectIndirectLightingWhileHidden & bCastHiddenShadow."),
};

/**
* Layer for shadow & reflection catching with two additional scene capture renders.
* Primitives are rendered in one scene capture but not the other. The division of both creates a multiplicative matte that can be applied onto the plate.
*/
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "Shadow Reflection Catcher"))
class UCompositeLayerShadowReflection : public UCompositeLayerBase
{
	GENERATED_BODY()

public:
	/** Constructor. */
	UE_API UCompositeLayerShadowReflection(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor. */
	UE_API virtual ~UCompositeLayerShadowReflection();

	/** Set the enabled state. */
	UE_API virtual void SetEnabled(bool bInEnabled) override;

	//~ Begin UObject Interface
	UE_API virtual void BeginDestroy() override;

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject Interface

	/** Getter function to override, returning pass layer proxies to be passed to the render thread. (Proxy objects should be allocated from the provided allocator.) */
	UE_API virtual bool GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const override;

	/** Get reflection & shadow caster actors. */
	UFUNCTION(BlueprintGetter)
	UE_API const TArray<TSoftObjectPtr<AActor>> GetActors() const;

	/** Set reflection & shadow caster actors. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetActors(TArray<TSoftObjectPtr<AActor>> InActors);

	/**
	 * Depending on the configuration mode, we automatically enable or disable the following (primitive component) properties:
	 * 
	 * * bHiddenInSceneCapture
	 * * bAffectIndirectLightingWhileHidden
	 * * bCastHiddenShadow
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "", meta = (DisplayAfter = "Actors", DisplayName = "Auto-Configure Actors"))
	ECompositeHiddenInSceneCaptureConfiguration AutoConfigureActors;

private:
	/** Convenience function to configure actor primitives. */
	void ConfigurePrimitivesForHiddenShadowReflectionCatching();

	/** Find or create scene capture with CG. */
	UCompositeShadowReflectionCatcherComponent* FindOrCreateSceneCapture_CG(ACompositeActor& InOuter) const;

	/** Find or create scene capture without CG. */
	UCompositeShadowReflectionCatcherComponent* FindOrCreateSceneCapture_NoCG(ACompositeActor& InOuter) const;

private:
	/** List of reflection & shadow caster actors. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetActors, BlueprintSetter = SetActors, Category = "")
	TArray<TSoftObjectPtr<AActor>> Actors;

	/** Cached pointer to the scene capture with CG. */
	mutable TWeakObjectPtr<UCompositeShadowReflectionCatcherComponent> CachedSceneCapture_CG;

	/** Cached pointer to the scene capture without CG. */
	mutable TWeakObjectPtr<UCompositeShadowReflectionCatcherComponent> CachedSceneCapture_NoCG;

	friend class FCompositeLayerShadowReflectionCustomization;
};

#undef UE_API

